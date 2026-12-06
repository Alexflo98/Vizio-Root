// SPDX-License-Identifier: MIT
/*
 * Self-contained ARM Mali-450 MP4 hardware GPU execution verifier for MG186
 * Mainline Linux 6.12 LTS (upstream DRM lima driver on /dev/dri/renderD128).
 *
 * Proves real end-to-end Mali-450 MP4 hardware 3D GPU execution without
 * Mesa/libdrm dependencies (GP + DLBU + all 4 Pixel Processors):
 *   1. Queries DRM_IOCTL_LIMA_GET_PARAM (GPU_ID=MALI450, NUM_PP=4, GP/PP rev).
 *   2. Creates a lima GPU context and allocates 5 GEM buffers via the Mali-450
 *      MMU (output ARGB8888 surface, RSW + clear shader, PLB, GP heap, GP cmd).
 *   3. Pre-fills the 64x64 output surface with 0xDEADBEEF from the CPU.
 *   4. Submits a LIMA_PIPE_GP job to initialize the 4x4=16 hardware PLB tile
 *      lists (firing GIC SPI 226 / IRQ 258 gp).
 *   5. Submits a LIMA_PIPE_PP job with Mali-450 DLBU (use_dlbu=1) across all 4
 *      Pixel Processors (pp0..pp3) to clear and write back 0xFF38BDF8 (electric
 *      cyan) via WB0 (firing GIC SPI 225 / IRQ 257 pp_bcast).
 *   6. Waits on DRM_IOCTL_LIMA_GEM_WAIT and verifies all 4,096 pixels in DRAM
 *      were physically rendered and written back by the Mali-450 MP4 hardware.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <drm/lima_drm.h>

extern int ioctl(int fd, unsigned long request, ...);

#define WIDTH       64U
#define HEIGHT      64U
#define TILE_W      (WIDTH / 16U)
#define TILE_H      (HEIGHT / 16U)
#define NUM_BLOCKS  (TILE_W * TILE_H)
#define PLB_BLK_SZ  512U
#define CLEAR_COLOR 0xff38bdf8U /* Electric Cyan ARGB8888 */

struct gem_bo {
	uint32_t handle;
	uint32_t va;
	uint32_t size;
	uint64_t offset;
	void *map;
};

static int bo_create(int fd, uint32_t size, struct gem_bo *bo)
{
	struct drm_lima_gem_create cr = { .size = size, .flags = 0 };
	struct drm_lima_gem_info info = { 0 };

	memset(bo, 0, sizeof(*bo));
	if (ioctl(fd, DRM_IOCTL_LIMA_GEM_CREATE, &cr) < 0) {
		perror("DRM_IOCTL_LIMA_GEM_CREATE");
		return -1;
	}
	info.handle = cr.handle;
	if (ioctl(fd, DRM_IOCTL_LIMA_GEM_INFO, &info) < 0) {
		perror("DRM_IOCTL_LIMA_GEM_INFO");
		return -1;
	}
	bo->handle = cr.handle;
	bo->va = info.va;
	bo->size = size;
	bo->offset = info.offset;
	bo->map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
		       fd, (off_t)info.offset);
	if (bo->map == MAP_FAILED) {
		perror("mmap GEM BO");
		bo->map = NULL;
		return -1;
	}
	return 0;
}

static int bo_wait(int fd, uint32_t handle)
{
	struct drm_lima_gem_wait wt = { 0 };
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	wt.handle = handle;
	wt.op = LIMA_GEM_WAIT_READ;
	wt.timeout_ns = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec + 2000000000LL;
	if (ioctl(fd, DRM_IOCTL_LIMA_GEM_WAIT, &wt) < 0) {
		perror("DRM_IOCTL_LIMA_GEM_WAIT");
		return -1;
	}
	return 0;
}

static uint64_t get_param(int fd, uint32_t p)
{
	struct drm_lima_get_param gp = { .param = p };

	if (ioctl(fd, DRM_IOCTL_LIMA_GET_PARAM, &gp) < 0)
		return 0;
	return gp.value;
}

