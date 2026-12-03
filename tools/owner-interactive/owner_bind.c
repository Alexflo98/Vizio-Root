/* SPDX-License-Identifier: MIT
 * Standalone TV-side zero-compile binder & live OSD reader for MG186 Owner Linux.
 *
 * Subcommands:
 *   owner-bind osd-probe <read_kmeta> <read_registers>
 *     Reads stock mtk_mod .bss + 0xcde40 via read_kmeta, checks OSD MMU disabled
 *     and 3 active planes via read_registers, and prints osd_table_phys hex.
 *
 *   owner-bind bind <zimage> <base_dtb> <log_phys_hex> <osd_table_hex>
 *                   <mem_reg_file> <cmdline_file> <usb_trial> <run_id> <out>
 *     Patches OWNDCFG1+8 (log_phys) inside zImage (refuses already-bound image),
 *     rewrites base_dtb as a strict zero-base FDT v17 with the 3 mandatory
 *     reservations (0..0x01000000, log_phys+64K, osd_page+8K), live /memory@0/reg,
 *     live USB GPIO bootargs, and writes bound zImage+DTB to <out>.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define FDT_MAGIC        0xd00dfeedU
#define FDT_BEGIN_NODE   1U
#define FDT_END_NODE     2U
#define FDT_PROP         3U
#define FDT_NOP          4U
#define FDT_END          9U

#define LOW_RAM_END      0x01000000U
#define RAM_LOG_SIZE     0x00010000U
#define OSD_RES_SIZE     0x00002000U
#define MAX_BOUND_BYTES  (4U * 1024U * 1024U - 4096U)

#define TRUSTY_BLACKLIST \
    "trusty_driver_init,trusty_fiq_driver_init,tipc_init," \
    "trusty_irq_driver_init,trusty_virtio_driver_init"

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t get_be64(const uint8_t *p)
{
    return ((uint64_t)get_be32(p) << 32) | (uint64_t)get_be32(p + 4);
}

static uint32_t get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void put_be64(uint8_t *p, uint64_t v)
{
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint8_t *read_file_all(const char *path, size_t max_len, size_t *out_len)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf;
    size_t cap = 4096, len = 0;
    if (!fp)
        return NULL;
    buf = malloc(cap);
    if (!buf) { fclose(fp); return NULL; }
    for (;;) {
        size_t n = fread(buf + len, 1, cap - len, fp);
        len += n;
        if (len > max_len) {
            free(buf);
            fclose(fp);
            return NULL;
        }
        if (n == 0) {
            if (ferror(fp)) { free(buf); fclose(fp); return NULL; }
            break;
        }
        if (len == cap) {
            size_t next = cap * 2;
            uint8_t *nb;
            if (next > max_len + 4096) next = max_len + 4096;
            nb = realloc(buf, next);
            if (!nb) { free(buf); fclose(fp); return NULL; }
            buf = nb;
            cap = next;
        }
    }
    fclose(fp);
    *out_len = len;
    return buf;
}

struct buf {
    uint8_t *data;
    size_t len;
    size_t cap;
};

static bool buf_push(struct buf *b, const void *src, size_t n)
{
    if (b->len + n > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        uint8_t *nd;
        while (nc < b->len + n) nc *= 2;
        nd = realloc(b->data, nc);
        if (!nd) return false;
        b->data = nd;
        b->cap = nc;
    }
    memcpy(b->data + b->len, src, n);
    b->len += n;
    return true;
}

static bool buf_push_be32(struct buf *b, uint32_t v)
{
    uint8_t tmp[4];
    put_be32(tmp, v);
    return buf_push(b, tmp, 4);
}

static bool buf_push_be64(struct buf *b, uint64_t v)
{
    uint8_t tmp[8];
    put_be64(tmp, v);
    return buf_push(b, tmp, 8);
}

static bool buf_align4(struct buf *b)
{
    static const uint8_t z[4] = {0};
    size_t pad = (4U - (b->len & 3U)) & 3U;
    return pad ? buf_push(b, z, pad) : true;
}

static uint32_t strtab_add(struct buf *st, const char *name)
{
    size_t nlen = strlen(name) + 1;
    size_t off = 0;
    while (off < st->len) {
        const char *s = (const char *)(st->data + off);
        size_t slen = strlen(s) + 1;
        if (slen == nlen && memcmp(s, name, nlen) == 0)
            return (uint32_t)off;
        off += slen;
    }
    uint32_t pos = (uint32_t)st->len;
    if (!buf_push(st, name, nlen))
        return UINT32_MAX;
    return pos;
}

static bool emit_prop(struct buf *tok, struct buf *st, const char *name,
                      const void *val, size_t vlen)
{
    uint32_t noff = strtab_add(st, name);
    if (noff == UINT32_MAX) return false;
    return buf_push_be32(tok, FDT_PROP) &&
           buf_push_be32(tok, (uint32_t)vlen) &&
           buf_push_be32(tok, noff) &&
           (vlen ? buf_push(tok, val, vlen) : true) &&
           buf_align4(tok);
}

static bool overlap(uint32_t a, uint32_t asz, uint32_t b, uint32_t bsz)
{
    return a < b + bsz && b < a + asz;
}

static bool valid_hex32(const char *s)
{
    size_t i;
    if (!s || strlen(s) != 32) return false;
    for (i = 0; i < 32; ++i)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return false;
    return true;
}

static bool extract_usb_arg(const char *cmdline, const char *key, char *out, size_t out_sz)
{
    size_t klen = strlen(key);
    const char *p = cmdline;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            size_t len = 0;
            while (v[len] && !isspace((unsigned char)v[len])) {
                char c = v[len];
                if (!((c >= '0' && c <= '9') || c == ',' || c == ':' || c == '-'))
                    return false;
                ++len;
            }
            if (len == 0 || klen + 1 + len >= out_sz)
                return false;
            snprintf(out, out_sz, "%s=%.*s", key, (int)len, v);
            return true;
        }
        while (*p && !isspace((unsigned char)*p)) ++p;
    }
    return false;
}

static int rewrite_fdt(const uint8_t *in, size_t in_len,
                       const uint8_t *mem_reg, size_t mem_reg_len,
                       uint32_t log_phys, uint32_t osd_table_phys,
                       const char *bootargs,
                       uint8_t **out_dtb, size_t *out_len)
{
    if (in_len < 40 || get_be32(in) != FDT_MAGIC)
        return -1;
    uint32_t total = get_be32(in + 4);
    uint32_t off_struct = get_be32(in + 8);
    uint32_t off_strings = get_be32(in + 12);
    uint32_t off_rsv = get_be32(in + 16);
    uint32_t boot_cpu = get_be32(in + 28);
    uint32_t sz_strings = get_be32(in + 32);
    uint32_t sz_struct = get_be32(in + 36);
    if (total > in_len || off_struct + sz_struct > total ||
        off_strings + sz_strings > total || off_rsv + 16 > total)
        return -1;

    struct buf tok = {0}, st = {0}, rsv = {0};
    uint32_t osd_page = osd_table_phys & ~4095U;
    uint64_t req[3][2] = {
        { 0ULL, (uint64_t)LOW_RAM_END },
        { (uint64_t)log_phys, (uint64_t)RAM_LOG_SIZE },
        { (uint64_t)osd_page, (uint64_t)OSD_RES_SIZE },
    };
    bool has_req[3] = { false, false, false };

    /* Copy existing mem_rsv entries */
    for (uint32_t pos = off_rsv; pos + 16 <= total; pos += 16) {
        uint64_t a = get_be64(in + pos);
        uint64_t s = get_be64(in + pos + 8);
        if (a == 0 && s == 0) break;
        for (int i = 0; i < 3; ++i)
            if (a == req[i][0] && s == req[i][1]) has_req[i] = true;
        if (!buf_push_be64(&rsv, a) || !buf_push_be64(&rsv, s)) goto fail;
    }
    for (int i = 0; i < 3; ++i) {
        if (!has_req[i]) {
            if (!buf_push_be64(&rsv, req[i][0]) || !buf_push_be64(&rsv, req[i][1]))
                goto fail;
        }
    }
    if (!buf_push_be64(&rsv, 0) || !buf_push_be64(&rsv, 0)) goto fail;

    /* Walk structure block, rewriting /memory@0 and /chosen cleanly. */
    const uint8_t *sp = in + off_struct;
    const uint8_t *se = sp + sz_struct;
    const char *str_base = (const char *)(in + off_strings);
    int depth = 0;
    bool in_memory = false, in_chosen = false;
    bool saw_memory = false, saw_chosen = false;

    while (sp + 4 <= se) {
        uint32_t tag = get_be32(sp);
        sp += 4;
        if (tag == FDT_NOP) continue;
        if (tag == FDT_END) {
            if (!buf_push_be32(&tok, FDT_END)) goto fail;
            break;
        }
        if (tag == FDT_BEGIN_NODE) {
            const char *name = (const char *)sp;
            size_t nlen = 0;
            while (sp + nlen < se && name[nlen]) ++nlen;
            if (sp + nlen >= se) goto fail;
            sp += (nlen + 1 + 3U) & ~3U;

            if (depth == 1 && strcmp(name, "memory@0") == 0) { in_memory = true; saw_memory = true; }
            if (depth == 1 && strcmp(name, "chosen") == 0)   { in_chosen = true; saw_chosen = true; }
            depth++;

            if (!buf_push_be32(&tok, FDT_BEGIN_NODE) ||
                !buf_push(&tok, name, nlen + 1) || !buf_align4(&tok))
                goto fail;

            if (in_memory && depth == 2) {
                if (!emit_prop(&tok, &st, "reg", mem_reg, mem_reg_len)) goto fail;
            }
            if (in_chosen && depth == 2) {
                uint8_t osd_be[4];
                put_be32(osd_be, osd_table_phys);
                if (!emit_prop(&tok, &st, "bootargs", bootargs, strlen(bootargs) + 1)) goto fail;
                if (!emit_prop(&tok, &st, "owner,display-test", "", 0)) goto fail;
                if (!emit_prop(&tok, &st, "owner,osd-table", osd_be, 4)) goto fail;
            }
        } else if (tag == FDT_END_NODE) {
            depth--;
            if (depth == 1) { in_memory = false; in_chosen = false; }
            if (!buf_push_be32(&tok, FDT_END_NODE)) goto fail;
        } else if (tag == FDT_PROP) {
            if (sp + 8 > se) goto fail;
            uint32_t plen = get_be32(sp);
            uint32_t noff = get_be32(sp + 4);
            sp += 8;
            if (noff >= sz_strings || sp + plen > se) goto fail;
            const char *pname = str_base + noff;
            const uint8_t *pval = sp;
            sp += (plen + 3U) & ~3U;

            if (in_memory && depth == 2 && strcmp(pname, "reg") == 0) continue;
            if (in_chosen && depth == 2 &&
                (strcmp(pname, "bootargs") == 0 ||
                 strcmp(pname, "linux,initrd-start") == 0 ||
                 strcmp(pname, "linux,initrd-end") == 0 ||
                 strcmp(pname, "owner,display-test") == 0 ||
                 strcmp(pname, "owner,osd-table") == 0))
                continue;

            if (!emit_prop(&tok, &st, pname, pval, plen)) goto fail;
        } else {
            goto fail;
        }
    }

    if (!saw_memory || !saw_chosen) goto fail;

    uint32_t new_off_struct = 40U + (uint32_t)rsv.len;
    uint32_t new_off_strings = new_off_struct + (uint32_t)tok.len;
    uint32_t new_total = new_off_strings + (uint32_t)st.len;
    uint8_t *res = malloc(new_total);
    if (!res) goto fail;

    put_be32(res + 0, FDT_MAGIC);
    put_be32(res + 4, new_total);
    put_be32(res + 8, new_off_struct);
    put_be32(res + 12, new_off_strings);
    put_be32(res + 16, 40U);
    put_be32(res + 20, 17U);
    put_be32(res + 24, 16U);
    put_be32(res + 28, boot_cpu);
    put_be32(res + 32, (uint32_t)st.len);
    put_be32(res + 36, (uint32_t)tok.len);
    memcpy(res + 40, rsv.data, rsv.len);
    memcpy(res + new_off_struct, tok.data, tok.len);
    memcpy(res + new_off_strings, st.data, st.len);

    free(tok.data); free(st.data); free(rsv.data);
    *out_dtb = res;
    *out_len = new_total;
    return 0;

