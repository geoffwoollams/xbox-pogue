/*
 * xbased native core — spin-waits in the title's code: a loop that only
 * reads memory and compares, until an interrupt or another thread changes
 * what it reads (Halo 2 waits for its vblank count so, ~25 ms a frame).
 * The translators end such a loop's first block with NC_SYSOP_SPIN
 * (cpu.h), and the kernel lets the host's thread sleep until the next
 * interrupt instead of spinning (ke.c nc_ke_spin).
 */
#ifndef NC_CPU_SPIN_H
#define NC_CPU_SPIN_H

#include <stdbool.h>
#include <stdint.h>

#include <Zydis/Zydis.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the guest code at eip begins a spin-wait: its instructions up to
 * the last jump back to eip (*end: the first byte after it) only load from
 * memory, compare and branch, write no memory, and every register they
 * write is written before it is read in each pass, so a pass changes
 * nothing that the next one could see. readable(va, n): the guest bytes
 * can be read, base + va on the host (NULL where the guest's addresses are
 * the host's). The loop's loads are kept for nc_spin_reads. */
bool nc_spin_analyze(const ZydisDecoder *dec, const uint8_t *base, uint32_t eip, bool (*readable)(uint32_t va, uint32_t n),
                     uint32_t *end);

/* The addresses the spin-wait at eip loads from with these registers (x86
 * order): how many, at most max; -1 if no spin-wait at eip is known. */
int nc_spin_reads(uint32_t eip, const uint32_t gpr[8], uint32_t *ea, int max);

/* The loop at eip is no spin-wait from now on (what it reads changes without
 * an interrupt: a device's write, the GPU's semaphore): nc_spin_analyze
 * refuses it, its block translated again by the caller runs it as it is. */
void nc_spin_refuse(uint32_t eip);

/* Every loop found and refused forgotten (the CPU's end, nc_cpu_destroy):
 * the next run starts with none, as a fresh process does. */
void nc_spin_reset(void);

#ifdef __cplusplus
}
#endif

#endif
