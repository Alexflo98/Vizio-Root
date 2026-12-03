/* Early RAM console for the MG186 diagnostic kernel. */
#include <linux/console.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/memblock.h>
#include <linux/mm.h>
#include <asm/cacheflush.h>

#define OWNER_LOG_SIZE (64 * 1024)
#define OWNER_LOG_MAGIC 0x474f4c4f
struct owner_log {
    u32 magic;
    u32 stage;
    u32 used;
    u32 wraps;
    char text[OWNER_LOG_SIZE - 16];
};
static unsigned long owner_log_phys;
static struct owner_log *owner_log_buffer;

/* Written by the diagnostic ARM entry before BSS is cleared. */
unsigned long owner_early_log_phys __attribute__((section(".data"))) = 0;

void __init owner_early_trace(unsigned int stage)
{
    u32 *log;
    if (!owner_early_log_phys)
        return;
    log = __va(owner_early_log_phys);
    log[1] = stage;
    __cpuc_flush_dcache_area(log, 64);
    dsb();
}

static int __init owner_log_setup(char *value)
{
    char *end;
    unsigned long address = memparse(value, &end);
    if (*end || address < 0x00800000 || address < PHYS_OFFSET ||
        address >= 0x27000000 ||
        (address & (OWNER_LOG_SIZE - 1)))
        return -EINVAL;
    if (memblock_reserve(address, OWNER_LOG_SIZE))
        return -ENOMEM;
    owner_log_phys = address;
    return 0;
}
early_param("ownerlog", owner_log_setup);

static void owner_log_write(struct console *console, const char *text,
                            unsigned int length)
{
    struct owner_log *log = owner_log_buffer;
    unsigned int i;
    for (i = 0; i < length; ++i) {
        log->text[log->used++] = text[i];
        if (log->used == sizeof(log->text)) {
            log->used = 0;
            log->wraps++;
        }
    }
    /* Make the latest log visible in DRAM before a hardware reset. */
    __cpuc_flush_dcache_area(log, OWNER_LOG_SIZE);
    dsb();
}

static struct console owner_console = {
    .name = "ownerlog",
    .write = owner_log_write,
    .flags = CON_PRINTBUFFER | CON_ENABLED | CON_ANYTIME,
    .index = -1,
};

void __init owner_bootlog_init(void)
{
    if (!owner_log_phys ||
        !memblock_is_region_memory(owner_log_phys, OWNER_LOG_SIZE) ||
        owner_log_phys + OWNER_LOG_SIZE > __pa(high_memory))
        return;
    owner_log_buffer = __va(owner_log_phys);
    memset(owner_log_buffer, 0, OWNER_LOG_SIZE);
    owner_log_buffer->magic = OWNER_LOG_MAGIC;
    owner_log_buffer->stage = 2;
    register_console(&owner_console);
    pr_emerg("owner_bootlog: early RAM console active at 0x%08lx\n",
             owner_log_phys);
}
