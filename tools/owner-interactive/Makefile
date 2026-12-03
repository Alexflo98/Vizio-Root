obj-m += simplefb.o owner_scanout.o owner_watchdog.o

# Copy simplefb.c from the exact zero-base owner kernel tree and owner_scanout.c
# (patched for CONFIG_PHYS_OFFSET == 0) into this directory before invoking kbuild.
# Never load these modules on the stock kernel.
ccflags-y += -mlong-calls
