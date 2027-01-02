/*
 * xbased native core — KfLowerIrql in guest code (kernel.c
 * install_fast_paths), apart for its test (tests/native/kernel/irql_test.c).
 *
 * The IRQL is the KPCR's byte at fs:[0x24]; the new one comes in CL
 * (fastcall). The kernel is entered, the bytes after these being its call,
 * only for what the drop may let run: interrupts held above DISPATCH_LEVEL
 * (lowering from there), or DPCs and timers waiting for the IRQL (lowering
 * below DISPATCH_LEVEL with fs:[NC_KPCR_DPC_PENDING] set).
 *
 * The IRQL first, then the look at what waits. An interrupt that comes before
 * the drop leaves its DPC in the queue for the look; one that comes after it
 * finds the IRQL low and its DPC runs as it returns. With the look first, an
 * interrupt between the two left a DPC nobody saw: it waited for the next
 * interrupt, and the title's timers behind it (nc_intr_first). The video's
 * next one comes only once that same DPC has run, so a title waiting for a
 * vblank with the sound going round stopped until the USB frame counter
 * turned over, 32.8 s at most (Blinx 2's movies, #936).
 */
#ifndef XBASED_NATIVE_IRQL_CODE_H
#define XBASED_NATIVE_IRQL_CODE_H

#include "native/kernel/kernel.h"

static const uint8_t k_lower_irql[] = {
    0x64, 0x80, 0x3D, 0x24, 0x00, 0x00, 0x00, 0x02,     /* cmp byte fs:[0x24], 2 */
    0x77, 0x17,                                         /* ja kernel */
    0x64, 0x88, 0x0D, 0x24, 0x00, 0x00, 0x00,           /* mov fs:[0x24], cl */
    0x80, 0xF9, 0x02,                                   /* cmp cl, 2 */
    0x73, 0x0A,                                         /* jae done */
    0x64, 0x80, 0x3D, (uint8_t)NC_KPCR_DPC_PENDING, (uint8_t)(NC_KPCR_DPC_PENDING >> 8), 0x00, 0x00,
    0x00,                                               /* cmp byte fs:[DPC_PENDING], 0 */
    0x75, 0x01,                                         /* jne kernel */
    0xC3,                                               /* done: ret */
};

#endif
