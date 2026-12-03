/* Diagnostic decompressor output into a caller-owned, retained RAM allocation.
 * Define OWNER_DECOMP_LOG_PHYS to the verified allocation for this boot only.
 * Included by arch/arm/boot/compressed/misc.c in place of its serial putstr.
 */
#ifndef OWNER_DECOMP_LOG_PHYS
#error "Set OWNER_DECOMP_LOG_PHYS to the allocated boot-log buffer"
#endif
struct owner_decomp_log {
    unsigned int magic, stage, used, wraps;
    char text[65536 - 16];
};
static void owner_decomp_flush(void)
{
    unsigned long p;
    for (p = OWNER_DECOMP_LOG_PHYS; p < OWNER_DECOMP_LOG_PHYS + 65536; p += 32)
        asm volatile("mcr p15, 0, %0, c7, c14, 1" : : "r" (p) : "memory");
    asm volatile("dsb sy" : : : "memory");
}
static void owner_decomp_init(void)
{
    volatile struct owner_decomp_log *log = (void *)OWNER_DECOMP_LOG_PHYS;
    log->magic = 0x474f4c4f;
    log->stage = 10;
    log->used = 0;
    log->wraps = 0;
    owner_decomp_flush();
}
static void putstr(const char *p)
{
    volatile struct owner_decomp_log *log = (void *)OWNER_DECOMP_LOG_PHYS;
    if (log->magic != 0x474f4c4f || log->used >= sizeof(log->text)) {
        owner_decomp_init();
        log->stage = 9; /* An error printed before decompressor initialization. */
    }
    while (*p) {
        log->text[log->used++] = *p++;
        if (log->used == sizeof(log->text)) {
            log->used = 0;
            log->wraps++;
        }
    }
    owner_decomp_flush();
}
static void owner_decomp_done(void)
{
    volatile struct owner_decomp_log *log = (void *)OWNER_DECOMP_LOG_PHYS;
    log->stage = 11;
    owner_decomp_flush();
}

static unsigned int owner_decomp_hash(const volatile unsigned char *p,
                                     unsigned long length)
{
    unsigned int hash = 2166136261U;
    while (length--)
        hash = (hash ^ *p++) * 16777619U;
    return hash;
}

static void owner_decomp_input_snapshot(const unsigned char *input,
                                       unsigned long length,
                                       unsigned char *output)
{
    volatile unsigned int *meta = (void *)OWNER_DECOMP_LOG_PHYS;
    volatile unsigned char *bytes = (void *)OWNER_DECOMP_LOG_PHYS;
    unsigned long address = (unsigned long)output;
    unsigned int i, ttbr;
    meta[191] = 0x31504e49; /* INP1 */
    meta[192] = (unsigned long)input;
    meta[193] = length;
    meta[194] = address;
    for (i = 0; i < 128 && i < length; ++i)
        bytes[800 + i] = input[i];
    meta[195] = owner_decomp_hash(input, length);
    asm volatile("mrc p15, 0, %0, c2, c0, 0" : "=r" (ttbr));
    meta[232] = ttbr;
    meta[233] = *(volatile unsigned int *)(ttbr & ~16383UL);
    asm volatile("mcr p15, 0, %0, c7, c8, 0\n\tisb"
                 : : "r" (address) : "memory");
    asm volatile("mrc p15, 0, %0, c7, c4, 0" : "=r" (meta[234]));
    meta[1] = 14;
    owner_decomp_flush();
}

/* Only called after the watchdog-guarded handoff has abandoned the old kernel. */
static void owner_decomp_write_probe(unsigned long address, unsigned int slot)
{
    volatile unsigned int *meta = (void *)OWNER_DECOMP_LOG_PHYS;
    volatile unsigned int *word = (void *)address;
    unsigned int original = *word, test = original ^ 0xa55a3cc3U;
    meta[slot] = address;
    meta[slot + 1] = original;
    *word = test;
    asm volatile("dsb sy" : : : "memory");
    meta[slot + 2] = *word;
    asm volatile("mcr p15, 0, %0, c7, c14, 1\n\tdsb sy"
                 : : "r" (address) : "memory");
    meta[slot + 3] = *word;
    *word = original;
    asm volatile("mcr p15, 0, %0, c7, c14, 1\n\tdsb sy"
                 : : "r" (address) : "memory");
    meta[slot + 4] = *word;
    owner_decomp_flush();
}

/* The generic set/way path did not expose the new entry bytes on this TV. */
static void owner_decomp_commit_image(unsigned long start, unsigned long size)
{
    volatile unsigned int *meta = (void *)OWNER_DECOMP_LOG_PHYS;
    volatile unsigned char *bytes = (void *)OWNER_DECOMP_LOG_PHYS;
    volatile unsigned char *output = (void *)start;
    unsigned long address;
    unsigned int i;

    meta[127] = 0x3154554f; /* OUT1 */
    meta[128] = start;
    meta[129] = size;
    meta[130] = owner_decomp_hash(output, size);
    for (i = 0; i < 64; ++i)
        bytes[528 + i] = output[i];
    asm volatile("mrc p15, 1, %0, c0, c0, 1" : "=r" (meta[165]));
    asm volatile("mrc p15, 0, %0, c0, c1, 5" : "=r" (meta[166]));
    asm volatile("mrc p15, 0, %0, c0, c0, 1" : "=r" (meta[167]));
    asm volatile("mrc p15, 0, %0, c1, c0, 0" : "=r" (meta[168]));
    meta[1] = 12;
    owner_decomp_flush();
    for (address = start & ~31UL; address < start + size; address += 32)
        asm volatile("mcr p15, 0, %0, c7, c14, 1"
                     : : "r" (address) : "memory");
    asm volatile("dsb sy" : : : "memory");
    for (i = 0; i < 64; ++i)
        bytes[592 + i] = output[i];
    meta[1] = 13;
    owner_decomp_flush();
    meta[255] = 0x31524257; /* WBR1 */
    owner_decomp_write_probe(start, 256);
    owner_decomp_write_probe(start + size - 4, 264);
    owner_decomp_write_probe(OWNER_DECOMP_LOG_PHYS + 4096, 272);
    for (i = 0, address = start; address < start + size; ++i, address += 65536) {
        unsigned long length = start + size - address;
        if (length > 65536)
            length = 65536;
        meta[512 + i] = owner_decomp_hash((void *)address, length);
    }
    meta[280] = i;
    meta[1] = 15;
    owner_decomp_flush();
}
