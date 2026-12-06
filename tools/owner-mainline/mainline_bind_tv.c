// SPDX-License-Identifier: MIT
/*
 * Standalone TV-side zero-compile binder for Mainline Linux 6.12 LTS on MG186.
 * Runs directly on the stock Vizio V505-G9 (no Python, no PC needed):
 *
 *   mainline-bind osd-probe <read_kmeta> <read_registers>
 *     -> Probes live stock OSD descriptor table + active 1080p ARGB8888 planes
 *        and prints:
 *          OSD_HEX=0x...
 *          FB_CSV=0x...,0x...
 *
 *   mainline-bind bind <zimage> <dtb> <log_hex> <osd_hex> <fb_csv> \
 *                      <mem_reg_file> <out> [extra_cmdline]
 *     -> Patches OWNDCFG1 log_phys (refusing already-bound images),
 *        clips live RAM banks strictly to >= 0x01000000, adds mandatory
 *        memreserves (low 16 MiB, 64 KiB log, 8 KiB OSD), injects
 *        /chosen/framebuffer@<phys> simple-framebuffer nodes, disables
 *        timer@f0008000 (uses ARM arch timer on 4-core SMP), enables all 5
 *        mainline SoC peripherals (xHCI Wi-Fi, Mali-450 GPU, side USB MUSB,
 *        STAR Ethernet, Vizio NEC IR), and writes bound zImage+DTB <= 4 MiB-4K.
 */
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define FDT_MAGIC       0xd00dfeedU
#define FDT_BEGIN_NODE  1U
#define FDT_END_NODE    2U
#define FDT_PROP        3U
#define FDT_NOP         4U
#define FDT_END         9U

#define LOW_RAM_END     0x01000000U
#define RAM_LOG_SIZE    0x00010000U
#define OSD_RES_SIZE    0x00002000U
#define OSD_POOL_BEGIN  0x471f5000U
#define OSD_POOL_END    0x4eec0000U
#define FRAME_BYTES     (1920U * 1080U * 4U)
#define HDR_IRQ_STATUS  0x01000000U
#define MAX_BOUND_BYTES (4U * 1024U * 1024U - 4096U)