int main(int argc, char **argv)
{
	const char *node = (argc > 1) ? argv[1] : "/dev/dri/renderD128";
	int fd = open(node, O_RDWR);
	struct drm_lima_ctx_create ctx = { 0 };
	struct gem_bo out_bo, rsw_bo, plb_bo, heap_bo, gp_cmd_bo;
	struct drm_lima_gp_frame gp = { 0 };
	struct drm_lima_m450_pp_frame pp = { 0 };
	struct drm_lima_gem_submit_bo gp_bos[3];
	struct drm_lima_gem_submit_bo pp_bos[4];
	struct drm_lima_gem_submit sub = { 0 };
	uint64_t gpu_id, num_pp, gp_ver, pp_ver;
	uint32_t *rsw, *gp_stream, *plbu_cmd, *pixels;
	uint32_t i, match = 0;

	/* Mesa lima PP clear shader (8 words) */
	static const uint32_t pp_clear_prog[8] = {
		0x00020425U, 0x0000000cU, 0x01e007cfU, 0xb0000000U,
		0x000005f5U, 0x00000000U, 0x00000000U, 0x00000000U,
	};

	if (fd < 0) {
		perror(node);
		return 1;
	}

	gpu_id = get_param(fd, DRM_LIMA_PARAM_GPU_ID);
	num_pp = get_param(fd, DRM_LIMA_PARAM_NUM_PP);
	gp_ver = get_param(fd, DRM_LIMA_PARAM_GP_VERSION);
	pp_ver = get_param(fd, DRM_LIMA_PARAM_PP_VERSION);
	printf("[lima-test] %s: gpu_id=%llu (%s) num_pp=%llu gp_ver=0x%08llx pp_ver=0x%08llx\n",
	       node,
	       (unsigned long long)gpu_id,
	       gpu_id == DRM_LIMA_PARAM_GPU_ID_MALI450 ? "Mali-450" : "other",
	       (unsigned long long)num_pp,
	       (unsigned long long)gp_ver,
	       (unsigned long long)pp_ver);

	if (gpu_id != DRM_LIMA_PARAM_GPU_ID_MALI450 || num_pp == 0 || num_pp > 4) {
		fprintf(stderr, "[lima-test] unexpected GPU params\n");
		return 1;
	}

	if (ioctl(fd, DRM_IOCTL_LIMA_CTX_CREATE, &ctx) < 0) {
		perror("DRM_IOCTL_LIMA_CTX_CREATE");
		return 1;
	}

	if (bo_create(fd, WIDTH * HEIGHT * 4U, &out_bo) < 0 ||
	    bo_create(fd, 4096U, &rsw_bo) < 0 ||
	    bo_create(fd, NUM_BLOCKS * PLB_BLK_SZ, &plb_bo) < 0 ||
	    bo_create(fd, 32768U, &heap_bo) < 0 ||
	    bo_create(fd, 4096U, &gp_cmd_bo) < 0)
		return 1;

	printf("[lima-test] GEM BOs: out_va=0x%08x rsw_va=0x%08x plb_va=0x%08x gp_va=0x%08x ctx=%u\n",
	       out_bo.va, rsw_bo.va, plb_bo.va, gp_cmd_bo.va, ctx.id);

	/* Seed output buffer with sentinel 0xDEADBEEF to prove GPU wrote every pixel */
	pixels = (uint32_t *)out_bo.map;
	for (i = 0; i < WIDTH * HEIGHT; ++i)
		pixels[i] = 0xdeadbeefU;

	/* Populate clear shader at rsw_bo+0x000 and RSW descriptor at rsw_bo+0x040 */
	memset(rsw_bo.map, 0, rsw_bo.size);
	memcpy(rsw_bo.map, pp_clear_prog, sizeof(pp_clear_prog));
	rsw = (uint32_t *)((char *)rsw_bo.map + 0x40);
	rsw[8] = 0x0000f008U;
	rsw[9] = rsw_bo.va; /* pp_clear_program VA */
	rsw[13] = 0x00000100U;

	/* Stage 1: Mali-450 Geometry Processor (GP) initializes 16 PLB tile lists */
	memset(plb_bo.map, 0, plb_bo.size);
	memset(heap_bo.map, 0, heap_bo.size);
	memset(gp_cmd_bo.map, 0, gp_cmd_bo.size);
	gp_stream = (uint32_t *)gp_cmd_bo.map;
	for (i = 0; i < NUM_BLOCKS; ++i)
		gp_stream[i] = plb_bo.va + i * PLB_BLK_SZ;

	plbu_cmd = (uint32_t *)((char *)gp_cmd_bo.map + 0x100);
	i = 0;
	plbu_cmd[i++] = 0x00000200U;                                   /* UNKNOWN2 */
	plbu_cmd[i++] = 0x1000010bU;
	plbu_cmd[i++] = 0x00000000U;                                   /* BLOCK_STEP(0,0,0) */
	plbu_cmd[i++] = 0x1000010cU;
	plbu_cmd[i++] = ((TILE_W - 1U) << 24) | ((TILE_H - 1U) << 8);  /* TILED_DIMENSIONS */
	plbu_cmd[i++] = 0x10000109U;
	plbu_cmd[i++] = TILE_W;                                        /* BLOCK_STRIDE */
	plbu_cmd[i++] = 0x30000000U;
	plbu_cmd[i++] = gp_cmd_bo.va;                                  /* ARRAY_ADDRESS */
	plbu_cmd[i++] = 0x28000000U | (NUM_BLOCKS - 1U) | 1U;
	plbu_cmd[i++] = 0x00000000U;                                   /* END */
	plbu_cmd[i++] = 0x50000000U;

	gp.frame[2] = gp_cmd_bo.va + 0x100U;                           /* plbu_cmd_start */
	gp.frame[3] = gp_cmd_bo.va + 0x100U + i * 4U;                  /* plbu_cmd_end */
	gp.frame[4] = heap_bo.va;                                      /* tile_heap_start */
	gp.frame[5] = heap_bo.va + heap_bo.size;                       /* tile_heap_end */

	gp_bos[0].handle = gp_cmd_bo.handle;
	gp_bos[0].flags = LIMA_SUBMIT_BO_READ;
	gp_bos[1].handle = plb_bo.handle;
	gp_bos[1].flags = LIMA_SUBMIT_BO_WRITE;
	gp_bos[2].handle = heap_bo.handle;
	gp_bos[2].flags = LIMA_SUBMIT_BO_WRITE;

	memset(&sub, 0, sizeof(sub));
	sub.ctx = ctx.id;
	sub.pipe = LIMA_PIPE_GP;
	sub.nr_bos = 3;
	sub.frame_size = sizeof(gp);
	sub.bos = (uint64_t)(uintptr_t)gp_bos;
	sub.frame = (uint64_t)(uintptr_t)&gp;

	if (ioctl(fd, DRM_IOCTL_LIMA_GEM_SUBMIT, &sub) < 0) {
		perror("DRM_IOCTL_LIMA_GEM_SUBMIT (GP)");
		return 1;
	}
	if (bo_wait(fd, plb_bo.handle) < 0)
		return 1;

	/* Stage 2: Mali-450 DLBU + 4 Pixel Processors (pp0..pp3) clear & writeback */
	pp.frame[1]  = rsw_bo.va + 0x40U; /* Render Address (RSW) */
	pp.frame[3]  = 0x00000002U;       /* Early Z = 1 */
	pp.frame[4]  = 0x00ffffffU;       /* Clear Value Depth */
	pp.frame[6]  = CLEAR_COLOR;       /* Clear Color 0..3 */
	pp.frame[7]  = CLEAR_COLOR;
	pp.frame[8]  = CLEAR_COLOR;
	pp.frame[9]  = CLEAR_COLOR;
	pp.frame[10] = WIDTH;             /* Bounding Box Right */
	pp.frame[11] = HEIGHT;            /* Bounding Box Bottom */
	pp.frame[16] = 1U;                /* Origin X */
	pp.frame[17] = HEIGHT * 2U;       /* Origin Y */
	pp.frame[18] = 0x77U;             /* Subpixel Specifier */
	pp.frame[19] = 1U;                /* Tiebreak Mode */
	pp.frame[20] = 0U;                /* shift_min=0, shift_h=0, shift_w=0 */
	pp.frame[21] = 0x0e0cU;           /* scale/flip flags */
	pp.frame[22] = 0x8888U;           /* Tilebuffer RGBA8888 */

	/* WB0 color writeback (linear B8G8R8A8 with R/B swap -> 0xFF38BDF8 in DRAM) */
	pp.wb[0] = 0x02U;                 /* type = color buffer */
	pp.wb[1] = out_bo.va;             /* GPU VA of output surface */
	pp.wb[2] = 0x03U;                 /* LIMA_PIXEL_FORMAT_B8G8R8A8 */
	pp.wb[3] = 0x00U;                 /* downsample_factor = 0 */
	pp.wb[4] = 0x00U;                 /* pixel_layout = linear */
	pp.wb[5] = (WIDTH * 4U) / 8U;     /* pitch in 8-byte units */
	pp.wb[6] = 0x04U;                 /* swap_channels (R <-> B) */

	pp.num_pp = (uint32_t)num_pp;
	pp.use_dlbu = 1;
	pp.dlbu_regs[0] = plb_bo.va;
	pp.dlbu_regs[1] = ((TILE_H - 1U) << 16) | (TILE_W - 1U);
	pp.dlbu_regs[2] = (2U << 28);     /* log2(512) - 7 = 2, shift_h=0, shift_w=0 */
	pp.dlbu_regs[3] = ((TILE_H - 1U) << 24) | ((TILE_W - 1U) << 16);

	pp_bos[0].handle = out_bo.handle;
	pp_bos[0].flags = LIMA_SUBMIT_BO_WRITE;
	pp_bos[1].handle = rsw_bo.handle;
	pp_bos[1].flags = LIMA_SUBMIT_BO_READ;
	pp_bos[2].handle = plb_bo.handle;
	pp_bos[2].flags = LIMA_SUBMIT_BO_READ;
	pp_bos[3].handle = heap_bo.handle;
	pp_bos[3].flags = LIMA_SUBMIT_BO_READ;

	memset(&sub, 0, sizeof(sub));
	sub.ctx = ctx.id;
	sub.pipe = LIMA_PIPE_PP;
	sub.nr_bos = 4;
	sub.frame_size = sizeof(pp);
	sub.bos = (uint64_t)(uintptr_t)pp_bos;
	sub.frame = (uint64_t)(uintptr_t)&pp;

	if (ioctl(fd, DRM_IOCTL_LIMA_GEM_SUBMIT, &sub) < 0) {
		perror("DRM_IOCTL_LIMA_GEM_SUBMIT (PP)");
		return 1;
	}
	if (bo_wait(fd, out_bo.handle) < 0)
		return 1;

	for (i = 0; i < WIDTH * HEIGHT; ++i) {
		if (pixels[i] == CLEAR_COLOR)
			match++;
	}

	printf("[lima-test] GPU job complete! pixels=%u/%u match 0x%08x (px[0]=0x%08x px[4095]=0x%08x)\n",
	       match, WIDTH * HEIGHT, CLEAR_COLOR, pixels[0], pixels[WIDTH * HEIGHT - 1]);
	printf("LIMA_MALI450_HW_RENDER_CHECK: %s\n",
	       match == WIDTH * HEIGHT ? "PASS" : "FAIL");

	close(fd);
	return (match == WIDTH * HEIGHT) ? 0 : 1;
}
