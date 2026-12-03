/* SPDX-License-Identifier: MIT
 * Runtime-configured decompressor RAM logger for MG186 zero-compile per-boot binding.
 * Reads the per-boot held log buffer physical address from OWNDCFG1 via
 * owner_decomp_log_phys_get() (position-independent PC-relative load in head.S).
 * If log_phys is 0 or out of bounds, logging silently becomes a safe no-op.
 */
#ifndef OWNER_DECOMPRESS_LOG_RUNTIME_H
#define OWNER_DECOMPRESS_LOG_RUNTIME_H

extern unsigned long owner_decomp_log_phys_get(void);

struct owner_decomp_log {
    unsigned int magic, stage, used, wraps;
    char text[65536 - 16];
};

static inline unsigned long owner_decomp_phys(void)
{
    unsigned long p = owner_decomp_log_phys_get();
    if (!p || (p & 0xffffUL) || p < 0x00800000UL || p >= 0x27000000UL)
        return 0;
    return p;
}

static void owner_decomp_flush(unsigned long base)
{
    unsigned long p;
    if (!base)
        return;
    for (p = base; p < base + 65536UL; p += 32UL)
        asm volatile("mcr p15, 0, %0, c7, c14, 1" : : "r" (p) : "memory");
    asm volatile("dsb sy" : : : "memory");
}

static void owner_decomp_init(void)
{
    unsigned long base = owner_decomp_phys();
    volatile struct owner_decomp_log *log;
    if (!base)
        return;
    log = (volatile struct owner_decomp_log *)base;
    log->magic = 0x474f4c4fU;
    log->stage = 10;
    log->used = 0;
    log->wraps = 0;
    owner_decomp_flush(base);
}

static void putstr(const char *p)
{
    unsigned long base = owner_decomp_phys();
    volatile struct owner_decomp_log *log;
    if (!base)
        return;
    log = (volatile struct owner_decomp_log *)base;
    if (log->magic != 0x474f4c4fU || log->used >= sizeof(log->text)) {
        owner_decomp_init();
        log->stage = 9;
    }
    while (*p) {
        log->text[log->used++] = *p++;
        if (log->used == sizeof(log->text)) {
            log->used = 0;
            log->wraps++;
        }
    }
    owner_decomp_flush(base);
}

/* Explicit clean/invalidate by MVA to PoC so the uncompressed kernel is visible
 * after MMU-off branch (proven necessary on MG186 Cortex-A53). */
static void owner_decomp_commit_output(unsigned long start, unsigned long size)
{
    unsigned long addr;
    unsigned long base = owner_decomp_phys();
    if (size > 0 && size <= 32UL * 1024UL * 1024UL) {
        for (addr = start & ~31UL; addr < start + size; addr += 32UL)
            asm volatile("mcr p15, 0, %0, c7, c14, 1" : : "r" (addr) : "memory");
        asm volatile("dsb sy" : : : "memory");
    }
    if (base) {
        volatile unsigned int *meta = (volatile unsigned int *)base;
        meta[1] = 13;
        owner_decomp_flush(base);
    }
}

static void owner_decomp_done(void)
{
    unsigned long base = owner_decomp_phys();
    volatile struct owner_decomp_log *log;
    if (!base)
        return;
    log = (volatile struct owner_decomp_log *)base;
    log->stage = 11;
    owner_decomp_flush(base);
}

#endif
