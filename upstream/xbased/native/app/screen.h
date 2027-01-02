/*
 * xbased — the screen its window is on, and its full screen there (screen.c).
 */
#ifndef NC_APP_SCREEN_H
#define NC_APP_SCREEN_H

#include <SDL3/SDL_video.h>
#include <stdbool.h>

#define SCREEN_NAME 160
#define SCREEN_MAX 32

/* The screen chosen in the settings (monitor=), by its name as screen_list
 * gives it; NULL or "": none. Cheap, it may be told every frame. */
void screen_choose(const char *name);
/* The names of those connected (at most SCREEN_MAX), how many */
int screen_list(char (*names)[SCREEN_NAME]);
/* The chosen one, or the system's main one while there is none */
SDL_DisplayID screen_now(void);

/* The new window, not shown yet: on the chosen screen, else as it is (center:
 * in the middle of the main one) */
void screen_start(SDL_Window *w, bool center);
/* Each frame: the window moved as another screen is chosen, or the chosen
 * one is connected or goes */
void screen_follow(SDL_Window *w);

/* Full screen or not (nothing while it's so already). at60 (fsrate=60): in
 * the screen's highest mode that is a multiple of 60 Hz; the desktop's
 * otherwise. toggle: the other way, in the mode last told. */
void screen_full(SDL_Window *w, bool on, bool at60);
void screen_toggle(SDL_Window *w);
/* The refresh rate of the window's screen, as the desktop has it (Hz, rounded;
 * 60 if unknown, never under it) */
int screen_hz(SDL_Window *w);

#endif
