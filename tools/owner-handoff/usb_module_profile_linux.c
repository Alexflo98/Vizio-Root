/* SPDX-License-Identifier: MIT */
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/kallsyms.h>
#include <linux/uaccess.h>
#include <linux/sysfs.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "usb_module_profile_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_SYSFS) || !defined(CONFIG_KALLSYMS_ALL) || \
    !defined(CONFIG_MODULE_UNLOAD) || defined(CONFIG_MODULE_FORCE_UNLOAD) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || defined(CONFIG_DEBUG_LOCK_ALLOC) || \
    CONFIG_PHYS_OFFSET != 0
#error "USB module profile requires the reviewed stock MG186 ARM32 ABI"
#endif
#ifndef OWNER_USB_MODULE_PROFILE_DATA
#error "An immutable generated USB module profile data include is required"
#endif
#include OWNER_USB_MODULE_PROFILE_DATA

extern struct mutex module_mutex;

/* Source-private stock metadata mirrors. Never invoke their callbacks. */
struct owner_module_sect_attr {
    struct module_attribute mattr;
    char *name;
    unsigned long address;
};
struct owner_module_sect_attrs {
    struct attribute_group group;
    unsigned int count;
    struct owner_module_sect_attr attrs[0];
};
struct owner_module_notes_attrs {
    struct kobject *dir;
    unsigned int count;
    struct bin_attribute attrs[0];
};

static void check_layout(void)
{
    BUILD_BUG_ON(sizeof(unsigned long) != 4 || sizeof(void *) != 4);
    BUILD_BUG_ON(sizeof(struct module) != 344);
    BUILD_BUG_ON(offsetof(struct module, state) != 0);
    BUILD_BUG_ON(offsetof(struct module, module_init) != 196);
    BUILD_BUG_ON(offsetof(struct module, module_core) != 200);
    BUILD_BUG_ON(offsetof(struct module, init_size) != 204);
    BUILD_BUG_ON(offsetof(struct module, core_size) != 208);
    BUILD_BUG_ON(offsetof(struct module, init_text_size) != 212);
    BUILD_BUG_ON(offsetof(struct module, core_text_size) != 216);
    BUILD_BUG_ON(offsetof(struct module, init_ro_size) != 220);
    BUILD_BUG_ON(offsetof(struct module, sect_attrs) != 300);
    BUILD_BUG_ON(offsetof(struct module, notes_attrs) != 304);
    BUILD_BUG_ON(sizeof(struct owner_module_sect_attrs) != 20);
    BUILD_BUG_ON(offsetof(struct owner_module_sect_attrs, count) != 16);
    BUILD_BUG_ON(sizeof(struct owner_module_sect_attr) != 36);
    BUILD_BUG_ON(offsetof(struct owner_module_sect_attr, name) != 28);
    BUILD_BUG_ON(offsetof(struct owner_module_sect_attr, address) != 32);
    BUILD_BUG_ON(sizeof(struct owner_module_notes_attrs) != 8);
    BUILD_BUG_ON(offsetof(struct owner_module_notes_attrs, count) != 4);
    BUILD_BUG_ON(sizeof(struct bin_attribute) != 28);
    BUILD_BUG_ON(offsetof(struct bin_attribute, attr) != 0);
    BUILD_BUG_ON(offsetof(struct bin_attribute, size) != 8);
    BUILD_BUG_ON(offsetof(struct bin_attribute, private) != 12);
    BUILD_BUG_ON(offsetof(struct bin_attribute, read) != 16);
    BUILD_BUG_ON(OWNER_USB_PROFILE_SECTION_COUNT != 9);
    BUILD_BUG_ON(OWNER_USB_PROFILE_SYMBOL_COUNT != 38);
    BUILD_BUG_ON(OWNER_USB_PROFILE_ROW_COUNT != 4);
    BUILD_BUG_ON(OWNER_USB_PROFILE_FIELD_COUNT != 6);
    BUILD_BUG_ON(OWNER_USB_PROFILE_BUILD_ID_BYTES > OWNER_USB_MODULE_COMPARE_BYTES);
    BUILD_BUG_ON(OWNER_USB_PROFILE_DRIVER_NAME_BYTES > OWNER_USB_MODULE_COMPARE_BYTES);
    BUILD_BUG_ON(OWNER_USB_MODULE_COMPARE_BYTES & 3);
}