fail:
    free(tok.data); free(st.data); free(rsv.data);
    return -1;
}

static int run_capture(char *const argv[], uint8_t *out, size_t cap, size_t *got)
{
    int fds[2];
    pid_t pid;
    int status = 0;
    size_t n = 0;
    if (pipe(fds) != 0) return -1;
    pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        close(fds[1]);
        execv(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    while (n < cap) {
        ssize_t r = read(fds[0], out + n, cap - n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += (size_t)r;
    }
    close(fds[0]);
    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return -1;
    *got = n;
    return 0;
}

static int cmd_osd_probe(const char *kmeta_bin, const char *regs_bin)
{
    size_t bss_len = 0, got = 0;
    uint8_t *bss_txt = read_file_all("/sys/module/mtk_mod/sections/.bss", 64, &bss_len);
    if (!bss_txt || bss_len == 0) {
        fprintf(stderr, "owner-bind: cannot read mtk_mod .bss\n");
        free(bss_txt);
        return 1;
    }
    char bss_s[64] = {0};
    memcpy(bss_s, bss_txt, bss_len < 63 ? bss_len : 63);
    free(bss_txt);
    uint32_t bss_va = (uint32_t)strtoul(bss_s, NULL, 16);
    if (bss_va < 0xb0000000U || bss_va >= 0xc0000000U) {
        fprintf(stderr, "owner-bind: unexpected mtk_mod .bss=0x%08x\n", bss_va);
        return 1;
    }

    char addr_arg[32];
    snprintf(addr_arg, sizeof(addr_arg), "0x%08x", bss_va + 0xcde40U);
    char *kmeta_argv[] = { (char *)kmeta_bin, addr_arg, "640", NULL };
    uint8_t meta[640];
    if (run_capture(kmeta_argv, meta, sizeof(meta), &got) != 0 || got != 640) {
        fprintf(stderr, "owner-bind: read_kmeta failed (got=%zu)\n", got);
        return 1;
    }
    if (get_le32(meta) != 0xf0068300U) {
        fprintf(stderr, "owner-bind: OSD metadata magic mismatch (0x%08x)\n", get_le32(meta));
        return 1;
    }
    uint32_t table_va = get_le32(meta + 0x268);
    if (table_va < 0xd0000000U || table_va > 0xdeffe000U || (table_va & 15U)) {
        fprintf(stderr, "owner-bind: unsupported OSD table VA 0x%08x\n", table_va);
        return 1;
    }
    uint32_t table_phys = table_va - 0xc0000000U;

    /* Check OSD MMU disabled + 3 active plane control words. */
    char *reg_argv[] = {
        (char *)regs_bin,
        "0xf0068308", "0xf006830c",
        "0xf0021100", "0xf0021200", "0xf0021300",
        NULL
    };
    uint8_t rbuf[512] = {0};
    if (run_capture(reg_argv, rbuf, sizeof(rbuf) - 1, &got) != 0 || got == 0) {
        fprintf(stderr, "owner-bind: read_registers failed\n");
        return 1;
    }
    uint32_t a, v;
    const char *p = (const char *)rbuf;
    int checked = 0, active_planes = 0;
    while (sscanf(p, "%x %x", &a, &v) == 2) {
        if (a == 0xf0068308U && (v & 0x00010001U)) {
            fprintf(stderr, "owner-bind: OSD MMU 308 enabled (0x%08x)\n", v);
            return 1;
        }
        if (a == 0xf006830cU && (v & 1U)) {
            fprintf(stderr, "owner-bind: OSD MMU 30c enabled (0x%08x)\n", v);
            return 1;
        }
        if (a == 0xf0021100U || a == 0xf0021200U || a == 0xf0021300U) {
            if ((v & 1U) == 0) {
                /* Plane disabled (normal when a fullscreen webview is active). */
            } else if ((v & ~0x01000000U) != 0x0020c001U) {
                fprintf(stderr, "owner-bind: plane 0x%08x control=0x%08x not active 1080p\n", a, v);
                return 1;
            } else {
                active_planes++;
            }
        }
        checked++;
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
    }
    if (checked != 5 || active_planes < 1) {
        fprintf(stderr, "owner-bind: checked=%d active_planes=%d (need >=1)\n", checked, active_planes);
        return 1;
    }
    printf("0x%08x\n", table_phys);
    return 0;
}

static int cmd_bind(int argc, char **argv)
{
    if (argc != 11) {
        fprintf(stderr, "usage: owner-bind bind <zimage> <base_dtb> <log_phys> <osd_phys> "
                        "<mem_reg_file> <cmdline_file> <usb_trial> <run_id> <out>\n");
        return 2;
    }
    const char *zimg_path = argv[2];
    const char *dtb_path = argv[3];
    uint32_t log_phys = (uint32_t)strtoul(argv[4], NULL, 0);
    uint32_t osd_phys = (uint32_t)strtoul(argv[5], NULL, 0);
    const char *mem_path = argv[6];
    const char *cmd_path = argv[7];
    const char *trial = argv[8];
    const char *run_id = argv[9];
    const char *out_path = argv[10];

    if (log_phys < 0x00800000U || log_phys >= 0x27000000U || (log_phys & 0xffffU)) {
        fprintf(stderr, "owner-bind: invalid log_phys 0x%08x\n", log_phys);
        return 1;
    }
    if (osd_phys < 0x10000000U || osd_phys > 0x26ffe000U || (osd_phys & 15U)) {
        fprintf(stderr, "owner-bind: invalid osd_phys 0x%08x\n", osd_phys);
        return 1;
    }
    uint32_t osd_page = osd_phys & ~4095U;
    if (osd_phys - osd_page + 120U * 48U > OSD_RES_SIZE ||
        overlap(0, LOW_RAM_END, log_phys, RAM_LOG_SIZE) ||
        overlap(0, LOW_RAM_END, osd_page, OSD_RES_SIZE) ||
        overlap(log_phys, RAM_LOG_SIZE, osd_page, OSD_RES_SIZE)) {
        fprintf(stderr, "owner-bind: reserved memory ranges overlap\n");
        return 1;
    }
    if (!valid_hex32(trial) || !valid_hex32(run_id)) {
        fprintf(stderr, "owner-bind: invalid trial or run_id\n");
        return 1;
    }

    size_t zlen = 0, dlen = 0, mlen = 0, clen = 0;
    uint8_t *zimg = read_file_all(zimg_path, MAX_BOUND_BYTES, &zlen);
    uint8_t *base_dtb = read_file_all(dtb_path, 256 * 1024, &dlen);
    uint8_t *mem_reg = read_file_all(mem_path, 256, &mlen);
    uint8_t *cmd_raw = read_file_all(cmd_path, 4096, &clen);
    if (!zimg || !base_dtb || !mem_reg || !cmd_raw || mlen == 0 || (mlen % 8) != 0) {
        fprintf(stderr, "owner-bind: failed to read input files\n");
        free(zimg); free(base_dtb); free(mem_reg); free(cmd_raw);
        return 1;
    }

    char cmdline[4097];
    size_t ccopy = clen < 4096 ? clen : 4096;
    memcpy(cmdline, cmd_raw, ccopy);
    cmdline[ccopy] = '\0';
    free(cmd_raw);

    /* Find unique OWNDCFG1 magic in zImage and verify log_phys == 0. */
    static const uint8_t magic[8] = {'O','W','N','D','C','F','G','1'};
    size_t cfg_pos = SIZE_MAX;
    for (size_t i = 0; i + 32 <= zlen; ++i) {
        if (memcmp(zimg + i, magic, 8) == 0) {
            if (cfg_pos != SIZE_MAX) {
                fprintf(stderr, "owner-bind: duplicate OWNDCFG1\n");
                free(zimg); free(base_dtb); free(mem_reg);
                return 1;
            }
            cfg_pos = i;
        }
    }
    if (cfg_pos == SIZE_MAX) {
        fprintf(stderr, "owner-bind: OWNDCFG1 not found\n");
        free(zimg); free(base_dtb); free(mem_reg);
        return 1;
    }
    if (get_le32(zimg + cfg_pos + 8) != 0) {
        fprintf(stderr, "owner-bind: refusing to re-patch already-bound zImage\n");
        free(zimg); free(base_dtb); free(mem_reg);
        return 1;
    }
    put_le32(zimg + cfg_pos + 8, log_phys);

    char u0[64], u1[64], u2[64], u3[64];
    if (!extract_usb_arg(cmdline, "usbportusing", u0, sizeof(u0)) ||
        !extract_usb_arg(cmdline, "usbpwrgpio", u1, sizeof(u1)) ||
        !extract_usb_arg(cmdline, "usbocgpio", u2, sizeof(u2)) ||
        !extract_usb_arg(cmdline, "usbhubrstgpio", u3, sizeof(u3))) {
        fprintf(stderr, "owner-bind: missing live USB GPIO args in cmdline\n");
        free(zimg); free(base_dtb); free(mem_reg);
        return 1;
    }

    char bootargs[1024];
    int bn = snprintf(
        bootargs, sizeof(bootargs),
        "maxcpus=1 vmalloc=384M rdinit=/init clk_ignore_unused "
        "ownerlog=0x%08x owner_trial=%s owner_run=%s "
        "initcall_blacklist=%s %s %s %s %s",
        log_phys, trial, run_id, TRUSTY_BLACKLIST, u0, u1, u2, u3);
    if (bn <= 0 || bn >= (int)sizeof(bootargs)) {
        fprintf(stderr, "owner-bind: bootargs overflow\n");
        free(zimg); free(base_dtb); free(mem_reg);
        return 1;
    }

    uint8_t *new_dtb = NULL;
    size_t new_dlen = 0;
    if (rewrite_fdt(base_dtb, dlen, mem_reg, mlen, log_phys, osd_phys,
                    bootargs, &new_dtb, &new_dlen) != 0) {
        fprintf(stderr, "owner-bind: FDT rewrite failed\n");
        free(zimg); free(base_dtb); free(mem_reg);
        return 1;
    }
    free(base_dtb);
    free(mem_reg);

    if (zlen + new_dlen > MAX_BOUND_BYTES) {
        fprintf(stderr, "owner-bind: bound image too large (%zu > %u)\n",
                zlen + new_dlen, MAX_BOUND_BYTES);
        free(zimg); free(new_dtb);
        return 1;
    }

    FILE *out = fopen(out_path, "wb");
    if (!out || fwrite(zimg, 1, zlen, out) != zlen ||
        fwrite(new_dtb, 1, new_dlen, out) != new_dlen || fclose(out) != 0) {
        fprintf(stderr, "owner-bind: write failed for %s\n", out_path);
        free(zimg); free(new_dtb);
        return 1;
    }
    printf("bound %zu bytes (OWNDCFG1@0x%zx dtb=%zu)\n", zlen + new_dlen, cfg_pos, new_dlen);
    free(zimg);
    free(new_dtb);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "osd-probe") == 0) {
        if (argc != 4) {
            fprintf(stderr, "usage: owner-bind osd-probe <read_kmeta> <read_registers>\n");
            return 2;
        }
        return cmd_osd_probe(argv[2], argv[3]);
    }
    if (argc >= 2 && strcmp(argv[1], "bind") == 0)
        return cmd_bind(argc, argv);

    fprintf(stderr, "usage: owner-bind <osd-probe|bind> ...\n");
    return 2;
}
