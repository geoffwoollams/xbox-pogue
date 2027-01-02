/*
 * xbased HLE GPU — what a landing in guest memory writes of its range when
 * the guest keeps the ends of it (timeline.c land_edges): only the bytes that
 * land, never the guest's own put back after them.
 */
#ifndef HW_XBOX_HLE_VK_LANDKEEP_H
#define HW_XBOX_HLE_VK_LANDKEEP_H

#include <stdint.h>
#include <string.h>

typedef struct HleLandPiece {
    uint32_t off, len;                  /* from the range's start */
} HleLandPiece;
#define HLE_LAND_PIECES 3

/* The pieces of [pa, pa + len) that land, in order: all of it but its first
 * head and its last tail bytes (the guest's), where only what [need_pa,
 * need_pa + need_len) covers does. Returns how many. */
static inline unsigned hle_land_pieces(uint32_t pa, uint32_t len, uint32_t head, uint32_t tail,
                                       uint32_t need_pa, uint32_t need_len,
                                       HleLandPiece p[HLE_LAND_PIECES])
{
    const uint32_t h = head < len ? head : len, t = tail < len - h ? tail : len - h;
    const uint64_t end = (uint64_t)pa + len, nlo = need_pa, nhi = (uint64_t)need_pa + need_len;
    const uint64_t cut[4] = { pa, (uint64_t)pa + h, end - t, end };
    unsigned n = 0;
    for (unsigned k = 0; k < 3; k++) {
        uint64_t lo = cut[k], hi = cut[k + 1];
        if (k != 1) {                   /* an end the guest keeps */
            lo = nlo > lo ? nlo : lo;
            hi = nhi < hi ? nhi : hi;
        }
        if (lo >= hi) {
            continue;
        }
        if (n && p[n - 1].off + p[n - 1].len == (uint32_t)(lo - pa)) {
            p[n - 1].len += (uint32_t)(hi - lo);
        } else {
            p[n].off = (uint32_t)(lo - pa);
            p[n++].len = (uint32_t)(hi - lo);
        }
    }
    return n;
}

/* [off, off + len) of src to the same place in dst, but for what is in no piece */
static inline void hle_land_copy(uint8_t *dst, const uint8_t *src, size_t off, size_t len,
                                 const HleLandPiece *p, unsigned n)
{
    for (unsigned k = 0; k < n; k++) {
        const size_t lo = off > p[k].off ? off : p[k].off;
        const size_t pe = (size_t)p[k].off + p[k].len, hi = off + len < pe ? off + len : pe;
        if (lo < hi) {
            memcpy(dst + lo, src + lo, hi - lo);
        }
    }
}

#endif
