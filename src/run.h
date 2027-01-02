/* xbased as the rest of the program sees it: starting a game's run, stopping it, and what is asked of it meanwhile.
 *
 * Everything here is called from the window's thread, except run_state_save. */
#ifndef XBOX_POGUE_RUN_H
#define XBOX_POGUE_RUN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SDL_Window SDL_Window;

/* ---- once */

/* Takes the bottom 4 GiB of the process for the console's memory, before anything else is there: first thing in main. */
void run_reserve_memory(void);
/* What this computer lacks to run games, in English, or null. */
const char *run_unfit(void);
/* Where xbased's lines go; null: nowhere. */
void run_set_log(FILE *file);
/* Those said so far are in the file, this many milliseconds at most. From a crash handler too. */
void run_finish_log(int milliseconds);
/* The graphics card, with the folder for made shaders. `why` is filled in if it fails. */
bool run_open_graphics(const char *cache_folder, char *why, size_t size);
/* Its name, and its own memory in MiB; 0 for a processor's graphics. */
const char *run_graphics_name(void);
int run_graphics_memory(void);

/* The console's hard disk, a folder. Once, before the first run. Partitions 3 to 5, where games keep copies of what is on the
 * disc, are in memory; what is in them at the end is in one file there, for the next time. */
void run_set_hard_disk(const char *path);
/* After it, before the first run: a folder of the first partition ("\\TDATA\\4d530064\\$u") is this one, which is only
 * read. False: there are too many, or a path is too long. */
bool run_add_content(const char *folder, const char *path);

/* Whether this game is fine with a disc as fast as the computer's, and better for it. */
bool run_disc_can_be_fast(uint32_t title_id);

/* ---- a run: from a start to a stop. A saved state and a game that starts another of its programs each make a new one */

typedef struct RunStart {
    const char *disc;               /* a disc image, or the default.xbe of a folder */
    const char *hard_disk;          /* a folder */
    const char *const *options;     /* xbased's own, NAME=VALUE, and how many */
    int option_count;
    const char *state;              /* a saved state's file, or null */
    const char *patch_folder;       /* patches and cheats, ending in a slash: it is written in */
    const char *shipped_patches;    /* more of them, beside the program */
    const char *const *patches;     /* the ones that are on, mod=NAME or cheat=NAME, and how many */
    int patch_count;
    bool relaunch;                  /* the last run ended to start another program of the game */
    bool widescreen, fxaa;
    int upscale;                    /* 0 smooth, 1 FSR, 2 sharp */
} RunStart;

/* False: the disc can't be opened, or an option isn't one (`bad_option`). */
bool run_start(const RunStart *start, const char **bad_option);

enum { RUN_STARTING, RUN_GOING, RUN_OVER };
int run_state(void);

/* How a run that is over ended */
enum {
    RUN_QUIT,                       /* the game left for the dashboard, or turned the console off */
    RUN_RELAUNCH,                   /* it wants another of its programs started */
    RUN_CRASHED,
    RUN_CANT_START,
    RUN_NO_GRAPHICS,
    RUN_GRAPHICS_LOST,
    RUN_BAD_STATE
};
int run_ending(void);
/* What went wrong, in English, or null; also while the run goes on, if it is to be ended for it. */
const char *run_trouble(void);

/* Ends the run, in two parts. The first can take long if the graphics driver does, and may be called on another thread while
 * run_present goes on; the second takes a moment. `relaunch`: another program of the game is started next. */
void run_stop_wait(bool relaunch);
void run_stop_end(bool relaunch);
/* Where a stop is held up, or null. Any thread. */
const char *run_stop_step(void);
/* Whether the graphics driver is making a shader, which may hold a stop up. `made` changes with each that is done. Any thread. */
bool run_stop_builds(unsigned *made);
/* Before the process ends, instead of those two: the game stops, its files are finished and closed, and the shaders made so far
 * are written down. Shaders still being made, the graphics and the memory aren't waited for. While another thread is in
 * run_stop_wait it may be called once run_halted. */
void run_quit(void);
bool run_halted(void);
/* After run_quit: what the game leaves in partitions 3 to 5 is written down, this many milliseconds at most. Whether it is; if
 * not, those of the time before stay. Another process may use the hard disk meanwhile. */
