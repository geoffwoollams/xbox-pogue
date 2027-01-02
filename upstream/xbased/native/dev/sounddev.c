/*
 * xbased native core — the sound devices (sounddev.h).
 *
 * With no device chosen a sound is on the system's default, which SDL
 * follows by itself as it changes. A chosen one that isn't there leaves it
 * on the default at once, and once it's connected the sound moves to it;
 * one unplugged leaves the default in its place. The moves are a thread's
 * of their own, started the first time there is something chosen: neither
 * the window's thread nor the emulation waits for a device.
 *
 * SDL says what comes and goes as the window's events are read, and plays a
 * stream on in silence while its device is gone. On Android it has the
 * default device alone: the chosen one is opened through AAudio
 * (compat/android/android_sound.c), and the list asked of the system once a
 * second while one is chosen. The Xbox has the console's output and no other
 * (compat/uwp/uwp_audio.c).
 */
#include "native/dev/sounddev.h"
#include "native/core/nc.h"
#ifdef XBASED_UWP
#include "native/compat/uwp/uwp.h"
#endif
#ifdef __ANDROID__
#include "native/compat/android/android_app.h"
#include "native/compat/android/android_sound.h"
#endif

#include <SDL3/SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* the open sounds' streams, held while one is used or changed for another */
static pthread_mutex_t g_use = PTHREAD_MUTEX_INITIALIZER;

SDL_AudioStream *nc_sound_hold(NcSound *s)
{
    pthread_mutex_lock(&g_use);
    return s->st;
}

void nc_sound_release(void)
{
    pthread_mutex_unlock(&g_use);
}

#ifdef XBASED_UWP
/* ------------------------------------------------------------ the Xbox */

bool nc_sound_up(void)
{
    return true;
}

void nc_sound_choose(int what, const char *name)
{
    (void)what;
    (void)name;
}

int nc_sound_devices(int what, char (*names)[NC_SOUND_NAME])
{
    (void)what;
    (void)names;
    return 0;
}

int nc_sound_channels(int what)
{
    (void)what;
    return 0;
}

static void pause_stream(SDL_AudioStream *st, bool on)
{
    uwp_audio_pause(st, on);
}

bool nc_sound_open(NcSound *s, int what, const SDL_AudioSpec *spec, int frames, SDL_AudioStreamCallback cb, void *user)
{
    s->what = what;
    s->paused = true;
    SDL_AudioStream *st = what == NC_SOUND_MIC ? NULL : uwp_audio_open(spec, frames, cb, user);
    pthread_mutex_lock(&g_use);
    s->st = st;
    pthread_mutex_unlock(&g_use);
    return st != NULL;
}

void nc_sound_close(NcSound *s)
{
    pthread_mutex_lock(&g_use);
    SDL_AudioStream *st = s->st;
    s->st = NULL;
    pthread_mutex_unlock(&g_use);
    if (st) {
        uwp_audio_close(st);
    }
}

void nc_sound_about(NcSound *s, char *buf, size_t n)
{
    (void)s;
    snprintf(buf, n, "XAudio2");
}

#else
/* ------------------------------------------------------------ the devices */

static const char *const k_what[NC_SOUND_KINDS] = {"the sound", "the Communicator's microphone",
                                                   "the Communicator's voices"};

typedef struct {
    unsigned id;
    int channels;               /* (Android's: 0 not known) */
    char name[NC_SOUND_NAME];
} Device;

static struct {
    pthread_mutex_t mu;
    pthread_cond_t wake, still;
    char chosen[NC_SOUND_KINDS][NC_SOUND_NAME];
    NcSound *open;              /* the sounds open */
    NcSound *moving;            /* the one the thread is at */
    bool thread, stir;          /* the thread there; something to look at */
} g = {.mu = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER, .still = PTHREAD_COND_INITIALIZER};

static int SDLCALL mover(void *arg);

/* (mu held) */
static void stir(void)
{
    g.stir = true;
    if (g.thread) {
        pthread_cond_signal(&g.wake);
        return;
    }
    SDL_Thread *t = SDL_CreateThread(mover, "snd.devices", NULL);
    g.thread = t != NULL;
    SDL_DetachThread(t);
}

/* (mu held) */
static bool any_chosen(void)
{
    for (int i = 0; i < NC_SOUND_KINDS; i++) {
        if (g.chosen[i][0]) {
            return true;
        }
    }
    return false;
}

