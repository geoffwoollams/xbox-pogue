/* The console's list of nicknames, which games can take a name from: Halo calls the console by the first one in System Link.
 * The player's name (names.h) is put first in it; the names games wrote there stay behind it. Another copy on the network with
 * the same name is told apart: the list is written again if that is heard before the game reads it. */
#ifndef XBOX_POGUE_NICKNAME_H
#define XBOX_POGUE_NICKNAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { NICKNAME_MESSAGE = 137 };    /* room for what nickname_say writes: 1 + 8 + NAMES_MESSAGE */

typedef struct NicknameSetup {
    const char *given;              /* the player's name; empty: one is drawn */
    const char *folder;             /* this program's data */
    const char *hard_disk;          /* the console's, within it */
    uint32_t title;                 /* the game */
    void (*log)(const char *line);
} NicknameSetup;

/* Once, before the game runs. */
void nickname_start(const NicknameSetup *setup);
/* Now and then on the thread that started it. linked: the game is being played with other consoles. */
void nickname_update(bool linked);

/* For the network, on any thread: what to tell the other copies, 0 bytes if nothing, and what one of them told. */
size_t nickname_say(uint8_t message[NICKNAME_MESSAGE]);
void nickname_hear(const uint8_t *message, size_t size);

#ifdef __cplusplus
}
#endif

#endif
