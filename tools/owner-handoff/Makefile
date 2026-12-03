# Build the owner_handoff.ko warm-handoff module for MG186 (Linux 3.18.25, ARM).
#
# The module MUST be built against the same kernel source + config as the running
# stock kernel, or its vermagic will not match and insmod will refuse it. Point
# KDIR at the matching 3.18.25 tree (e.g. the gcc48 kernel-build source used for
# the owner kernel) and use the same Linaro gcc 4.8 toolchain.
#
#   make KDIR=/path/to/linux-3.18.25 \
#        CROSS_COMPILE=arm-linux-gnueabihf-
#
# Output: owner_handoff.ko

obj-m := owner_handoff.o

# Default build: owner_handoff.c only. The module performs the MMU-off handoff via
# the kernel's own soft_restart / cpu_reset, so the standalone handoff_asm.S stub is
# NOT compiled in. To include it as a last resort (only meaningful once you have made
# its page identity-mapped — see handoff_asm.S and the README), rename owner_handoff.c
# to handoff_main.c and uncomment:
#   obj-m          := owner_handoff.o
#   owner_handoff-y := handoff_main.o handoff_asm.o

KDIR          ?= /lib/modules/$(shell uname -r)/build
ARCH          ?= arm
CROSS_COMPILE ?= arm-linux-gnueabihf-

PWD := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) clean

.PHONY: all clean