#ifdef __ANDROID__
/* an AAudio stream of ours broke off (android_sound.c) */
static void broke_off(void)
{
    pthread_mutex_lock(&g.mu);
    stir();
    pthread_mutex_unlock(&g.mu);
}
#else
/* a device came or went (on the thread that reads the window's events) */
static bool SDLCALL on_event(void *user, SDL_Event *e)
{
    (void)user;
    if (e->type == SDL_EVENT_AUDIO_DEVICE_ADDED || e->type == SDL_EVENT_AUDIO_DEVICE_REMOVED) {
        pthread_mutex_lock(&g.mu);
        if (g.open && any_chosen()) {
            stir();
        }
        pthread_mutex_unlock(&g.mu);
    }
    return true;
}
#endif

/* SDL's audio, started once for the process. A start that failed is tried
 * again by the next one that asks. */
bool nc_sound_up(void)
{
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static bool up;
    pthread_mutex_lock(&mu);
    if (!up) {
        up = SDL_InitSubSystem(SDL_INIT_AUDIO);
#ifndef __ANDROID__
        if (up) {
            SDL_AddEventWatch(on_event, NULL);
        }
#endif
    }
    const bool ok = up;
    pthread_mutex_unlock(&mu);
    return ok;
}

/* The devices there now. Two of one name (two screens' speakers): the second
 * is "name #2". */
static int devices(bool rec, Device *d)
{
    int n = 0;
#ifdef __ANDROID__
    /* a line each: "id channels name" */
    char list[NC_SOUND_DEVICES * (NC_SOUND_NAME + 24)], *next = list;
    if (nc_android_string_arg("soundDevices", rec ? "in" : "out", list, sizeof(list))) {
        for (char *line; n < NC_SOUND_DEVICES && (line = SDL_strtok_r(next, "\n", &next));) {
            int at = 0;
            if (sscanf(line, "%u %d %n", &d[n].id, &d[n].channels, &at) == 2 && at && line[at]) {
                snprintf(d[n++].name, NC_SOUND_NAME, "%s", line + at);
            }
        }
    }
#else
    int count = 0;
    SDL_AudioDeviceID *ids = !nc_sound_up() ? NULL
                             : rec       ? SDL_GetAudioRecordingDevices(&count)
                                         : SDL_GetAudioPlaybackDevices(&count);
    for (int i = 0; ids && i < count && n < NC_SOUND_DEVICES; i++) {
        const char *name = SDL_GetAudioDeviceName(ids[i]);
        if (!name || !name[0]) {
            continue;
        }
        int at = n++;       /* in the order they were found, SDL's own is a table's */
        for (; at && d[at - 1].id > ids[i]; at--) {
            d[at] = d[at - 1];
        }
        d[at].id = ids[i];
        d[at].channels = 0;
        /* (as the settings' file keeps it: one line, no space at its ends) */
        while (*name == ' ' || *name == '\t') {
            name++;
        }
        snprintf(d[at].name, NC_SOUND_NAME, "%s", name);
        for (char *p = d[at].name; *p; p++) {
            *p = *p == '\r' || *p == '\n' ? ' ' : *p;
        }
        for (size_t len = strlen(d[at].name); len && d[at].name[len - 1] == ' ';) {
            d[at].name[--len] = 0;
        }
    }
    SDL_free(ids);
#endif
    for (int i = n - 1; i > 0; i--) {
        int same = 1;
        for (int j = 0; j < i; j++) {
            same += !strcmp(d[j].name, d[i].name);
        }
        const size_t len = strlen(d[i].name);
        if (same > 1 && len + 5 < NC_SOUND_NAME) {
            snprintf(d[i].name + len, NC_SOUND_NAME - len, " #%d", same);
        }
    }
    return n;
}

/* the chosen device if it's there; else (or none chosen) id 0, the default */
static Device device_now(int what)
{
    Device got = {0}, d[NC_SOUND_DEVICES];
    pthread_mutex_lock(&g.mu);
    snprintf(got.name, sizeof(got.name), "%s", g.chosen[what]);
    pthread_mutex_unlock(&g.mu);
    const int n = got.name[0] ? devices(what == NC_SOUND_MIC, d) : 0;
    for (int i = 0; i < n; i++) {
        if (!strcmp(d[i].name, got.name)) {
            return d[i];
        }
    }
    return got;
}

void nc_sound_choose(int what, const char *name)
{
    name = name ? name : "";
    pthread_mutex_lock(&g.mu);
    if (strcmp(g.chosen[what], name)) {
        snprintf(g.chosen[what], NC_SOUND_NAME, "%s", name);
        if (g.open) {
            stir();
        }
    }
    pthread_mutex_unlock(&g.mu);
}