static uint32_t get_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t get_be64(const uint8_t *p)
{
	return ((uint64_t)get_be32(p) << 32) | (uint64_t)get_be32(p + 4);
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

static uint32_t get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint8_t *read_file_all(const char *path, size_t max_bytes, size_t *out_len)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	size_t cap = 4096, len = 0;
	uint8_t *buf = malloc(cap);
	if (!buf) {
		fclose(f);
		return NULL;
	}
	for (;;) {
		if (len == cap) {
			if (cap >= max_bytes) {
				free(buf);
				fclose(f);
				return NULL;
			}
			size_t ncap = cap * 2;
			if (ncap > max_bytes)
				ncap = max_bytes;
			uint8_t *nb = realloc(buf, ncap);
			if (!nb) {
				free(buf);
				fclose(f);
				return NULL;
			}
			buf = nb;
			cap = ncap;
		}
		size_t n = fread(buf + len, 1, cap - len, f);
		len += n;
		if (n == 0) {
			if (ferror(f)) {
				free(buf);
				fclose(f);
				return NULL;
			}
			break;
		}
	}
	fclose(f);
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
		while (nc < b->len + n)
			nc *= 2;
		uint8_t *nd = realloc(b->data, nc);
		if (!nd)
			return false;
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
	static const uint8_t z[4] = { 0 };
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

static bool emit_begin(struct buf *tok, const char *name)
{
	return buf_push_be32(tok, FDT_BEGIN_NODE) &&
	       buf_push(tok, name, strlen(name) + 1) &&
	       buf_align4(tok);
}

static bool emit_end(struct buf *tok)
{
	return buf_push_be32(tok, FDT_END_NODE);
}

static bool emit_prop(struct buf *tok, struct buf *st, const char *name,
		      const void *val, size_t vlen)
{
	uint32_t noff = strtab_add(st, name);
	if (noff == UINT32_MAX)
		return false;
	return buf_push_be32(tok, FDT_PROP) &&
	       buf_push_be32(tok, (uint32_t)vlen) &&
	       buf_push_be32(tok, noff) &&
	       (vlen ? buf_push(tok, val, vlen) : true) &&
	       buf_align4(tok);
}

static bool emit_prop_u32(struct buf *tok, struct buf *st, const char *name, uint32_t v)
{
	uint8_t be[4];
	put_be32(be, v);
	return emit_prop(tok, st, name, be, 4);
}

static bool emit_prop_u32x2(struct buf *tok, struct buf *st, const char *name,
			    uint32_t a, uint32_t b)
{
	uint8_t be[8];
	put_be32(be, a);
	put_be32(be + 4, b);
	return emit_prop(tok, st, name, be, 8);
}

static bool is_enabled_soc_node(const char *name)
{
	return strcmp(name, "usb@f00d4000") == 0 ||
	       strcmp(name, "gpu@f0100000") == 0 ||
	       strcmp(name, "usb@f0051000") == 0 ||
	       strcmp(name, "ethernet@f0032000") == 0 ||
	       strcmp(name, "ir@f0028200") == 0;
}

static bool overlap(uint32_t a, uint32_t asz, uint32_t b, uint32_t bsz)
{
	return a < b + bsz && b < a + asz;
}

static int clip_mem_reg(const uint8_t *in, size_t in_len,
			uint8_t *out, size_t out_cap, size_t *out_len)
{
	size_t n = 0;
	for (size_t off = 0; off + 8 <= in_len; off += 8) {
		uint32_t base = get_be32(in + off);
		uint32_t size = get_be32(in + off + 4);
		uint64_t end = (uint64_t)base + (uint64_t)size;
		if (end <= LOW_RAM_END)
			continue;
		if (base < LOW_RAM_END)
			base = LOW_RAM_END;
		if (end <= base)
			continue;
		if (n + 8 > out_cap)
			return -1;
		put_be32(out + n, base);
		put_be32(out + n + 4, (uint32_t)(end - base));
		n += 8;
	}
	if (n == 0)
		return -1;
	*out_len = n;
	return 0;
}

static int rewrite_fdt(const uint8_t *in, size_t in_len,
		       const uint8_t *mem_reg, size_t mem_reg_len,
		       uint32_t log_phys, uint32_t osd_phys,
		       const uint32_t *fb_list, size_t fb_count,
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

	struct buf tok = { 0 }, st = { 0 }, rsv = { 0 };
	uint32_t osd_page = osd_phys & ~4095U;
	uint64_t req[3][2] = {
		{ 0ULL, (uint64_t)LOW_RAM_END },
		{ (uint64_t)log_phys, (uint64_t)RAM_LOG_SIZE },
		{ (uint64_t)osd_page, (uint64_t)OSD_RES_SIZE },
	};
	bool has_req[3] = { false, false, false };

	for (uint32_t pos = off_rsv; pos + 16 <= total; pos += 16) {
		uint64_t a = get_be64(in + pos);
		uint64_t s = get_be64(in + pos + 8);
		if (a == 0 && s == 0)
			break;
		for (int i = 0; i < 3; ++i)
			if (a == req[i][0] && s == req[i][1])
				has_req[i] = true;
		if (!buf_push_be64(&rsv, a) || !buf_push_be64(&rsv, s))
			goto fail;
	}
	for (int i = 0; i < 3; ++i) {
		if (i == 2 && osd_phys == 0)
			continue;
		if (!has_req[i]) {
			if (!buf_push_be64(&rsv, req[i][0]) || !buf_push_be64(&rsv, req[i][1]))
				goto fail;
		}
	}
	if (!buf_push_be64(&rsv, 0) || !buf_push_be64(&rsv, 0))
		goto fail;

	const uint8_t *sp = in + off_struct;
	const uint8_t *se = sp + sz_struct;
	const char *str_base = (const char *)(in + off_strings);
	int depth = 0;
	bool in_memory = false, in_chosen = false, in_sys_timer = false, in_enable_soc = false;
	bool saw_memory = false, saw_chosen = false;

	while (sp + 4 <= se) {
		uint32_t tag = get_be32(sp);
		sp += 4;
		if (tag == FDT_NOP)
			continue;
		if (tag == FDT_END) {
			if (!buf_push_be32(&tok, FDT_END))
				goto fail;
			break;
		}
		if (tag == FDT_BEGIN_NODE) {
			const char *name = (const char *)sp;
			size_t nlen = 0;
			while (sp + nlen < se && name[nlen])
				++nlen;
			if (sp + nlen >= se)
				goto fail;
			sp += (nlen + 1 + 3U) & ~3U;

			if (depth == 1 && strncmp(name, "memory@", 7) == 0) {
				in_memory = true;
				saw_memory = true;
			}
			if (depth == 1 && strcmp(name, "chosen") == 0) {
				in_chosen = true;
				saw_chosen = true;
			}
			if (depth == 1 && strcmp(name, "timer@f0008000") == 0)
				in_sys_timer = true;
			if (depth == 2 && is_enabled_soc_node(name))
				in_enable_soc = true;
			depth++;

			if (!emit_begin(&tok, name))
				goto fail;

			if (in_memory && depth == 2) {
				if (!emit_prop(&tok, &st, "reg", mem_reg, mem_reg_len))
					goto fail;
			}
			if (in_sys_timer && depth == 2) {
				if (!emit_prop(&tok, &st, "status", "disabled", 9))
					goto fail;
			}
			if (in_enable_soc && depth == 3) {
				if (!emit_prop(&tok, &st, "status", "okay", 5))
					goto fail;
			}
			if (in_chosen && depth == 2) {
				if (!emit_prop(&tok, &st, "bootargs", bootargs, strlen(bootargs) + 1))
					goto fail;
				if (fb_count > 0) {
					if (!emit_prop_u32(&tok, &st, "#address-cells", 1) ||
					    !emit_prop_u32(&tok, &st, "#size-cells", 1) ||
					    !emit_prop(&tok, &st, "ranges", "", 0))
						goto fail;
				}
				if (osd_phys != 0) {
					if (!emit_prop(&tok, &st, "owner,display-test", "", 0) ||
					    !emit_prop_u32(&tok, &st, "owner,osd-table", osd_phys))
						goto fail;
				}
			}
		} else if (tag == FDT_END_NODE) {
			if (in_chosen && depth == 2 && fb_count > 0) {
				for (size_t i = 0; i < fb_count; ++i) {
					char fbname[40];
					snprintf(fbname, sizeof(fbname), "framebuffer@%x", fb_list[i]);
					if (!emit_begin(&tok, fbname) ||
					    !emit_prop(&tok, &st, "compatible", "simple-framebuffer", 19) ||
					    !emit_prop_u32x2(&tok, &st, "reg", fb_list[i], FRAME_BYTES) ||
					    !emit_prop_u32(&tok, &st, "width", 1920) ||
					    !emit_prop_u32(&tok, &st, "height", 1080) ||
					    !emit_prop_u32(&tok, &st, "stride", 1920U * 4U) ||
					    !emit_prop(&tok, &st, "format", "a8r8g8b8", 9) ||
					    !emit_end(&tok))
						goto fail;
				}
			}
			depth--;
			if (depth == 1) {
				in_memory = false;
				in_chosen = false;
				in_sys_timer = false;
			}
			if (depth == 2)
				in_enable_soc = false;
			if (!emit_end(&tok))
				goto fail;
		} else if (tag == FDT_PROP) {
			if (sp + 8 > se)
				goto fail;
			uint32_t plen = get_be32(sp);
			uint32_t noff = get_be32(sp + 4);
			sp += 8;
			if (noff >= sz_strings || sp + plen > se)
				goto fail;
			const char *pname = str_base + noff;
			const uint8_t *pval = sp;
			sp += (plen + 3U) & ~3U;

			if (in_memory && depth == 2 && strcmp(pname, "reg") == 0)
				continue;
			if (in_sys_timer && depth == 2 && strcmp(pname, "status") == 0)
				continue;
			if (in_enable_soc && depth == 3 && strcmp(pname, "status") == 0)
				continue;
			if (in_chosen && depth == 2 &&
			    (strcmp(pname, "bootargs") == 0 ||
			     strcmp(pname, "#address-cells") == 0 ||
			     strcmp(pname, "#size-cells") == 0 ||
			     strcmp(pname, "ranges") == 0 ||
			     strcmp(pname, "owner,display-test") == 0 ||
			     strcmp(pname, "owner,osd-table") == 0))
				continue;

			if (!emit_prop(&tok, &st, pname, pval, plen))
				goto fail;
		} else {
			goto fail;
		}
	}

	if (!saw_memory || !saw_chosen)
		goto fail;

	uint32_t new_off_struct = 40U + (uint32_t)rsv.len;
	uint32_t new_off_strings = new_off_struct + (uint32_t)tok.len;
	uint32_t new_total = new_off_strings + (uint32_t)st.len;
	uint8_t *res = malloc(new_total);
	if (!res)
		goto fail;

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

	free(tok.data);
	free(st.data);
	free(rsv.data);
	*out_dtb = res;
	*out_len = new_total;
	return 0;

fail:
	free(tok.data);
	free(st.data);
	free(rsv.data);
	return -1;
}

static int run_capture(char *const argv[], uint8_t *out, size_t cap, size_t *got)
{
	int fds[2];
	pid_t pid;
	int status = 0;
	size_t n = 0;
	if (pipe(fds) != 0)
		return -1;
	pid = fork();
	if (pid < 0) {
		close(fds[0]);
		close(fds[1]);
		return -1;
	}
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
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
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
		fprintf(stderr, "mainline-bind: cannot read mtk_mod .bss\n");
		free(bss_txt);
		return 1;
	}
	char bss_s[64] = { 0 };
	memcpy(bss_s, bss_txt, bss_len < 63 ? bss_len : 63);
	free(bss_txt);
	uint32_t bss_va = (uint32_t)strtoul(bss_s, NULL, 16);
	if (bss_va < 0xb0000000U || bss_va >= 0xc0000000U) {
		fprintf(stderr, "mainline-bind: unexpected mtk_mod .bss=0x%08x\n", bss_va);
		return 1;
	}

	char addr_arg[32];
	snprintf(addr_arg, sizeof(addr_arg), "0x%08x", bss_va + 0xcde40U);
	char *kmeta_argv[] = { (char *)kmeta_bin, addr_arg, "640", NULL };
	uint8_t meta[640];
	if (run_capture(kmeta_argv, meta, sizeof(meta), &got) != 0 || got != 640) {
		fprintf(stderr, "mainline-bind: read_kmeta failed (got=%zu)\n", got);
		return 1;
	}
	if (get_le32(meta) != 0xf0068300U) {
		fprintf(stderr, "mainline-bind: OSD metadata magic mismatch (0x%08x)\n", get_le32(meta));
		return 1;
	}
	uint32_t table_va = get_le32(meta + 0x268);
	if (table_va < 0xd0000000U || table_va > 0xdeffe000U || (table_va & 15U)) {
		fprintf(stderr, "mainline-bind: unsupported OSD table VA 0x%08x\n", table_va);
		return 1;
	}
	uint32_t table_phys = table_va - 0xc0000000U;

	char *reg_argv[] = {
		(char *)regs_bin,
		"0xf0068308", "0xf006830c",
		"0xf0021100", "0xf0021124",
		"0xf0021200", "0xf0021224",
		"0xf0021300", "0xf0021324",
		NULL
	};
	uint8_t rbuf[1024] = { 0 };
	if (run_capture(reg_argv, rbuf, sizeof(rbuf) - 1, &got) != 0 || got == 0) {
		fprintf(stderr, "mainline-bind: read_registers failed\n");
		return 1;
	}

	uint32_t mmu308 = 0, mmu30c = 0;
	uint32_t ctrl[3] = { 0, 0, 0 };
	uint32_t bmp[3] = { 0, 0, 0 };
	int seen = 0;
	const char *p = (const char *)rbuf;
	while (*p) {
		uint32_t a = 0, v = 0;
		if (sscanf(p, "%x %x", &a, &v) == 2) {
			if (a == 0xf0068308U) { mmu308 = v; seen++; }
			else if (a == 0xf006830cU) { mmu30c = v; seen++; }
			else if (a == 0xf0021100U) { ctrl[0] = v; seen++; }
			else if (a == 0xf0021124U) { bmp[0] = v; seen++; }
			else if (a == 0xf0021200U) { ctrl[1] = v; seen++; }
			else if (a == 0xf0021224U) { bmp[1] = v; seen++; }
			else if (a == 0xf0021300U) { ctrl[2] = v; seen++; }
			else if (a == 0xf0021324U) { bmp[2] = v; seen++; }
		}
		const char *nl = strchr(p, '\n');
		if (!nl)
			break;
		p = nl + 1;
	}
	if (seen < 8) {
		fprintf(stderr, "mainline-bind: incomplete register read (%d/8)\n", seen);
		return 1;
	}
	if ((mmu308 & 0x00010001U) || (mmu30c & 1U)) {
		fprintf(stderr, "mainline-bind: OSD MMU enabled (308=0x%08x 30c=0x%08x)\n", mmu308, mmu30c);
		return 1;
	}

	uint32_t planes[3];
	size_t nplanes = 0;
	for (int i = 0; i < 3; ++i) {
		if ((ctrl[i] & 1U) == 0)
			continue;
		if ((ctrl[i] & ~HDR_IRQ_STATUS) != 0x0020c001U) {
			fprintf(stderr, "mainline-bind: plane %d ctrl=0x%08x not 1080p ARGB8888\n", i, ctrl[i]);
			return 1;
		}
		uint32_t phys = bmp[i] << 4;
		if (phys < OSD_POOL_BEGIN || phys > OSD_POOL_END - FRAME_BYTES || (phys & 0xfffU)) {
			fprintf(stderr, "mainline-bind: plane %d bitmap=0x%08x outside OSD pool\n", i, phys);
			return 1;
		}
		bool dup = false;
		for (size_t j = 0; j < nplanes; ++j)
			if (planes[j] == phys)
				dup = true;
		if (!dup)
			planes[nplanes++] = phys;
	}
	if (nplanes == 0) {
		fprintf(stderr, "mainline-bind: no active 1080p OSD planes found\n");
		return 1;
	}

	printf("OSD_HEX=0x%08x\nFB_CSV=", table_phys);
	for (size_t i = 0; i < nplanes; ++i)
		printf("%s0x%08x", i ? "," : "", planes[i]);
	printf("\n");
	return 0;
}

