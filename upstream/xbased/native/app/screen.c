/*
 * xbased — the screen its window is on (Settings > Display), and its full
 * screen there.
 *
 * With none chosen the window stays where the system and the user put it. A
 * chosen one has it from the start, and while it isn't connected the
 * system's main one does: the window goes there as the chosen one is
 * unplugged or turned off, and back to it as it returns.
 */
#include "native/app/screen.h"
#include "native/core/nc.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static struct {
    char name[SCREEN_NAME];     /* the chosen one's */
    SDL_DisplayID on;           /* the chosen one, with the window put on it (0: not put by us) */
    SDL_DisplayID from;         /* the one the window was on before any was chosen */
    bool look;                  /* something changed: screen_follow looks */
    bool watched;
    bool at60;                  /* full screen as screen_full was last told */
    Uint64 hidden;              /* since when the window is minimized (0: it isn't) */
    SDL_DisplayID to;           /* the one it was last moved to ... */
    Uint64 check;               /* ... when to see it's there (0: seen) */
    int tries;                  /* ... and the times left to move it again */
} S;

/* a screen came or went (on the window's thread, as its events are read) */
static bool SDLCALL on_event(void *user, SDL_Event *e)
{
    (void)user;
    if (e->type == SDL_EVENT_DISPLAY_ADDED || e->type == SDL_EVENT_DISPLAY_REMOVED) {
        S.look = true;
    }
    return true;
}

/* The screens connected and their names, in SDL's order (the main one
 * first). Of several with one name the first from the left has it, the
 * second is "name #2". */
static int screens(SDL_DisplayID *ids, char (*names)[SCREEN_NAME])
{
    SDL_Rect at[SCREEN_MAX];
    int count = 0, n = 0;
    SDL_DisplayID *all = SDL_GetDisplays(&count);
    for (int i = 0; all && i < count && n < SCREEN_MAX; i++) {
        const char *name = SDL_GetDisplayName(all[i]);
        if (!name || !name[0] || !SDL_GetDisplayBounds(all[i], &at[n])) {
            continue;
        }
        /* (as the settings' file keeps it: one line, no space at its ends) */
        while (*name == ' ') {
            name++;
        }
        ids[n] = all[i];
        snprintf(names[n], SCREEN_NAME, "%s", name);
        for (size_t len = strlen(names[n]); len && names[n][len - 1] == ' ';) {
            names[n][--len] = 0;
        }
        n++;
    }
    SDL_free(all);
    int place[SCREEN_MAX];
    for (int i = 0; i < n; i++) {
        place[i] = 1;
        for (int j = 0; j < n; j++) {
            place[i] += j != i && !strcmp(names[j], names[i]) &&
                        (at[j].x < at[i].x || (at[j].x == at[i].x && (at[j].y < at[i].y || (at[j].y == at[i].y && j < i))));
        }
    }
    for (int i = 0; i < n; i++) {
        const size_t len = strlen(names[i]);
        if (place[i] > 1 && len + 5 < SCREEN_NAME) {
            snprintf(names[i] + len, SCREEN_NAME - len, " #%d", place[i]);
        }
    }
    return n;
}

int screen_list(char (*names)[SCREEN_NAME])
{
    SDL_DisplayID ids[SCREEN_MAX];
    return screens(ids, names);
}

/* the chosen one if it's connected, else 0 */
static SDL_DisplayID chosen(void)
{
    SDL_DisplayID ids[SCREEN_MAX];
    char names[SCREEN_MAX][SCREEN_NAME];
    const int n = S.name[0] ? screens(ids, names) : 0;
    for (int i = 0; i < n; i++) {
        if (!strcmp(names[i], S.name)) {
            return ids[i];
        }
    }
    return 0;
}

SDL_DisplayID screen_now(void)
{
    const SDL_DisplayID d = chosen();
    return d ? d : SDL_GetPrimaryDisplay();
}

void screen_choose(const char *name)
{
    name = name ? name : "";
    if (strcmp(S.name, name)) {
        snprintf(S.name, sizeof(S.name), "%s", name);
        S.look = true;
    }
}

int screen_hz(SDL_Window *w)
{
    const SDL_DisplayMode *m = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(w));
    const int hz = m && m->refresh_rate > 0 ? (int)(m->refresh_rate + 0.5f) : 60;
    return hz < 60 ? 60 : hz;
}

static bool of_60(float hz)
{
    const float k = floorf(hz / 60.0f + 0.5f);
    return k >= 1 && k <= 4 && fabsf(hz - 60.0f * k) <= 0.01f * 60.0f * k;
}

/* The full screen's mode on the screen d. at60: the highest one at the
 * desktop's size whose refresh is a whole number of 60 Hz (59.94 too), no
 * faster than the desktop's: 120 Hz on a 144 or 165 Hz panel, 240 on a 280.
 * The emulated vblank then keeps to the panel's (nv2a.c), and every frame
 * shows for as long as on the console; at 144 Hz a 30 fps game's frames
 * showed 28 and 35 ms in turn. Already a multiple, or none: the desktop's,
 * borderless. */