int nc_sound_devices(int what, char (*names)[NC_SOUND_NAME])
{
    Device d[NC_SOUND_DEVICES];
    const int n = devices(what == NC_SOUND_MIC, d);
    for (int i = 0; i < n; i++) {
        memcpy(names[i], d[i].name, NC_SOUND_NAME);
    }
    return n;
}

int nc_sound_channels(int what)
{
    const Device d = device_now(what);
#ifdef __ANDROID__
    if (d.id) {
        return d.channels;
    }
#endif
    SDL_AudioSpec spec = {0};
    return nc_sound_up() && SDL_GetAudioDeviceFormat(d.id ? d.id : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL)
               ? spec.channels
               : 0;
}

/* ------------------------------------------------------------ the streams */

static void pause_stream(SDL_AudioStream *st, bool on)
{
#ifdef __ANDROID__
    if (nc_android_sound_pause(st, on)) {
        return;
    }
#endif
    if (on) {
        SDL_PauseAudioStreamDevice(st);
    } else {
        SDL_ResumeAudioStreamDevice(st);
    }
}

static void end_stream(SDL_AudioStream *st)
{
#ifdef __ANDROID__
    if (nc_android_sound_close(st)) {
        return;
    }
#endif
    SDL_DestroyAudioStream(st);     /* (its device with it) */
}

/* a stream on the device id (0, or one that won't open: the default) */
static SDL_AudioStream *new_stream(const NcSound *s, unsigned id, const SDL_AudioSpec *spec)
{
    if (s->frames) {
        char frames[16];
        snprintf(frames, sizeof(frames), "%d", s->frames);
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames);
    }
    const bool rec = s->what == NC_SOUND_MIC;
    SDL_AudioStream *st = NULL;
    if (id) {
#ifdef __ANDROID__
        st = nc_android_sound_open(id, rec, spec, s->frames, s->cb, s->user, broke_off);
#else
        st = SDL_OpenAudioDeviceStream(id, spec, s->cb, s->user);
#endif
        if (!st) {
            nc_log("xbased-sound", "%s: the chosen device can't be opened (%s), the system's default instead",
                   k_what[s->what], SDL_GetError());
        }
    }
    return st ? st
              : SDL_OpenAudioDeviceStream(rec ? SDL_AUDIO_DEVICE_DEFAULT_RECORDING : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                          spec, s->cb, s->user);
}

bool nc_sound_open(NcSound *s, int what, const SDL_AudioSpec *spec, int frames, SDL_AudioStreamCallback cb, void *user)
{
    s->what = what;
    s->frames = frames;
    s->cb = cb;
    s->user = user;
    s->paused = true;
    if (!nc_sound_up()) {
        return false;
    }
    const Device d = device_now(what);
    if (d.name[0] && !d.id) {
        nc_log("xbased-sound", "%s: \"%s\" isn't connected, the system's default until it is", k_what[what], d.name);
    }
    s->id = d.id;
    SDL_AudioStream *st = new_stream(s, d.id, spec);
    pthread_mutex_lock(&g_use);
    s->st = st;
    pthread_mutex_unlock(&g_use);
    if (!st) {
        return false;
    }
    pthread_mutex_lock(&g.mu);
    s->next = g.open;
    g.open = s;
    if (g.chosen[what][0]) {
        stir();     /* looked at from now on, and what changed meanwhile */
    }
    pthread_mutex_unlock(&g.mu);
    return true;
}

void nc_sound_close(NcSound *s)
{
    pthread_mutex_lock(&g.mu);
    for (NcSound **p = &g.open; *p; p = &(*p)->next) {
        if (*p == s) {
            *p = s->next;
            break;
        }
    }
    while (g.moving == s) {
        pthread_cond_wait(&g.still, &g.mu);
    }
    pthread_mutex_unlock(&g.mu);
    pthread_mutex_lock(&g_use);
    SDL_AudioStream *st = s->st;
    s->st = NULL;
    pthread_mutex_unlock(&g_use);
    if (st) {
        end_stream(st);
    }
}