static int stock_services(void)
{
    check_layout();
    return (unsigned long)&module_mutex == 0xc05d3b18UL &&
        (unsigned long)mutex_trylock == 0xc040b310UL &&
        (unsigned long)mutex_unlock == 0xc040b39cUL &&
        (unsigned long)find_module == 0xc007a30cUL &&
        (unsigned long)try_module_get == 0xc007a60cUL &&
        (unsigned long)probe_kernel_read == 0xc009ed30UL &&
        (unsigned long)kallsyms_lookup_name == 0xc007e1ccUL &&
        (unsigned long)memcpy == 0xc01c0680UL;
}

static int read_target(void *to, unsigned long from, unsigned long bytes)
{
    if (!from || !bytes || from > ~0UL - (bytes - 1)) return -EINVAL;
    return probe_kernel_read(to, (const void *)from, bytes) ? -EFAULT : 0;
}

static int add_address(unsigned long base, unsigned long offset, unsigned long *out)
{
    if (base > ~0UL - offset) return -ERANGE;
    *out = base + offset;
    return 0;
}

static int inside(unsigned long address, unsigned long bytes,
    unsigned long base, unsigned long total)
{
    return bytes && total && base <= ~0UL - (total - 1) &&
        address >= base && address - base < total &&
        bytes <= total - (address - base);
}

static int separate_storage(unsigned long a, unsigned long a_bytes,
    unsigned long b, unsigned long b_bytes)
{
    if (!a || !b || a > ~0UL - (a_bytes - 1) || b > ~0UL - (b_bytes - 1))
        return 0;
    return a >= b ? a - b >= b_bytes : b - a >= a_bytes;
}

