/*
 * xbased HLE GPU — frame latency: whether the guest's thread that finished a
 * frame waits for the next flip before it begins another (pbmode.c: what for,
 * how it sees the frames' ends, and the wait itself, "a hold").
 *
 * A hold is for a CPU ahead of the display: at least two of its frames
 * finished and not shown, the one it just finished among them. The next is
 * then begun with a frame still to show before it, two flips ahead of its
 * own, so a CPU that makes its frame well within the time between them costs
 * the display nothing. Whether the GPU is through the frame before doesn't
 * matter then, and to ask was a race of tenths of a millisecond in many
 * titles: held one frame and not the next, Sonic Heroes or Tony Hawk's Pro
 * Skater 3 (#645) began them 32 and 1 ms apart. What is judged is the title.
 *
 * Its holds begin once the time between its frames is known (four in a row
 * as many steps apart, a step being a vblank or the limit's) and four frames
 * in a row were well under half of it of work for the CPU, or two thirds with
 * three to show, a flip more of time (Far Cry Instincts on a phone: 18 ms of
 * 33). They go on from there whatever a frame or two take: a hitch, a load or
 * a scene's first frames left it without them for the rest of the scene before.
 *
 * Unlocked and in fast forward there are none: the frames keep no pace, and
 * the CPU and the decoder are quickest side by side.
 *
 * With some titles the decoder is a frame ahead of the flips: those that flip
 * in their trap's handler, which shows the frame before (flipq.h), and those
 * with a second back buffer. One of the frames not shown is done then, and a
 * hold with two leaves the decoder none whole after the flip: it follows the
 * CPU through the next, one behind the other (Burnout 3 without a limit ran
 * at 337 fps of 479). That is still the shortest way from the pad to the
 * screen, and costs nothing while both fit between two flips with time to
 * spare. When two of the last eight frames hardly did, such a title is held
 * only with a frame more to show, for longer each time it happens.
 *
 * With the GPU at its limit there are none, whatever is there to show: the
 * decoder, which waits for it then, was at five of the last eight frames for
 * all the time there is between two (a hitch makes one or two such, a change
 * of scene four). Burnout 3 on a phone, its GPU given more to do until it just
 * made 60 fps, came to as many frames held as not, but 6 of 100 were late on
 * the display for 4.
 *
 * The holds stop when most of the last eight held frames took long (two
 * thirds of the time between them; three quarters where the flips show the
 * frame before, as the decoder's time is looked at there: Far Cry Instincts,
 * once the phone is warm, takes about two thirds), or waited for something by
 * themselves for most of a vblank (a title that waits for the vertical blank
 * after its swap begins its frames evenly on its own), and when the frame
 * before was already shown by their end. They begin again with
 * the next four quick frames, unless they had only just begun: a frame may
 * take longer held than not, and they would come and go every second. They
 * rest then, longer each time. A frame the display stopped half made is none
 * of those: Midtown Madness 3's fill the push buffer, most wait so for a flip
 * and end right after it, and one now and then doesn't. Not held, that one was
 * followed by the next at once and that by none for two flips, its frames 4
 * and then 63 ms apart; held, 32 and 35.
 *
 * And a title may slow down held. Held, each frame begins at a flip, so the
 * time the title reads between its frames is the time between its flips, the
 * least there is; one that sets its presentation interval by that time never
 * sees room to go back, only to go up. Crazy Taxi 3's holds began on a
 * loading screen, and it played with its frames ready and waiting 3 and 4
 * vblanks: 20 and 15 fps until the game was closed (#407). Seen as held
 * frames ready for the title's own pace and shown later, three of the last
 * eight, in a title that waits for the vertical blank by itself, as that one
 * does: no more holds till another stream. In any other it is the title's
 * own new pace (a menu at 60 fps, then its game at 30).
 *
 * Plain functions: tests/hle/test_framehold.c.
 */