void nc_sound_about(NcSound *s, char *buf, size_t n)
{
    SDL_AudioStream *st = nc_sound_hold(s);
    const SDL_AudioDeviceID dev = st ? SDL_GetAudioStreamDevice(st) : 0;
    SDL_AudioSpec got = {0};
    int frames = 0;
    if (dev) {
        /* (PipeWire runs every client at the graph's quantum, smaller than
         * asked when another client or the system's settings want it: 128
         * frames, 2.7 ms, on one Linux machine) */
        SDL_GetAudioDeviceFormat(dev, &got, &frames);
        snprintf(buf, n, "%s (%s), %d frames a period, %d channels, %d Hz", SDL_GetAudioDeviceName(dev),
                 SDL_GetCurrentAudioDriver(), frames, got.channels, got.freq);
    } else if (st) {
        /* (Android's chosen one, not SDL's) */
        SDL_GetAudioStreamFormat(st, s->what == NC_SOUND_MIC ? &got : NULL, s->what == NC_SOUND_MIC ? NULL : &got);
        snprintf(buf, n, "%s (its own stream), %d channels, %d Hz", device_now(s->what).name, got.channels, got.freq);
    } else {
        snprintf(buf, n, "none");
    }
    nc_sound_release();
}

/* ------------------------------------------------------------ the moves */

/* another stream in the place of s's, on the device id, as its user left it */
static void move(NcSound *s, unsigned id)
{
    const bool rec = s->what == NC_SOUND_MIC;
    SDL_AudioSpec own;
    SDL_GetAudioStreamFormat(nc_sound_hold(s), rec ? NULL : &own, rec ? &own : NULL);
    nc_sound_release();
    SDL_AudioStream *st = new_stream(s, id, &own);
    SDL_AudioStream *old = NULL;
    if (st) {
        old = nc_sound_hold(s);
        pause_stream(old, true);        /* (no callback of the old one's with the new one's) */
        SDL_GetAudioStreamFormat(old, rec ? NULL : &own, rec ? &own : NULL);
        SDL_SetAudioStreamFormat(st, rec ? NULL : &own, rec ? &own : NULL);
        SDL_SetAudioStreamGain(st, SDL_GetAudioStreamGain(old));
        SDL_SetAudioStreamFrequencyRatio(st, SDL_GetAudioStreamFrequencyRatio(old));
        s->st = st;
        if (!s->paused) {
            pause_stream(st, false);
        }
        nc_sound_release();
        end_stream(old);
    }
    s->id = id;     /* (asked for: one that didn't open isn't tried again until it comes back) */
    char about[NC_SOUND_NAME + 80];
    nc_sound_about(s, about, sizeof(about));
    nc_log("xbased-sound", "%s: now on %s%s", k_what[s->what], about, id ? "" : " (the system's default)");
}

static bool astray(NcSound *s, const unsigned *now)
{
#ifdef __ANDROID__
    SDL_AudioStream *st = nc_sound_hold(s);
    const bool lost = nc_android_sound_lost(st);
    nc_sound_release();
    if (lost) {
        return true;
    }
#endif
    return s->id != now[s->what];
}

static int SDLCALL mover(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g.mu);
    for (unsigned look = 1;; look++) {
#ifdef __ANDROID__
        bool asked = false;     /* time to ask the system again */
        while (!g.stir && !asked) {
            if (g.open && any_chosen()) {
                struct timespec t;
                clock_gettime(CLOCK_REALTIME, &t);
                t.tv_sec++;
                asked = pthread_cond_timedwait(&g.wake, &g.mu, &t) != 0;
            } else {
                pthread_cond_wait(&g.wake, &g.mu);
            }
        }
#else
        while (!g.stir) {
            pthread_cond_wait(&g.wake, &g.mu);
        }
#endif
        /* one that comes back says so more than once, and the settings go
         * through the names to the one wanted: the last of them */
        while (g.stir) {
            g.stir = false;
            pthread_mutex_unlock(&g.mu);
            SDL_Delay(200);
            pthread_mutex_lock(&g.mu);
        }
        pthread_mutex_unlock(&g.mu);
        unsigned now[NC_SOUND_KINDS];
        for (int i = 0; i < NC_SOUND_KINDS; i++) {
            now[i] = device_now(i).id;
        }
        pthread_mutex_lock(&g.mu);
        for (NcSound *s = g.open; s;) {
            if (s->look == look || !astray(s, now)) {
                s = s->next;
                continue;
            }
            s->look = look;     /* (once a look: one that breaks off as it opens waits for the next) */
            g.moving = s;
            pthread_mutex_unlock(&g.mu);
            move(s, now[s->what]);
            pthread_mutex_lock(&g.mu);
            g.moving = NULL;
            pthread_cond_broadcast(&g.still);
            s = g.open;         /* (opened and closed meanwhile) */
        }
    }
    return 0;
}
#endif

void nc_sound_pause(NcSound *s, bool on)
{
    SDL_AudioStream *st = nc_sound_hold(s);
    s->paused = on;
    if (st) {
        pause_stream(st, on);
    }
    nc_sound_release();
}