static int same_bytes(const unsigned char *a, const unsigned char *b,
    unsigned int bytes)
{
    unsigned int i;
    for (i = 0; i < bytes; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

static int same_name(const char *a, const char *b)
{
    unsigned int i;
    for (i = 0; i < OWNER_USB_MODULE_NAME_BYTES; ++i) {
        if (a[i] != b[i]) return 0;
        if (!a[i]) return 1;
    }
    return 0;
}

static int read_name(char *to, unsigned long address)
{
    unsigned int i;
    int rc;
    for (i = 0; i < OWNER_USB_MODULE_NAME_BYTES; ++i) {
        unsigned long at;
        rc = add_address(address, i, &at);
        if (rc) return rc;
        rc = read_target(to + i, at, 1);
        if (rc) return rc;
        if (!to[i]) return i ? 0 : -EINVAL;
    }
    return -EINVAL;
}

#define READ_FIELD(object, field, into) \
    read_target((into), (unsigned long)(object) + \
        offsetof(struct module, field), sizeof((object)->field))

/* Pin checks these while holding module_mutex. Verify rechecks them with a real
 * preexisting reference, after the pin contract excluded init disposal. */
static int initialized_live(struct module *m)
{
    enum module_state state;
    void *init;
    unsigned int size, text, ro;
    int rc;
    if ((unsigned long)m > ~0UL - sizeof(*m)) return -EINVAL;
    rc = READ_FIELD(m, state, &state);
    if (!rc) rc = READ_FIELD(m, module_init, &init);
    if (!rc) rc = READ_FIELD(m, init_size, &size);
    if (!rc) rc = READ_FIELD(m, init_text_size, &text);
    if (!rc) rc = READ_FIELD(m, init_ro_size, &ro);
    if (rc) return rc;
    return state == MODULE_STATE_LIVE && !init && !size && !text && !ro ? 0 : -ENODEV;
}

int owner_usb_module_pin_stock(struct module **out)
{
    struct module *m;
    int rc;
    if (!out) return -EINVAL;
    *out = NULL;
    if (!stock_services()) return -EXDEV;
    if (!mutex_trylock(&module_mutex)) return -EBUSY;
    m = find_module("mtk_hcd");
    rc = m ? initialized_live(m) : -ENODEV;
    if (!rc && !try_module_get(m)) rc = -EBUSY;
    if (!rc) *out = m;
    mutex_unlock(&module_mutex);
    return rc;
}

static int read_sections(struct module *m,
    struct owner_usb_module_profile_workspace *w)
{
    struct owner_module_sect_attrs *pointer, header;
    struct owner_module_sect_attr row;
    unsigned int i, j;
    unsigned long at;
    int rc;
    rc = READ_FIELD(m, sect_attrs, &pointer);
    if (!rc) rc = read_target(&header, (unsigned long)pointer, sizeof(header));
    if (rc) return rc;
    if (!header.count || header.count > OWNER_USB_MODULE_MAX_SECTIONS ||
        header.count != OWNER_USB_MODULE_EXPECTED_SECTIONS) return -EINVAL;
    for (j = 0; j < OWNER_USB_PROFILE_SECTION_COUNT; ++j) w->candidate.sections[j] = 0;
    for (i = 0; i < header.count; ++i) {
        rc = add_address((unsigned long)pointer,
            sizeof(header) + i * sizeof(row), &at);
        if (!rc) rc = read_target(&row, at, sizeof(row));
        if (!rc) rc = read_name(w->metadata[i].name, (unsigned long)row.name);
        if (rc) return rc;
        w->metadata[i].address = row.address;
        for (j = 0; j < i; ++j)
            if (same_name(w->metadata[i].name, w->metadata[j].name)) return -EINVAL;
        for (j = 0; j < OWNER_USB_PROFILE_SECTION_COUNT; ++j)
            if (same_name(w->metadata[i].name, owner_usb_profile_sections[j].name))
                w->candidate.sections[j] = row.address;
    }
    for (i = 0; i < OWNER_USB_PROFILE_SECTION_COUNT; ++i) {
        const struct owner_usb_profile_section *s = &owner_usb_profile_sections[i];
        unsigned long address = w->candidate.sections[i];
        if (!s->size || !s->alignment || (s->alignment & (s->alignment - 1)) ||
            !address || (address & (s->alignment - 1)) ||
            !inside(address, s->size, w->candidate.core_start, w->candidate.core_bytes) ||
            (s->executable && !inside(address, s->size, w->candidate.core_start,
                                      w->candidate.core_text_bytes))) return -EINVAL;
        for (j = 0; j < i; ++j) {
            unsigned long other = w->candidate.sections[j];
            unsigned long other_size = owner_usb_profile_sections[j].size;
            if (address >= other ? address - other < other_size : other - address < s->size)
                return -EINVAL;
        }
    }
    return w->candidate.sections[OWNER_USB_PROFILE_THIS_MODULE] == (unsigned long)m ? 0 : -EXDEV;
}

static int read_note(struct module *m, struct owner_usb_module_profile_workspace *w)
{
    struct owner_module_notes_attrs *pointer, header;
    struct bin_attribute row;
    unsigned long at;
    int rc;
    rc = READ_FIELD(m, notes_attrs, &pointer);
    if (!rc) rc = read_target(&header, (unsigned long)pointer, sizeof(header));
    if (rc) return rc;
    if (header.count != 1) return -EINVAL;
    rc = add_address((unsigned long)pointer, sizeof(header), &at);
    if (!rc) rc = read_target(&row, at, sizeof(row));
    if (!rc) rc = read_name((char *)w->actual, (unsigned long)row.attr.name);
    if (rc) return rc;
    if (!same_name((char *)w->actual, owner_usb_profile_sections[OWNER_USB_PROFILE_NOTE].name) ||
        row.size != OWNER_USB_PROFILE_BUILD_ID_BYTES ||
        (unsigned long)row.private != w->candidate.sections[OWNER_USB_PROFILE_NOTE] ||
        (unsigned long)row.read != 0xc007a8fcUL) return -EXDEV;
    rc = read_target(w->actual, (unsigned long)row.private, row.size);
    if (rc) return rc;
    return same_bytes(w->actual, owner_usb_profile_build_id, row.size) ? 0 : -EXDEV;
}

static int bind_symbols(struct owner_usb_module_profile_workspace *w)
{
    unsigned int i;
    for (i = 0; i < OWNER_USB_PROFILE_SYMBOL_COUNT; ++i) {
        const struct owner_usb_profile_symbol *s = &owner_usb_profile_symbols[i];
        unsigned long expected;
        if (s->section == OWNER_USB_PROFILE_STOCK) {
            if (!s->name || !s->value) return -EINVAL;
            expected = s->value;
        } else {
            if (s->section >= OWNER_USB_PROFILE_SECTION_COUNT ||
                s->value >= owner_usb_profile_sections[s->section].size ||
                add_address(w->candidate.sections[s->section], s->value, &expected))
                return -EINVAL;
        }
        if (s->name && kallsyms_lookup_name(s->name) != expected) return -EXDEV;
        w->symbols[i] = expected;
    }
    return 0;
}

static uint32_t get_word(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_word(unsigned char *p, uint32_t v)
{
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static int relocated_word(const struct owner_usb_profile_row *row,
    const struct owner_usb_profile_reloc *r,
    const struct owner_usb_module_profile_workspace *w, uint32_t *out)
{
    uint32_t raw, symbol;
    unsigned long place;
    int64_t addend, delta;
    if (r->symbol >= OWNER_USB_PROFILE_SYMBOL_COUNT ||
        (r->offset & 3) || row->size < 4 || r->offset > row->size - 4) return -EINVAL;
    raw = get_word(row->bytes + r->offset);
    symbol = w->symbols[r->symbol];
    if (r->type == 2) { *out = raw + symbol; return 0; }
    if (r->type != 28 || (raw & 0x0f000000u) != 0x0b000000u ||
        (raw >> 28) == 15) return -EINVAL;
    if (add_address(w->candidate.sections[row->section], row->offset + r->offset, &place))
        return -ERANGE;
    addend = (raw & 0x00ffffffu) << 2;
    if (addend & 0x02000000) addend -= 0x04000000;
    delta = addend + (int64_t)symbol - (int64_t)place;
    if ((delta & 3) || delta <= -0x02000000LL || delta >= 0x02000000LL)
        return -ERANGE;
    *out = (raw & 0xff000000u) | (((uint32_t)(delta >> 2)) & 0x00ffffffu);
    return 0;
}

static int compare_rows(struct owner_usb_module_profile_workspace *w)
{
    unsigned int i, offset, j, r, next, total_bytes = 0, total_relocs = 0;
    int rc;
    for (i = 0; i < OWNER_USB_PROFILE_ROW_COUNT; ++i) {
        const struct owner_usb_profile_row *row = &owner_usb_profile_rows[i];
        unsigned long base;
        if (row->section >= OWNER_USB_PROFILE_SECTION_COUNT || !row->bytes ||
            !row->size || (row->offset & 3) || (row->size & 3) ||
            row->offset >= owner_usb_profile_sections[row->section].size ||
            row->size > owner_usb_profile_sections[row->section].size - row->offset ||
            row->reloc_count > OWNER_USB_PROFILE_RELOCATION_COUNT ||
            (row->reloc_count && !row->relocs)) return -EINVAL;
        rc = add_address(w->candidate.sections[row->section], row->offset, &base);
        if (rc) return rc;
        total_bytes += row->size; total_relocs += row->reloc_count;
        for (r = 0; r < row->reloc_count; ++r)
            if ((row->relocs[r].offset & 3) || row->relocs[r].offset > row->size - 4 ||
                (r && row->relocs[r-1].offset >= row->relocs[r].offset)) return -EINVAL;
        next = 0;
        for (offset = 0; offset < row->size; offset += OWNER_USB_MODULE_COMPARE_BYTES) {
            unsigned int bytes = row->size - offset;
            if (bytes > OWNER_USB_MODULE_COMPARE_BYTES) bytes = OWNER_USB_MODULE_COMPARE_BYTES;
            for (j = 0; j < bytes; ++j) w->expected[j] = row->bytes[offset+j];
            while (next < row->reloc_count && row->relocs[next].offset < offset + bytes) {
                uint32_t value;
                rc = relocated_word(row, &row->relocs[next], w, &value);
                if (rc) return rc;
                put_word(w->expected + row->relocs[next].offset - offset, value);
                ++next;
            }
            rc = read_target(w->actual, base + offset, bytes);
            if (rc) return rc;
            if (!same_bytes(w->actual, w->expected, bytes)) return -EXDEV;
        }
        if (next != row->reloc_count) return -EINVAL;
    }
    return total_bytes == OWNER_USB_PROFILE_RAW_BYTES &&
        total_relocs == OWNER_USB_PROFILE_RELOCATION_COUNT ? 0 : -EINVAL;
}

static int compare_fields(struct owner_usb_module_profile_workspace *w)
{
    unsigned int i;
    unsigned long address;
    uint32_t value;
    int rc;
    for (i = 0; i < OWNER_USB_PROFILE_FIELD_COUNT; ++i) {
        const struct owner_usb_profile_field *f = &owner_usb_profile_fields[i];
        if (f->symbol >= OWNER_USB_PROFILE_SYMBOL_COUNT || (f->offset & 3) ||
            f->offset > owner_usb_profile_sections[OWNER_USB_PROFILE_DATA].size - 4)
            return -EINVAL;
        address = w->candidate.sections[OWNER_USB_PROFILE_DATA] + f->offset;
        rc = read_target(&value, address, sizeof(value));
        if (rc) return rc;
        if (value != (uint32_t)(w->symbols[f->symbol] + f->addend)) return -EXDEV;
    }
    if (OWNER_USB_PROFILE_DRIVER_NAME_OFFSET >
        owner_usb_profile_sections[OWNER_USB_PROFILE_RODATA].size - OWNER_USB_PROFILE_DRIVER_NAME_BYTES)
        return -EINVAL;
    address = w->candidate.sections[OWNER_USB_PROFILE_RODATA] + OWNER_USB_PROFILE_DRIVER_NAME_OFFSET;
    rc = read_target(w->actual, address, OWNER_USB_PROFILE_DRIVER_NAME_BYTES);
    if (rc) return rc;
    return same_bytes(w->actual, owner_usb_profile_driver_name,
                      OWNER_USB_PROFILE_DRIVER_NAME_BYTES) ? 0 : -EXDEV;
}

int owner_usb_module_verify_stock(struct module *held,
    struct owner_usb_module_profile_workspace *w,
    struct owner_usb_module_profile *out)
{
    void *core;
    int rc;
    if (!held || !w || !out ||
        !separate_storage((unsigned long)w, sizeof(*w), (unsigned long)out, sizeof(*out)) ||
        !separate_storage((unsigned long)held, sizeof(*held), (unsigned long)w, sizeof(*w)) ||
        !separate_storage((unsigned long)held, sizeof(*held), (unsigned long)out, sizeof(*out)))
        return -EINVAL;
    if (!stock_services()) return -EXDEV;
    rc = initialized_live(held);
    if (rc) return rc;
    rc = READ_FIELD(held, module_core, &core);
    if (!rc) rc = READ_FIELD(held, core_size, &w->candidate.core_bytes);
    if (!rc) rc = READ_FIELD(held, core_text_size, &w->candidate.core_text_bytes);
    if (rc) return rc;
    w->candidate.module = held;
    w->candidate.core_start = (unsigned long)core;
    if (!core || !w->candidate.core_text_bytes ||
        w->candidate.core_text_bytes > w->candidate.core_bytes ||
        !inside((unsigned long)held, sizeof(*held), (unsigned long)core,
                w->candidate.core_bytes)) return -EINVAL;
    rc = read_sections(held, w);
    if (!rc) rc = read_note(held, w);
    if (!rc) rc = bind_symbols(w);
    if (!rc) rc = compare_rows(w);
    if (!rc) rc = compare_fields(w);
    if (rc) return rc;
    w->candidate.hc_driver = w->candidate.sections[OWNER_USB_PROFILE_DATA] + OWNER_USB_PROFILE_HC_DRIVER_OFFSET;
    w->candidate.platform_driver = w->candidate.sections[OWNER_USB_PROFILE_DATA] + OWNER_USB_PROFILE_PLATFORM_DRIVER_OFFSET;
    w->candidate.controllers = w->symbols[OWNER_USB_PROFILE_SYM_CONTROLLERS];
    w->candidate.usb_mac_map = w->symbols[OWNER_USB_PROFILE_SYM_USB_MAC_MAP];
    *out = w->candidate;
    return 0;
}