static int parse_fb_csv(const char *csv, uint32_t out[3], size_t *count)
{
	*count = 0;
	if (!csv || !csv[0])
		return 0;
	const char *p = csv;
	while (*p) {
		while (*p == ',' || isspace((unsigned char)*p))
			++p;
		if (!*p)
			break;
		if (*count >= 3)
			return -1;
		char *end = NULL;
		unsigned long v = strtoul(p, &end, 0);
		if (end == p)
			return -1;
		uint32_t addr = (uint32_t)v;
		if (addr < OSD_POOL_BEGIN || addr > OSD_POOL_END - FRAME_BYTES || (addr & 0xfffU))
			return -1;
		out[(*count)++] = addr;
		p = end;
	}
	return 0;
}

static int cmd_bind(int argc, char **argv)
{
	if (argc < 9 || argc > 10) {
		fprintf(stderr,
			"usage: mainline-bind bind <zimage> <dtb> <log_hex> <osd_hex> "
			"<fb_csv> <mem_reg_file> <out> [extra_cmdline]\n");
		return 2;
	}
	const char *zimg_path = argv[2];
	const char *dtb_path = argv[3];
	uint32_t log_phys = (uint32_t)strtoul(argv[4], NULL, 0);
	uint32_t osd_phys = (uint32_t)strtoul(argv[5], NULL, 0);
	const char *fb_csv = argv[6];
	const char *mem_path = argv[7];
	const char *out_path = argv[8];
	const char *extra = (argc == 10) ? argv[9] : "";

	if (log_phys < 0x00800000U || log_phys >= 0x27000000U || (log_phys & 0xffffU)) {
		fprintf(stderr, "mainline-bind: invalid log_phys 0x%08x\n", log_phys);
		return 1;
	}
	if (osd_phys < 0x10000000U || osd_phys > 0x26ffe000U || (osd_phys & 15U)) {
		fprintf(stderr, "mainline-bind: invalid osd_phys 0x%08x\n", osd_phys);
		return 1;
	}
	uint32_t osd_page = osd_phys & ~4095U;
	if (overlap(0, LOW_RAM_END, log_phys, RAM_LOG_SIZE) ||
	    overlap(0, LOW_RAM_END, osd_page, OSD_RES_SIZE) ||
	    overlap(log_phys, RAM_LOG_SIZE, osd_page, OSD_RES_SIZE)) {
		fprintf(stderr, "mainline-bind: reserved memory ranges overlap\n");
		return 1;
	}

	uint32_t fb_list[3];
	size_t fb_count = 0;
	if (parse_fb_csv(fb_csv, fb_list, &fb_count) != 0 || fb_count == 0) {
		fprintf(stderr, "mainline-bind: invalid fb_csv '%s'\n", fb_csv);
		return 1;
	}

	size_t zlen = 0, dlen = 0, mlen = 0;
	uint8_t *zimg = read_file_all(zimg_path, MAX_BOUND_BYTES, &zlen);
	uint8_t *base_dtb = read_file_all(dtb_path, 256 * 1024, &dlen);
	uint8_t *mem_raw = read_file_all(mem_path, 256, &mlen);
	if (!zimg || !base_dtb || !mem_raw || mlen == 0 || (mlen % 8) != 0) {
		fprintf(stderr, "mainline-bind: failed to read input files\n");
		free(zimg);
		free(base_dtb);
		free(mem_raw);
		return 1;
	}

	uint8_t mem_clipped[256];
	size_t mem_clipped_len = 0;
	if (clip_mem_reg(mem_raw, mlen, mem_clipped, sizeof(mem_clipped), &mem_clipped_len) != 0) {
		fprintf(stderr, "mainline-bind: no System RAM above 0x01000000\n");
		free(zimg);
		free(base_dtb);
		free(mem_raw);
		return 1;
	}
	free(mem_raw);

	static const uint8_t magic[8] = { 'O', 'W', 'N', 'D', 'C', 'F', 'G', '1' };
	size_t cfg_pos = SIZE_MAX;
	for (size_t i = 0; i + 32 <= zlen; ++i) {
		if (memcmp(zimg + i, magic, 8) == 0) {
			if (cfg_pos != SIZE_MAX) {
				fprintf(stderr, "mainline-bind: duplicate OWNDCFG1\n");
				free(zimg);
				free(base_dtb);
				return 1;
			}
			cfg_pos = i;
		}
	}
	if (cfg_pos == SIZE_MAX) {
		fprintf(stderr, "mainline-bind: OWNDCFG1 not found\n");
		free(zimg);
		free(base_dtb);
		return 1;
	}
	if (get_le32(zimg + cfg_pos + 8) != 0) {
		fprintf(stderr, "mainline-bind: refusing to re-patch already-bound zImage\n");
		free(zimg);
		free(base_dtb);
		return 1;
	}
	put_le32(zimg + cfg_pos + 8, log_phys);

	char bootargs[512];
	int bn = snprintf(bootargs, sizeof(bootargs),
			  "earlycon=mg186,0xf000c000 keep_bootcon loglevel=7 "
			  "ignore_loglevel printk.devkmsg=on ownerlog=0x%x%s%s",
			  log_phys, (extra && extra[0]) ? " " : "", extra ? extra : "");
	if (bn <= 0 || bn >= (int)sizeof(bootargs)) {
		fprintf(stderr, "mainline-bind: bootargs overflow\n");
		free(zimg);
		free(base_dtb);
		return 1;
	}

	uint8_t *new_dtb = NULL;
	size_t new_dlen = 0;
	if (rewrite_fdt(base_dtb, dlen, mem_clipped, mem_clipped_len,
			log_phys, osd_phys, fb_list, fb_count, bootargs,
			&new_dtb, &new_dlen) != 0) {
		fprintf(stderr, "mainline-bind: FDT rewrite failed\n");
		free(zimg);
		free(base_dtb);
		return 1;
	}
	free(base_dtb);

	if (zlen + new_dlen > MAX_BOUND_BYTES) {
		fprintf(stderr, "mainline-bind: bound image too large (%zu > %u)\n",
			zlen + new_dlen, MAX_BOUND_BYTES);
		free(zimg);
		free(new_dtb);
		return 1;
	}

	FILE *out = fopen(out_path, "wb");
	if (!out || fwrite(zimg, 1, zlen, out) != zlen ||
	    fwrite(new_dtb, 1, new_dlen, out) != new_dlen || fclose(out) != 0) {
		fprintf(stderr, "mainline-bind: write failed for %s\n", out_path);
		free(zimg);
		free(new_dtb);
		return 1;
	}
	printf("bound %zu bytes (OWNDCFG1@0x%zx dtb=%zu fb=%zu)\n",
	       zlen + new_dlen, cfg_pos, new_dlen, fb_count);
	free(zimg);
	free(new_dtb);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "osd-probe") == 0) {
		if (argc != 4) {
			fprintf(stderr, "usage: mainline-bind osd-probe <read_kmeta> <read_registers>\n");
			return 2;
		}
		return cmd_osd_probe(argv[2], argv[3]);
	}
	if (argc >= 2 && strcmp(argv[1], "bind") == 0)
		return cmd_bind(argc, argv);

	fprintf(stderr, "usage: mainline-bind <osd-probe|bind> ...\n");
	return 2;
}