static void set_mode(SDL_Window *w, SDL_DisplayID d)
{
    const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(d);
    if (!S.at60 || !dm || dm->refresh_rate <= 0) {
        SDL_SetWindowFullscreenMode(w, NULL);
        return;
    }
    /* the desktop's own rate: with a mode of ours on the screen, as it was
     * before (taken for the desktop's, the next one stayed at 280 Hz) */
    static SDL_DisplayID s_of;
    static float s_hz;
    if (s_of != d || !(SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN) || !SDL_GetWindowFullscreenMode(w)) {
        s_of = d;
        s_hz = dm->refresh_rate;
    }
    int n = 0;
    SDL_DisplayMode **ms = of_60(s_hz) ? NULL : SDL_GetFullscreenDisplayModes(d, &n);
    const SDL_DisplayMode *best = NULL;
    for (int i = 0; ms && i < n; i++) {
        const SDL_DisplayMode *m = ms[i];
        if (m->w == dm->w && m->h == dm->h && of_60(m->refresh_rate) && m->refresh_rate <= s_hz + 0.5f &&
            (!best || m->refresh_rate > best->refresh_rate)) {
            best = m;
        }
    }
    SDL_SetWindowFullscreenMode(w, best);
    if (best) {
        nc_log("xbased-app", "full screen mode %dx%d at %.2f Hz, a multiple of 60 (the desktop's %.2f)", best->w, best->h,
               best->refresh_rate, s_hz);
    }
    SDL_free(ms);
}

void screen_full(SDL_Window *w, bool on, bool at60)
{
    const bool is = (SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN) != 0, same = S.at60 == at60;
    S.at60 = at60;
    if (on && !(is && same)) {
        set_mode(w, SDL_GetDisplayForWindow(w));    /* before it's full screen; at once if it is */
    }
    if (on != is) {
        SDL_SetWindowFullscreen(w, on);
    }
}

void screen_toggle(SDL_Window *w)
{
    screen_full(w, !(SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN), S.at60);
}

static void put(SDL_Window *w, SDL_DisplayID d)
{
    const int at = (int)SDL_WINDOWPOS_CENTERED_DISPLAY(d);
    SDL_SetWindowPosition(w, at, at);
}

void screen_start(SDL_Window *w, bool center)
{
    if (!S.watched) {
        S.watched = SDL_AddEventWatch(on_event, NULL);
    }
    S.look = false;
    S.on = chosen();
    if (S.on) {
        put(w, S.on);
        nc_log("xbased-app", "the window on the screen %s", S.name);
    } else {
        if (S.name[0]) {
            nc_log("xbased-app", "the screen %s isn't connected: the main one until it is", S.name);
        }
        if (center) {
            SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        }
    }
}

static void move(SDL_Window *w, SDL_DisplayID d)
{
    const SDL_WindowFlags was = SDL_GetWindowFlags(w);
    const bool full = (was & SDL_WINDOW_FULLSCREEN) != 0, large = !full && (was & SDL_WINDOW_MAXIMIZED);
#ifdef __APPLE__
    const bool leave = full;                /* (macOS moves no full screen window) */
#else
    const bool leave = full && S.hidden;    /* (SDL restores none minimized on Windows) */
#endif
    if (full) {
        SDL_SetWindowFullscreenMode(w, NULL);   /* (a mode is one screen's) */
    }
    if (leave) {
        SDL_SetWindowFullscreen(w, false);
    }
    if (S.hidden || large) {
        SDL_RestoreWindow(w);
    }
    SDL_SyncWindow(w);
    int ww = 0, wh = 0;
    SDL_Rect ub;
    if (!full && SDL_GetWindowSize(w, &ww, &wh) && SDL_GetDisplayUsableBounds(d, &ub) && (ww > ub.w || wh > ub.h)) {
        const float k = 0.9f * fminf((float)ub.w / (float)ww, (float)ub.h / (float)wh);    /* larger than the new one */
        SDL_SetWindowSize(w, (int)((float)ww * k), (int)((float)wh * k));
    }
    put(w, d);
    SDL_SyncWindow(w);
    if (full) {
        set_mode(w, d);
        SDL_SetWindowFullscreen(w, true);
    } else if (large) {
        SDL_MaximizeWindow(w);
    }
}

/* Where the window goes: the chosen one; with none chosen any more (a
 * game's own, back in the menu), where it was before; else the main one */
static SDL_DisplayID target(SDL_DisplayID chosen_one)
{
    SDL_Rect at;
    return chosen_one                                                       ? chosen_one
           : !S.name[0] && S.from && SDL_GetDisplayBounds(S.from, &at) ? S.from
                                                                        : SDL_GetPrimaryDisplay();
}

void screen_follow(SDL_Window *w)
{
    const Uint64 now = SDL_GetTicks();
    S.hidden = !(SDL_GetWindowFlags(w) & SDL_WINDOW_MINIMIZED) ? 0 : S.hidden ? S.hidden : now | 1;
    if (S.look) {
        const SDL_DisplayID to = chosen(), d = target(to);
        if (to != S.on && S.hidden && now - S.hidden > 3000) {
            return;     /* minimized by the user: moved once it's back (Windows 11 minimizes those of a screen that goes) */
        }
        S.look = false;
        if (to == S.on || !d) {
            return;
        }
        if (!S.on) {
            S.from = SDL_GetDisplayForWindow(w);
        }
        S.on = to;
        S.to = d;
        S.tries = 3;
        nc_log("xbased-app", "the window to the screen %s%s", to ? S.name : SDL_GetDisplayName(d), to || d == S.from ? "" : " (the main one)");
    } else if (!S.check || now < S.check) {
        return;
    } else {
        /* the system may have been minimizing it, or putting it back, meanwhile */
        S.check = 0;
        if ((!S.hidden && SDL_GetDisplayForWindow(w) == S.to) || !S.tries) {
            return;
        }
        S.tries--;
    }
    move(w, S.to);
    S.check = now + 500;
}