#ifndef HW_XBOX_HLE_PB_FRAMEHOLD_H
#define HW_XBOX_HLE_PB_FRAMEHOLD_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define HLE_FHOLD_N 32u                 /* held frames remembered until they are shown */
#define HLE_FHOLD_ROW 4                 /* frames in a row alike: the title's own way */
#define HLE_FHOLD_PAUSE 250000000ll     /* frames further apart: a pause or a load, not judged */
#define HLE_FHOLD_STAYED 5000000000ll   /* in for so long: the holds suit the title */
#define HLE_FHOLD_REST 2000000000ll     /* out for so long, else, and 4 times as long each time */
#define HLE_FHOLD_REST_MAX 256000000000ll
#define HLE_FHOLD_STUCK 2               /* holds in a row the flip didn't come in */
#define HLE_FHOLD_GOOD 32               /* holds it came in: it does come in this title */
#define HLE_FHOLD_FULL 5                /* of the last eight frames that took all the time: the GPU at its limit */

/* what became of the holds (`said`, for the caller's log) */
enum {
    HLE_FHOLD_NOTHING,
    HLE_FHOLD_IN,                       /* they begin */
    HLE_FHOLD_LATE,                     /* out: held frames took too long */
    HLE_FHOLD_WAITS,                    /* ... waited by themselves */
    HLE_FHOLD_STUCKS,                   /* ... the flip didn't come */
    HLE_FHOLD_TIGHT,                    /* with a frame more to show only: hardly in time without */
    HLE_FHOLD_BUSY,                     /* out: the GPU at its limit */
    HLE_FHOLD_PACE,                     /* the title's own new pace, they go on */
    HLE_FHOLD_SLOWS,                    /* no more: the title slows down held */
    HLE_FHOLD_STOPS,                    /* no more: the flip comes only once the hold ends */
};

typedef struct HleFrameHold {
    int64_t step;                       /* the pace's step: a vblank, or the limit's (0: none to keep) */
    int64_t shown;                      /* the last frame shown */
    int seen, row;                      /* the steps between the last two shown, in how many in a row */
    int own;                            /* the title's own between its frames (0: not known yet) */
    int64_t end, idle;                  /* the last frame finished; the CPU's idle time by then */
    bool in, off;                       /* holds are on; none till another stream */
    uint8_t quick;                      /* the last frames finished, unheld: little work (bit 0 the last) */
    uint8_t late, waits, dry;           /* ... held: late; waited by themselves; the one before shown by then */
    uint8_t slow;                       /* the last held ones shown later than the title's own, ready before */
    uint8_t tight, full;                /* the last shown: drawn hardly in time; all the time there is */
    bool before;                        /* its flips show the frame before theirs */
    bool ahead;                         /* the decoder is a frame ahead of the flips, so or with a buffer more */
    bool idling;                        /* the CPU was at a wait when the last flip came */
    int64_t since, rest, rest_until;    /* in since; the last rest, and its end */
    int64_t lean, lean_rest, lean_until; /* the same of the holds that leave the decoder no whole frame */
    uint32_t next;                      /* the frame begun after the last hold asked for (0: none) */
    int64_t over, over_idle;            /* ... the flip that ended it (0: none came), the idle time by then */
    uint32_t held[HLE_FHOLD_N];         /* the frames begun after a hold */
    int stuck, good;                    /* the last holds the flip didn't come in, in a row; those it did */
    int said;                           /* HLE_FHOLD_*, the caller's to clear */
    int64_t said_ns;                    /* ... the time a frame took, or to the next */
} HleFrameHold;

/* A flip that showed a frame. */
typedef struct HleFrameShown {
    uint32_t frame;                     /* the frame's place among those swapped, counted from 1 */
    bool before;                        /* the flip is for the next one */
    bool buffers;                       /* there is a second back buffer: the decoder goes on before a flip */
    int64_t from, drawn;                /* the frame the flip is for: the decoder could begin it, and was through it */
    int64_t now, step;                  /* the flip; the pace's step as it is now (0: none to keep) */
} HleFrameShown;

/* Another stream of frames: nothing known. */
static inline void hle_framehold_reset(HleFrameHold *h)
{
    memset(h, 0, sizeof(*h));
}

