/*
 * xbased native core — the sound devices: the games' and the menu's sound,
 * the Communicator's microphone and its earpiece, each on the device the
 * settings name or, with none named or that one away, on the system's
 * default (sounddev.c).
 */
#ifndef NATIVE_DEV_SOUNDDEV_H
#define NATIVE_DEV_SOUNDDEV_H

#include <SDL3/SDL_audio.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { NC_SOUND_OUT, NC_SOUND_MIC, NC_SOUND_VOICE, NC_SOUND_KINDS };

#define NC_SOUND_NAME 160       /* a device's name, its end counted */
#define NC_SOUND_DEVICES 32     /* as many as are looked at */

/* The system's sound started, once for the process; false: there is none */
bool nc_sound_up(void);
/* The device one of them goes to, by its name as nc_sound_devices gives it
 * ("" or NULL: the system's default). At any time, as often as wanted: what
 * is open moves to it by itself, on a thread of its own. */
void nc_sound_choose(int what, const char *name);
/* The names of the devices there now: how many, up to NC_SOUND_DEVICES */
int nc_sound_devices(int what, char (*names)[NC_SOUND_NAME]);
/* The speakers of the one it would open on now, 0 when they aren't known */
int nc_sound_channels(int what);

/* A sound: an SDL_AudioStream on its device. Its stream is another after a
 * move, so it's only used between hold and release, briefly. */
typedef struct NcSound {
    SDL_AudioStream *st;
    int what, frames;
    unsigned id;                /* the device asked for, 0 the default */
    unsigned look;              /* the last look at the devices that moved it */
    bool paused;
    SDL_AudioStreamCallback cb;
    void *user;
    struct NcSound *next;
} NcSound;

/* Opened paused. frames: how many the device is to take at a time (0: its
 * own choice); cb as SDL_OpenAudioDeviceStream's. False: no device at all. */
bool nc_sound_open(NcSound *s, int what, const SDL_AudioSpec *spec, int frames, SDL_AudioStreamCallback cb,
                   void *user);
/* No callback of its comes once this is back. */
void nc_sound_close(NcSound *s);
void nc_sound_pause(NcSound *s, bool on);
/* The stream, NULL when it isn't open; nc_sound_release after it in either
 * case. */
SDL_AudioStream *nc_sound_hold(NcSound *s);
void nc_sound_release(void);
/* What it plays on, for the log */
void nc_sound_about(NcSound *s, char *buf, size_t n);

#ifdef __cplusplus
}
#endif

#endif