bool run_keep_cache_drives(int milliseconds);

/* Whether something is being written that would be cut short: a saved state, or the game's files at a run's end. Any thread. */
bool run_writes(void);
/* Before the process ends while the run is stuck: what the game has written is on its way to the disk, this many milliseconds
 * at most. Whether all is. Any thread. */
bool run_finish_files(int milliseconds);
/* For tests. Shaders made beside the game take this much longer; the next stop never ends. */
void run_slow_shaders(int milliseconds);
void run_get_stuck(void);
/* For tests: the graphics card is lost, as the driver says or by crashing where it is asked; the window's surface is lost. */
void run_lose_graphics(void);
void run_crash_driver(void);
void run_lose_surface(void);

void run_set_paused(bool paused);
/* Whether the game is being played with other consoles: it sent something, and was sent something, in the last 3 seconds. */
bool run_linked(void);
void run_set_volume(int percent);

/* A controller as the console's: analogue buttons 0 to 255, up and right more than 0. */
enum {
    PAD_UP = 0x01, PAD_DOWN = 0x02, PAD_LEFT = 0x04, PAD_RIGHT = 0x08,
    PAD_START = 0x10, PAD_BACK = 0x20, PAD_LEFT_STICK = 0x40, PAD_RIGHT_STICK = 0x80
};
enum { PAD_A, PAD_B, PAD_X, PAD_Y, PAD_BLACK, PAD_WHITE, PAD_LEFT_TRIGGER, PAD_RIGHT_TRIGGER, PAD_ANALOGUES };
typedef struct Pad {
    uint16_t buttons;
    uint8_t analogue[PAD_ANALOGUES];
    int16_t left_x, left_y, right_x, right_y;
} Pad;
void run_set_pad(int player, const Pad *pad);
void run_rumble(int player, uint16_t *strong, uint16_t *weak);
/* Which players have a controller, a bit each. */
void run_set_players(unsigned mask);
/* From the crash handler: a shader that the graphics driver crashed on is noted. */
void run_crashed(void);
/* From the crash handler: this thread asked the driver how far the graphics card is, or the card was lost before. The driver
 * can crash there when it should say that the card is lost. It is taken as lost with run_lose_graphics, not in the handler. */
bool run_graphics_crashed(void);

/* ---- saved states */

/* Whether one can be made now. */
bool run_can_save(void);
/* Makes one; on a thread of its own, while the window's goes on. Returns what went wrong, or null. */
const char *run_save_state(const char *path);
/* What stops this one from being loaded into the run that is going, or null. */
const char *run_state_unfit(const char *path);

/* ---- the picture */

typedef struct RunVertex { float x, y, u, v; uint32_t rgba; } RunVertex;

/* The window's size in pixels, and how many of its rows at the top aren't the game's. */
void run_set_window(SDL_Window *window, int width, int height, int top);
/* The display's refresh in nanoseconds, or 0. */
void run_set_refresh(uint64_t nanoseconds);
/* Shows what is new, waiting for the display or the game as needed. False: nothing can be shown now. */
bool run_present(void);
/* Pictures drawn over the game's, red green blue alpha in bytes, premultiplied; 0: no room. */
uint32_t run_picture_new(int width, int height);
void run_picture_put(uint32_t picture, int x, int y, int width, int height, const void *rgba, int stride);
void run_picture_free(uint32_t picture);
/* Two triangles for each picture, in order. */
void run_draw_over(const RunVertex *vertices, const uint32_t *pictures, int count);

/* The game's picture alone, or the whole window, as a BMP file once it is shown next. */
void run_take_picture(const char *path, bool whole_window);
/* 1: written, -1: not, 0: not yet. */
int run_picture_taken(const char *path);

void run_show_fps(bool show);
float run_fps(void);
/* Frames the game has shown. */
uint64_t run_frames(void);
/* How often the sound device asked for more since this was last called, and how often there wasn't enough: a gap. */
void run_sound(uint32_t *asked, uint32_t *gaps);

#ifdef __cplusplus
}
#endif

#endif