/* The rest after holds that began at since: none the first time, or if they
 * lasted; else longer than the last. */
static inline int64_t hle_framehold_longer(int64_t rest, int64_t since, int64_t now, int64_t none)
{
    return now - since > HLE_FHOLD_STAYED ? none : !rest ? HLE_FHOLD_REST :
           rest * 4 < HLE_FHOLD_REST_MAX ? rest * 4 : HLE_FHOLD_REST_MAX;
}

static inline void hle_framehold_out(HleFrameHold *h, int64_t now, int why, int64_t ns)
{
    h->rest = hle_framehold_longer(h->rest, h->since, now, 0);
    h->rest_until = now + h->rest;
    h->in = false;
    h->quick = 0;
    h->said = why;
    h->said_ns = ns;
}

/* A flip came; idle: the CPU's idle time so far, idling: it was at a wait. */
static inline void hle_framehold_flipped(HleFrameHold *h, int64_t now, int64_t idle, bool idling)
{
    h->idling = idling;
    if (h->next && !h->over) {
        h->over = now;
        h->over_idle = idle;
    }
}

/* ... and it showed a frame (before the call above). */
static inline void hle_framehold_shown(HleFrameHold *h, const HleFrameShown *s)
{
    const int64_t last = h->shown, d = s->now - last, step = s->step;
    const bool held = h->held[s->frame % HLE_FHOLD_N] == s->frame;
    h->held[s->frame % HLE_FHOLD_N] = 0;
    h->shown = s->now;
    h->before = s->before;
    h->ahead = s->before || s->buffers;
    /* (a console that goes with the display has its pace by the refreshes as
     * they are measured, a few millionths more or less each time) */
    const int64_t off = step - h->step;
    h->step = step;
    if (off > step / 16 || off < -step / 16) {
        /* the frame rate setting, fast forward: the title judged anew */
        h->own = h->seen = h->row = 0;
        h->in = false;
        h->quick = h->slow = h->tight = h->full = 0;
        h->rest = h->rest_until = h->lean = h->lean_rest = h->lean_until = 0;
        return;
    }
    if (!last || d <= 0 || d > HLE_FHOLD_PAUSE || !step) {
        return;
    }
    const int steps = (int)((d + step / 2) / step);
    h->row = steps == h->seen ? h->row + 1 : 1;
    h->seen = steps;
    /* (held, only sooner: later may be the hold's doing) */
    if (steps >= 1 && h->row >= HLE_FHOLD_ROW && (!held || !h->own || steps < h->own)) {
        h->own = steps;
    }
    if (!h->own) {
        return;
    }
    const int64_t apart = h->own * step, took = s->drawn - (s->from > last ? s->from : last);
    h->tight = (uint8_t)(h->tight << 1 | (took * 5 > apart * 4));
    h->full = (uint8_t)(h->full << 1 | (took * 20 > apart * 19));
    if (h->lean && __builtin_popcount(h->tight) >= 2) {
        h->lean_rest = hle_framehold_longer(h->lean_rest, h->lean, s->now, HLE_FHOLD_REST);
        h->lean_until = s->now + h->lean_rest;
        h->lean = 0;
        h->said = HLE_FHOLD_TIGHT;
        h->said_ns = took;
    }
    if (h->in && __builtin_popcount(h->full) >= HLE_FHOLD_FULL) {
        hle_framehold_out(h, s->now, HLE_FHOLD_BUSY, took);
    }
    if (!h->in || !held) {
        return;
    }
    /* later than the title's own, though drawn a quarter of a step before its time */
    h->slow = (uint8_t)(h->slow << 1 | (steps > h->own && s->drawn + step / 4 <= last + apart));
    if (__builtin_popcount(h->slow) >= 3) {
        h->slow = 0;
        if (__builtin_popcount(h->waits) >= 2) {
            h->off = true;
            h->said = HLE_FHOLD_SLOWS;
        } else {
            h->own = steps;
            h->said = HLE_FHOLD_PACE;
        }
        h->said_ns = d;
    }
}

