/* Separate from the reserved-memory table walker; metadata registration only. */
#include <linux/types.h>
#include <linux/init.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/owner_aproc_retained_ram.h>

int __init owner_aproc_retained_ram_setup(struct reserved_mem *rmem);
RESERVEDMEM_OF_DECLARE(owner_aproc_retained_ram, OWNER_APROC_RETAINED_RAM_COMPAT,
	owner_aproc_retained_ram_setup);
