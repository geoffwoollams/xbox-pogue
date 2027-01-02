/*
 * xbased HLE GPU — the places of the surfaces sampled as textures in the
 * image set, found by the surface's id: an entry for each way one is read
 * (its byte order, its own feedback loop). The table has no size: it grows
 * with the surfaces a game keeps.
 *
 * It was an array of 256, looked through from its start at each draw. The
 * decoder keeps up to 768 surfaces (pb/pbdraw.c), and the ones past the
 * array's end were sampled white until xbased was closed: Conker: Live &
 * Reloaded keeps a map of the lights on each of its characters, and after a
 * dozen of its scenes helmets and bare skin came out white (#954, #650).
 *
 * No Vulkan here (the handles as 64-bit words), so the host tests run it.
 */
#ifndef HLE_VK_SLOTTAB_H
#define HLE_VK_SLOTTAB_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define HLE_SLOTTAB_HEADS 256u      /* a power of two */

typedef struct HleSlotEnt {
    uint32_t id, how;               /* the surface, the way it is read */
    uint32_t next;                  /* its chain's next entry, or the free ones', + 1 (0: none) */
    uint32_t slot;                  /* its place in the image set */
    uint64_t view, cube, gen;       /* what the place holds (the owner's) */
} HleSlotEnt;

typedef struct HleSlotTab {
    HleSlotEnt *e;
    uint32_t n, cap;                /* entries ever used, room for */
    uint32_t free;                  /* the first of the ones given back, + 1 */
    uint32_t head[HLE_SLOTTAB_HEADS];   /* by the id's low bits: a chain's first entry, + 1 */
} HleSlotTab;

/* id's entry for how, NULL without one (good until the next is added) */
static inline HleSlotEnt *hle_slottab_get(const HleSlotTab *t, uint32_t id, uint32_t how)
{
    for (uint32_t i = t->head[id & (HLE_SLOTTAB_HEADS - 1)]; i; i = t->e[i - 1].next) {
        if (t->e[i - 1].id == id && t->e[i - 1].how == how) {
            return &t->e[i - 1];
        }
    }
    return NULL;
}

/* An entry for id read as how, which has none yet; NULL without memory */
static inline HleSlotEnt *hle_slottab_add(HleSlotTab *t, uint32_t id, uint32_t how)
{
    uint32_t i = t->free;
    if (i) {
        t->free = t->e[i - 1].next;
    } else {
        if (t->n == t->cap) {
            const uint32_t cap = t->cap ? 2 * t->cap : 256;
            HleSlotEnt *e = realloc(t->e, cap * sizeof(*e));
            if (!e) {
                return NULL;
            }
            t->e = e;
            t->cap = cap;
        }
        i = ++t->n;
    }
    uint32_t *head = &t->head[id & (HLE_SLOTTAB_HEADS - 1)];
    t->e[i - 1] = (HleSlotEnt){ .id = id, .how = how, .next = *head };
    *head = i;
    return &t->e[i - 1];
}

/* The surface goes: its entries given to gone(), then free */
static inline void hle_slottab_drop(HleSlotTab *t, uint32_t id, void (*gone)(const HleSlotEnt *e))
{
    for (uint32_t *at = &t->head[id & (HLE_SLOTTAB_HEADS - 1)]; *at;) {
        const uint32_t i = *at;
        HleSlotEnt *e = &t->e[i - 1];
        if (e->id != id) {
            at = &e->next;
            continue;
        }
        gone(e);
        *at = e->next;
        e->next = t->free;
        t->free = i;
    }
}

/* Every entry and the table's memory gone */
static inline void hle_slottab_clear(HleSlotTab *t)
{
    free(t->e);
    memset(t, 0, sizeof(*t));
}

#endif