/* A frame finished (their count, it among them), `waiting` of them not shown
 * yet; idle: the CPU's idle time so far. True: its thread waits for the next
 * flip. */
static inline bool hle_framehold_ended(HleFrameHold *h, uint32_t frame, int waiting, int64_t now, int64_t idle)
{
    /* what it took: held, from the flip its hold ended with; else the CPU's
     * work alone (what it waits for in it may be there because it's ahead:
     * room in the push buffer, a flip) */
    const bool first = !h->end, held = h->next == frame && h->over;
    const int64_t took = held ? now - h->over : now - h->end - (idle - h->idle);
    const int64_t apart = h->own * h->step;     /* (0: not known yet, or none to keep) */
    const bool soon = waiting - h->before <= 2; /* the flip for the next one is the second from here */
    h->end = now;
    h->idle = idle;
    h->next = 0;
    if (first || !apart || took > HLE_FHOLD_PAUSE) {
        return false;
    }
    if (!h->in) {
        h->quick = (uint8_t)(h->quick << 1 | (took * 20 < apart * (waiting > 2 ? 13 : 9)));
        if (h->off || now < h->rest_until || __builtin_popcount(h->full) >= 2 ||
            (h->quick & ((1 << HLE_FHOLD_ROW) - 1)) != (1 << HLE_FHOLD_ROW) - 1) {
            return false;
        }
        h->in = true;
        h->since = now;
        h->late = h->waits = h->dry = h->slow = 0;
        h->stuck = 0;
        h->said = HLE_FHOLD_IN;
        h->said_ns = took;
    } else if (held) {
        /* (with more frames than two to show before it's due it has time to
         * spare, and what it waited for may be room in a full push buffer) */
        const int64_t waited = idle - h->over_idle;
        const bool waits = soon && waited * 4 >= 3 * h->step;
        /* (its work begun before the last flip and stopped until it: a frame
         * that fills the push buffer, with one back buffer, waits in its middle
         * for the GPU to come to it, once the one before is shown) */
        const bool stopped = waits && h->idling && (now - h->shown) * 4 < 3 * (took - waited);
        h->held[frame % HLE_FHOLD_N] = frame;
        h->late = (uint8_t)(h->late << 1 | (soon && !stopped && took * 20 > apart * (h->before ? 15 : 13)));
        h->waits = (uint8_t)(h->waits << 1 | (waits && !stopped));
        h->dry = (uint8_t)(h->dry << 1 | (waiting < 2 && !stopped));
        if (__builtin_popcount(h->dry & 7) >= 2 || __builtin_popcount(h->late | h->waits) >= 5) {
            hle_framehold_out(h, now, h->waits & 1 ? HLE_FHOLD_WAITS : HLE_FHOLD_LATE, took);
            return false;
        }
    }
    if (h->off || waiting < 2 || waiting > 6) {
        return false;
    }
    if (waiting - h->ahead < 2) {       /* it leaves the decoder no whole frame */
        if (__builtin_popcount(h->tight) >= 2 || now < h->lean_until) {
            return false;
        }
        h->lean = h->lean ? h->lean : now;
    }
    h->next = frame + 1;
    h->over = 0;
    return true;
}

/* The hold asked for last ended: its flip came, or it ran to its longest
 * without. A title whose held thread would do its own part of the flip after
 * it never sees one come: no more there. */
static inline void hle_framehold_over(HleFrameHold *h, int64_t now, bool came)
{
    if (came) {
        h->stuck = 0;
        h->good += h->good < HLE_FHOLD_GOOD;
        return;
    }
    if (++h->stuck < HLE_FHOLD_STUCK || h->off || !h->in) {
        return;
    }
    if (h->good < HLE_FHOLD_GOOD) {
        h->off = true;
        h->in = false;
        h->said = HLE_FHOLD_STOPS;
        h->said_ns = 0;
    } else {
        h->good = 0;
        hle_framehold_out(h, now, HLE_FHOLD_STUCKS, 0);
    }
}

#endif
