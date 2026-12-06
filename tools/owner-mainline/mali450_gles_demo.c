// SPDX-License-Identifier: MIT
/*
 * Real Hardware-Accelerated ARM Mali-450 MP4 OpenGL ES 2.0 3D Demo for MG186
 * Mainline Linux 6.12 LTS (Mesa Gallium3D lima on /dev/dri/renderD128 -> /dev/fb0).
 *
 * High-performance zero-X11/Wayland architecture:
 *   - Opens /dev/dri/renderD128 (Mali-450 MP4) via GBM + EGL + OpenGL ES 2.0.
 *   - Allocates linear XRGB8888 GBM buffers (GBM_BO_USE_LINEAR) so Mali-450 WB0
 *     writes directly in /dev/fb0's native linear BGRA8888 layout (zero
 *     glReadPixels stall, zero CPU untiling, zero R/B byte swapping).
 *   - Uses a 4-core ARM NEON (vzipq_u32 / vst1q_u32) worker pool to burst-blit
 *     960x540 -> 1920x1080 (or 1:1 1920x1080) straight into /dev/fb0.
 *   - 3 selectable GLSL ES 1.00 3D scenes (--scene 0|1|2 or Vizio IR UP/DOWN):
 *       0: Midnight-Aurora Crystal Core (cube + tilted Z-buffered golden torus)
 *       1: Procedural 3D Exoplanet + Atmospheric Rim + Dual Orbital Rings
 *       2: 12-Cube Orbital Stress Lattice (lit multi-object GP/PP benchmark)
 */

#define _GNU_SOURCE
#include <arm_neon.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <gbm.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <signal.h>

#include "m612_hub_ui.h"

static volatile sig_atomic_t g_hub_stop = 0;

static void on_hub_sig(int s)
{
	(void)s;
	g_hub_stop = 1;
}

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static double now_sec(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* ---------------- 4x4 Column-Major Matrix Helpers ---------------- */

static void mat4_identity(float m[16])
{
	memset(m, 0, 16 * sizeof(float));
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat4_mul(float out[16], const float a[16], const float b[16])
{
	float r[16];
	for (int c = 0; c < 4; ++c) {
		for (int row = 0; row < 4; ++row) {
			r[c * 4 + row] =
				a[0 * 4 + row] * b[c * 4 + 0] +
				a[1 * 4 + row] * b[c * 4 + 1] +
				a[2 * 4 + row] * b[c * 4 + 2] +
				a[3 * 4 + row] * b[c * 4 + 3];
		}
	}
	memcpy(out, r, sizeof(r));
}

static void mat4_perspective(float m[16], float fovy_rad, float aspect,
			     float zn, float zf)
{
	float f = 1.0f / tanf(fovy_rad * 0.5f);
	memset(m, 0, 16 * sizeof(float));
	m[0] = f / aspect;
	m[5] = f;
	m[10] = (zf + zn) / (zn - zf);
	m[11] = -1.0f;
	m[14] = (2.0f * zf * zn) / (zn - zf);
}

static void mat4_translate(float m[16], float x, float y, float z)
{
	mat4_identity(m);
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

static void mat4_scale(float m[16], float s)
{
	mat4_identity(m);
	m[0] = m[5] = m[10] = s;
}

static void mat4_rot_x(float m[16], float a)
{
	float c = cosf(a), s = sinf(a);
	mat4_identity(m);
	m[5] = c;  m[9] = -s;
	m[6] = s;  m[10] = c;
}

static void mat4_rot_y(float m[16], float a)
{
	float c = cosf(a), s = sinf(a);
	mat4_identity(m);
	m[0] = c;   m[8] = s;
	m[2] = -s;  m[10] = c;
}

static void mat4_rot_z(float m[16], float a)
{
	float c = cosf(a), s = sinf(a);
	mat4_identity(m);
	m[0] = c;  m[4] = -s;
	m[1] = s;  m[5] = c;
}

/* ---------------- GLSL ES 1.00 Shaders (Mali-450 GP + 4x PP) ---------------- */

static const char *BG_VS =
	"attribute vec2 a_pos;\n"
	"varying vec2 v_uv;\n"
	"void main() {\n"
	"  v_uv = a_pos * 0.5 + 0.5;\n"
	"  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
	"}\n";

static const char *BG_FS =
	"precision mediump float;\n"
	"varying vec2 v_uv;\n"
	"uniform float u_time;\n"
	"uniform float u_scene;\n"
	"void main() {\n"
	"  vec2 p = v_uv * 2.0 - 1.0;\n"
	"  if (u_scene < 0.5) {\n"
	"    float w1 = sin(p.x * 3.2 + u_time * 0.9 + sin(p.y * 2.5 - u_time * 0.5));\n"
	"    float w2 = cos(p.y * 4.0 - u_time * 0.7 + cos(p.x * 2.1 + u_time * 0.4));\n"
	"    float band = exp(-abs(p.y - 0.18 * w1 - 0.10 * w2) * 3.8);\n"
	"    float glow = exp(-dot(p, p) * 1.4);\n"
	"    vec3 base = mix(vec3(0.02, 0.05, 0.13), vec3(0.06, 0.03, 0.16), v_uv.y);\n"
	"    vec3 col = base + band * mix(vec3(0.08, 0.78, 0.98), vec3(0.22, 0.92, 0.56), 0.5 + 0.5 * w2) * 0.58\n"
	"             + glow * vec3(0.08, 0.78, 0.98) * 0.16;\n"
	"    gl_FragColor = vec4(col, 1.0);\n"
	"  } else if (u_scene < 1.5) {\n"
	"    float neb = 0.5 + 0.5 * sin(p.x * 2.4 + p.y * 1.7 + u_time * 0.25) * cos(p.y * 3.1 - u_time * 0.18);\n"
	"    vec3 space = mix(vec3(0.01, 0.02, 0.07), vec3(0.09, 0.03, 0.18), neb * 0.7);\n"
	"    vec2 g = fract(v_uv * vec2(48.0, 27.0)) - 0.5;\n"
	"    vec2 id = floor(v_uv * vec2(48.0, 27.0));\n"
	"    float h = fract(sin(dot(id, vec2(127.1, 311.7))) * 43758.5453);\n"
	"    float star = step(0.955, h) * exp(-dot(g, g) * 42.0) * (0.65 + 0.35 * sin(u_time * 3.0 + h * 50.0));\n"
	"    gl_FragColor = vec4(space + vec3(0.85, 0.93, 1.0) * star, 1.0);\n"
	"  } else {\n"
	"    float r = length(p) + 0.08;\n"
	"    float ang = atan(p.y, p.x);\n"
	"    float rings = 0.5 + 0.5 * sin(6.0 / r - u_time * 4.0);\n"
	"    float spokes = 0.5 + 0.5 * cos(ang * 8.0 + u_time * 1.2);\n"
	"    float grid = pow(rings * spokes, 2.0) * clamp(r * 1.2, 0.0, 1.0);\n"
	"    vec3 col = vec3(0.03, 0.02, 0.08) + grid * mix(vec3(0.98, 0.24, 0.58), vec3(0.10, 0.85, 0.98), 0.5 + 0.5 * sin(ang + u_time));\n"
	"    gl_FragColor = vec4(col, 1.0);\n"
	"  }\n"
	"}\n";

static const char *MESH_VS =
	"attribute vec3 a_pos;\n"
	"attribute vec3 a_norm;\n"
	"attribute vec3 a_col;\n"
	"uniform mat4 u_mvp;\n"
	"uniform mat4 u_model;\n"
	"varying vec3 v_norm;\n"
	"varying vec3 v_world;\n"
	"varying vec3 v_local;\n"
	"varying vec3 v_col;\n"
	"void main() {\n"
	"  vec4 wpos = u_model * vec4(a_pos, 1.0);\n"
	"  v_world = wpos.xyz;\n"
	"  v_local = a_pos;\n"
	"  v_norm = normalize((u_model * vec4(a_norm, 0.0)).xyz);\n"
	"  v_col = a_col;\n"
	"  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
	"}\n";

static const char *MESH_FS =
	"precision mediump float;\n"
	"varying vec3 v_norm;\n"
	"varying vec3 v_world;\n"
	"varying vec3 v_local;\n"
	"varying vec3 v_col;\n"
	"uniform float u_planet;\n"
	"void main() {\n"
	"  vec3 N = normalize(v_norm);\n"
	"  vec3 L1 = normalize(vec3(2.4, 2.8, 3.6) - v_world);\n"
	"  vec3 L2 = normalize(vec3(-2.6, -1.2, 2.2) - v_world);\n"
	"  vec3 V = normalize(vec3(0.0, 0.0, 5.2) - v_world);\n"
	"  vec3 H1 = normalize(L1 + V);\n"
	"  float diff1 = max(dot(N, L1), 0.0);\n"
	"  float diff2 = max(dot(N, L2), 0.0);\n"
	"  float spec = pow(max(dot(N, H1), 0.0), 28.0);\n"
	"  float fresnel = pow(1.0 - max(dot(N, V), 0.0), 2.5);\n"
	"  vec3 base = v_col;\n"
	"  if (u_planet > 0.5) {\n"
	"    vec3 p = normalize(v_local);\n"
	"    float n = sin(p.x * 4.5 + p.z * 3.2) * cos(p.y * 5.0 - p.x * 2.1)\n"
	"            + 0.45 * sin(p.z * 9.0 + p.y * 7.0);\n"
	"    float land = smoothstep(0.05, 0.25, n);\n"
	"    float ice = smoothstep(0.72, 0.88, abs(p.y));\n"
	"    vec3 ocean = vec3(0.04, 0.28, 0.72);\n"
	"    vec3 cont = mix(vec3(0.14, 0.62, 0.34), vec3(0.72, 0.62, 0.36), smoothstep(0.25, 0.65, n));\n"
	"    base = mix(mix(ocean, cont, land), vec3(0.92, 0.96, 1.0), ice);\n"
	"    spec *= (1.0 - land * 0.75);\n"
	"  }\n"
	"  vec3 rim_col = (u_planet > 0.5) ? vec3(0.22, 0.68, 1.0) : vec3(0.25, 0.82, 1.0);\n"
	"  vec3 col = base * (0.20 + 0.88 * diff1 + 0.28 * diff2)\n"
	"           + vec3(0.95, 0.98, 1.0) * spec * 0.68\n"
	"           + rim_col * fresnel * (u_planet > 0.5 ? 0.75 : 0.45);\n"
	"  gl_FragColor = vec4(col, 1.0);\n"
	"}\n";

static GLuint compile_shader(GLenum type, const char *src)
{
	GLuint sh = glCreateShader(type);
	GLint ok = 0;
	glShaderSource(sh, 1, &src, NULL);
	glCompileShader(sh);
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetShaderInfoLog(sh, sizeof(log), NULL, log);
		fprintf(stderr, "[mali450-gles] shader compile failed: %s\n", log);
		glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static GLuint link_program(const char *vs_src, const char *fs_src)
{
	GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
	GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
	GLuint prog;
	GLint ok = 0;

	if (!vs || !fs)
		return 0;
	prog = glCreateProgram();
	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	glLinkProgram(prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetProgramInfoLog(prog, sizeof(log), NULL, log);
		fprintf(stderr, "[mali450-gles] program link failed: %s\n", log);
		glDeleteProgram(prog);
		return 0;
	}
	return prog;
}

/* ---------------- Procedural 3D Geometry (Cube, Torus, UV Sphere) ---------------- */

struct vertex {
	float px, py, pz;
	float nx, ny, nz;
	float r, g, b;
};

static int build_cube(struct vertex *v, float s)
{
	static const float faces[6][4][3] = {
		{ { -1,-1, 1 }, {  1,-1, 1 }, {  1, 1, 1 }, { -1, 1, 1 } },
		{ {  1,-1,-1 }, { -1,-1,-1 }, { -1, 1,-1 }, {  1, 1,-1 } },
		{ { -1, 1, 1 }, {  1, 1, 1 }, {  1, 1,-1 }, { -1, 1,-1 } },
		{ { -1,-1,-1 }, {  1,-1,-1 }, {  1,-1, 1 }, { -1,-1, 1 } },
		{ {  1,-1, 1 }, {  1,-1,-1 }, {  1, 1,-1 }, {  1, 1, 1 } },
		{ { -1,-1,-1 }, { -1,-1, 1 }, { -1, 1, 1 }, { -1, 1,-1 } },
	};
	static const float norms[6][3] = {
		{ 0, 0, 1 }, { 0, 0,-1 }, { 0, 1, 0 },
		{ 0,-1, 0 }, { 1, 0, 0 }, {-1, 0, 0 },
	};
	static const float cols[6][3] = {
		{ 0.14f, 0.78f, 0.98f }, /* electric cyan */
		{ 0.56f, 0.34f, 0.98f }, /* aurora violet */
		{ 0.18f, 0.90f, 0.56f }, /* emerald */
		{ 0.98f, 0.45f, 0.24f }, /* solar coral */
		{ 0.98f, 0.78f, 0.16f }, /* warm gold */
		{ 0.94f, 0.28f, 0.64f }, /* magenta */
	};
	static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
	int n = 0;

	for (int f = 0; f < 6; ++f) {
		for (int k = 0; k < 6; ++k) {
			int vi = idx[k];
			v[n].px = faces[f][vi][0] * s;
			v[n].py = faces[f][vi][1] * s;
			v[n].pz = faces[f][vi][2] * s;
			v[n].nx = norms[f][0];
			v[n].ny = norms[f][1];
			v[n].nz = norms[f][2];
			v[n].r  = cols[f][0];
			v[n].g  = cols[f][1];
			v[n].b  = cols[f][2];
			n++;
		}
	}
	return n;
}

static int build_torus(struct vertex *v, int major_seg, int minor_seg,
		       float R, float r)
{
	int n = 0;
	for (int i = 0; i < major_seg; ++i) {
		float u0 = (float)i / (float)major_seg * 2.0f * (float)M_PI;
		float u1 = (float)(i + 1) / (float)major_seg * 2.0f * (float)M_PI;
		for (int j = 0; j < minor_seg; ++j) {
			float t0 = (float)j / (float)minor_seg * 2.0f * (float)M_PI;
			float t1 = (float)(j + 1) / (float)minor_seg * 2.0f * (float)M_PI;
			float uu[4] = { u0, u1, u1, u0 };
			float tt[4] = { t0, t0, t1, t1 };
			struct vertex q[4];

			for (int k = 0; k < 4; ++k) {
				float cu = cosf(uu[k]), su = sinf(uu[k]);
				float ct = cosf(tt[k]), st = sinf(tt[k]);
				float rad = R + r * ct;
				q[k].px = rad * cu;
				q[k].py = r * st;
				q[k].pz = rad * su;
				q[k].nx = ct * cu;
				q[k].ny = st;
				q[k].nz = ct * su;
				q[k].r  = 0.98f;
				q[k].g  = 0.74f + 0.16f * sinf(uu[k] * 2.0f);
				q[k].b  = 0.18f + 0.22f * cosf(uu[k] * 2.0f);
			}
			v[n++] = q[0]; v[n++] = q[1]; v[n++] = q[2];
			v[n++] = q[0]; v[n++] = q[2]; v[n++] = q[3];
		}
	}
	return n;
}

static int build_sphere(struct vertex *v, int stacks, int slices, float radius)
{
	int n = 0;
	for (int i = 0; i < stacks; ++i) {
		float p0 = (float)M_PI * (-0.5f + (float)i / (float)stacks);
		float p1 = (float)M_PI * (-0.5f + (float)(i + 1) / (float)stacks);
		for (int j = 0; j < slices; ++j) {
			float t0 = 2.0f * (float)M_PI * (float)j / (float)slices;
			float t1 = 2.0f * (float)M_PI * (float)(j + 1) / (float)slices;
			float pp[4] = { p0, p0, p1, p1 };
			float tt[4] = { t0, t1, t1, t0 };
			struct vertex q[4];
			for (int k = 0; k < 4; ++k) {
				float cp = cosf(pp[k]), sp = sinf(pp[k]);
				float ct = cosf(tt[k]), st = sinf(tt[k]);
				q[k].nx = cp * ct;
				q[k].ny = sp;
				q[k].nz = cp * st;
				q[k].px = q[k].nx * radius;
				q[k].py = q[k].ny * radius;
				q[k].pz = q[k].nz * radius;
				q[k].r = 0.2f; q[k].g = 0.6f; q[k].b = 0.95f;
			}
			v[n++] = q[0]; v[n++] = q[2]; v[n++] = q[1];
			v[n++] = q[0]; v[n++] = q[3]; v[n++] = q[2];
		}
	}
	return n;
}

/* ---------------- 4-Core ARM NEON Burst Scanout Pool ---------------- */

#define BLIT_THREADS 4

struct blit_job {
	uint32_t *fb;
	int fb_w, fb_h, fb_stride_px;
	const uint8_t *src;
	uint32_t src_stride;
	int w, h;
	int linear_bgra; /* 1 = GBM linear XRGB8888 (top-down), 0 = glReadPixels RGBA (bottom-up) */
};

struct blit_pool {
	pthread_t tid[BLIT_THREADS];
	pthread_mutex_t mtx;
	pthread_cond_t cv_start;
	pthread_cond_t cv_done;
	struct blit_job job;
	int epoch;
	int done_count;
	int quit;
};

static void blit_band(const struct blit_job *j, int y0, int y1)
{
	if (j->linear_bgra) {
		if (j->w * 2 == j->fb_w && j->h * 2 == j->fb_h) {
			/* Zero-swap ARM NEON 2x burst blit (32B aligned writes to /dev/fb0) */
			for (int y = y0; y < y1; ++y) {
				const uint32_t *src = (const uint32_t *)(j->src + (size_t)y * j->src_stride);
				uint32_t *dst0 = j->fb + (size_t)(y * 2) * (size_t)j->fb_stride_px;
				uint32_t *dst1 = dst0 + j->fb_stride_px;
				int x = 0;
				for (; x + 4 <= j->w; x += 4) {
					uint32x4_t p = vld1q_u32(src + x);
					uint32x4x2_t d = vzipq_u32(p, p);
					vst1q_u32(dst0 + x * 2,     d.val[0]);
					vst1q_u32(dst0 + x * 2 + 4, d.val[1]);
					vst1q_u32(dst1 + x * 2,     d.val[0]);
					vst1q_u32(dst1 + x * 2 + 4, d.val[1]);
				}
				for (; x < j->w; ++x) {
					uint32_t p = src[x];
					dst0[x * 2] = dst0[x * 2 + 1] = p;
					dst1[x * 2] = dst1[x * 2 + 1] = p;
				}
			}
		} else {
			int ox = (j->fb_w - j->w) / 2;
			int oy = (j->fb_h - j->h) / 2;
			if (ox < 0) ox = 0;
			if (oy < 0) oy = 0;
			int cw = (j->w < j->fb_w) ? j->w : j->fb_w;
			for (int y = y0; y < y1 && (oy + y) < j->fb_h; ++y) {
				const uint8_t *src = j->src + (size_t)y * j->src_stride;
				uint32_t *dst = j->fb + (size_t)(oy + y) * (size_t)j->fb_stride_px + ox;
				memcpy(dst, src, (size_t)cw * 4);
			}
		}
	} else {
		/* Fallback glReadPixels RGBA (bottom-up) -> BGRA */
		const uint32_t *rgba = (const uint32_t *)j->src;
		if (j->w * 2 == j->fb_w && j->h * 2 == j->fb_h) {
			for (int y = y0; y < y1; ++y) {
				const uint32_t *src = rgba + (size_t)(j->h - 1 - y) * (size_t)j->w;
				uint32_t *dst0 = j->fb + (size_t)(y * 2) * (size_t)j->fb_stride_px;
				uint32_t *dst1 = dst0 + j->fb_stride_px;
				for (int x = 0; x < j->w; ++x) {
					uint32_t p = src[x];
					uint32_t bgra = 0xff000000U |
							((p & 0x000000ffU) << 16) |
							(p & 0x0000ff00U) |
							((p & 0x00ff0000U) >> 16);
					dst0[x * 2] = dst0[x * 2 + 1] = bgra;
					dst1[x * 2] = dst1[x * 2 + 1] = bgra;
				}
			}
		} else {
			int ox = (j->fb_w - j->w) / 2;
			int oy = (j->fb_h - j->h) / 2;
			if (ox < 0) ox = 0;
			if (oy < 0) oy = 0;
			int cw = (j->w < j->fb_w) ? j->w : j->fb_w;
			for (int y = y0; y < y1 && (oy + y) < j->fb_h; ++y) {
				const uint32_t *src = rgba + (size_t)(j->h - 1 - y) * (size_t)j->w;
				uint32_t *dst = j->fb + (size_t)(oy + y) * (size_t)j->fb_stride_px + ox;
				for (int x = 0; x < cw; ++x) {
					uint32_t p = src[x];
					dst[x] = 0xff000000U |
						 ((p & 0x000000ffU) << 16) |
						 (p & 0x0000ff00U) |
						 ((p & 0x00ff0000U) >> 16);
				}
			}
		}
	}
}

struct worker_arg {
	struct blit_pool *pool;
	int idx;
};

static void *blit_worker(void *arg)
{
	struct worker_arg *wa = (struct worker_arg *)arg;
	struct blit_pool *p = wa->pool;
	int idx = wa->idx;
	int my_epoch = 0;

	for (;;) {
		pthread_mutex_lock(&p->mtx);
		while (!p->quit && p->epoch == my_epoch)
			pthread_cond_wait(&p->cv_start, &p->mtx);
		if (p->quit) {
			pthread_mutex_unlock(&p->mtx);
			break;
		}
		my_epoch = p->epoch;
		struct blit_job job = p->job;
		pthread_mutex_unlock(&p->mtx);

		int y0 = (job.h * idx) / BLIT_THREADS;
		int y1 = (job.h * (idx + 1)) / BLIT_THREADS;
		blit_band(&job, y0, y1);

		pthread_mutex_lock(&p->mtx);
		p->done_count++;
		if (p->done_count == BLIT_THREADS)
			pthread_cond_signal(&p->cv_done);
		pthread_mutex_unlock(&p->mtx);
	}
	return NULL;
}

static void pool_init(struct blit_pool *p, struct worker_arg args[BLIT_THREADS])
{
	memset(p, 0, sizeof(*p));
	pthread_mutex_init(&p->mtx, NULL);
	pthread_cond_init(&p->cv_start, NULL);
	pthread_cond_init(&p->cv_done, NULL);
	for (int i = 0; i < BLIT_THREADS; ++i) {
		args[i].pool = p;
		args[i].idx = i;
		pthread_create(&p->tid[i], NULL, blit_worker, &args[i]);
	}
}

static void pool_run(struct blit_pool *p, const struct blit_job *job)
{
	pthread_mutex_lock(&p->mtx);
	p->job = *job;
	p->done_count = 0;
	p->epoch++;
	pthread_cond_broadcast(&p->cv_start);
	while (p->done_count < BLIT_THREADS)
		pthread_cond_wait(&p->cv_done, &p->mtx);
	pthread_mutex_unlock(&p->mtx);
}

static void pool_destroy(struct blit_pool *p)
{
	pthread_mutex_lock(&p->mtx);
	p->quit = 1;
	pthread_cond_broadcast(&p->cv_start);
	pthread_mutex_unlock(&p->mtx);
	for (int i = 0; i < BLIT_THREADS; ++i)
		pthread_join(p->tid[i], NULL);
	pthread_mutex_destroy(&p->mtx);
	pthread_cond_destroy(&p->cv_start);
	pthread_cond_destroy(&p->cv_done);
}

static void save_ppm_linear_bgra(const char *path, const uint8_t *bgra,
				 uint32_t stride, int w, int h)
{
	FILE *fp = fopen(path, "wb");
	if (!fp) {
		perror(path);
		return;
	}
	fprintf(fp, "P6\n%d %d\n255\n", w, h);
	uint8_t *row = malloc((size_t)w * 3);
	if (row) {
		for (int y = 0; y < h; ++y) {
			const uint8_t *src = bgra + (size_t)y * stride;
			for (int x = 0; x < w; ++x) {
				row[x * 3 + 0] = src[x * 4 + 2]; /* R */
				row[x * 3 + 1] = src[x * 4 + 1]; /* G */
				row[x * 3 + 2] = src[x * 4 + 0]; /* B */
			}
			fwrite(row, 1, (size_t)w * 3, fp);
		}
		free(row);
	}
	fclose(fp);
	printf("[mali450-gles] saved linear GPU snapshot -> %s (%dx%d)\n", path, w, h);
}

static void save_ppm_rgba_flipped(const char *path, const uint8_t *rgba, int w, int h)
{
	FILE *fp = fopen(path, "wb");
	if (!fp) {
		perror(path);
		return;
	}
	fprintf(fp, "P6\n%d %d\n255\n", w, h);
	uint8_t *row = malloc((size_t)w * 3);
	if (row) {
		for (int y = h - 1; y >= 0; --y) {
			const uint8_t *src = rgba + (size_t)y * (size_t)w * 4;
			for (int x = 0; x < w; ++x) {
				row[x * 3 + 0] = src[x * 4 + 0];
				row[x * 3 + 1] = src[x * 4 + 1];
				row[x * 3 + 2] = src[x * 4 + 2];
			}
			fwrite(row, 1, (size_t)w * 3, fp);
		}
		free(row);
	}
	fclose(fp);
	printf("[mali450-gles] saved GPU snapshot -> %s (%dx%d)\n", path, w, h);
}

static void bind_mesh_vbo(GLuint vbo, GLint a_pos, GLint a_norm, GLint a_col)
{
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glVertexAttribPointer((GLuint)a_pos, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)0);
	glVertexAttribPointer((GLuint)a_norm, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)(3 * sizeof(float)));
	glVertexAttribPointer((GLuint)a_col, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)(6 * sizeof(float)));
}

int main(int argc, char **argv)
{
	const char *render_node = "/dev/dri/renderD128";
	const char *fb_node = "/dev/fb0";
	const char *ir_node = "/dev/input/event0";
	const char *snap_path = NULL;
	int width = 960, height = 540;
	int max_frames = 120;
	int scene = 0;
	int hub_mode = 0;
	int allow_sw = 0;
	int use_fb = 1;
	int want_linear = 1;

	for (int i = 1; i < argc; ++i) {
		if (!strcmp(argv[i], "--frames") && i + 1 < argc)
			max_frames = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--width") && i + 1 < argc)
			width = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--height") && i + 1 < argc)
			height = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--scene") && i + 1 < argc)
			scene = atoi(argv[++i]) % 5;
		else if (!strcmp(argv[i], "--hub")) {
			hub_mode = 1;
			max_frames = 0;
		}
		else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc)
			snap_path = argv[++i];
		else if (!strcmp(argv[i], "--node") && i + 1 < argc)
			render_node = argv[++i];
		else if (!strcmp(argv[i], "--allow-sw"))
			allow_sw = 1;
		else if (!strcmp(argv[i], "--no-fb"))
			use_fb = 0;
		else if (!strcmp(argv[i], "--tiled"))
			want_linear = 0;
	}
	signal(SIGINT, on_hub_sig);
	signal(SIGTERM, on_hub_sig);

	/* 1. Open Mali-450 render node & create linear (or tiled) GBM + EGL + GLES2 context */
	int drm_fd = open(render_node, O_RDWR | O_CLOEXEC);
	if (drm_fd < 0) {
		perror(render_node);
		return 1;
	}
	struct gbm_device *gbm = gbm_create_device(drm_fd);
	if (!gbm) {
		fprintf(stderr, "[mali450-gles] gbm_create_device failed\n");
		return 1;
	}

	int linear_mode = 0;
	struct gbm_surface *gsurf = NULL;
	if (want_linear && use_fb) {
		gsurf = gbm_surface_create(
			gbm, (uint32_t)width, (uint32_t)height,
			GBM_FORMAT_XRGB8888,
			GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR);
		if (gsurf)
			linear_mode = 1;
	}
	if (!gsurf) {
		gsurf = gbm_surface_create(
			gbm, (uint32_t)width, (uint32_t)height,
			GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING);
	}
	if (!gsurf) {
		fprintf(stderr, "[mali450-gles] gbm_surface_create failed\n");
		return 1;
	}

	PFNEGLGETPLATFORMDISPLAYEXTPROC get_platform_display =
		(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	EGLDisplay dpy = get_platform_display
		? get_platform_display(EGL_PLATFORM_GBM_KHR, gbm, NULL)
		: eglGetDisplay((EGLNativeDisplayType)gbm);
	if (dpy == EGL_NO_DISPLAY) {
		fprintf(stderr, "[mali450-gles] eglGetDisplay failed\n");
		return 1;
	}
	EGLint maj = 0, min = 0;
	if (!eglInitialize(dpy, &maj, &min)) {
		fprintf(stderr, "[mali450-gles] eglInitialize failed (0x%x)\n", eglGetError());
		return 1;
	}
	eglBindAPI(EGL_OPENGL_ES_API);

	static const EGLint cfg_attr[] = {
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
		EGL_RED_SIZE, 8,
		EGL_GREEN_SIZE, 8,
		EGL_BLUE_SIZE, 8,
		EGL_DEPTH_SIZE, 16,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_NONE
	};
	EGLConfig cfg;
	EGLint ncfg = 0;
	if (!eglChooseConfig(dpy, cfg_attr, &cfg, 1, &ncfg) || ncfg < 1) {
		fprintf(stderr, "[mali450-gles] eglChooseConfig failed\n");
		return 1;
	}
	static const EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
	EGLSurface surf = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)gsurf, NULL);
	if (ctx == EGL_NO_CONTEXT || surf == EGL_NO_SURFACE ||
	    !eglMakeCurrent(dpy, surf, surf, ctx)) {
		fprintf(stderr, "[mali450-gles] EGL bind failed (0x%x)\n", eglGetError());
		return 1;
	}

	const char *vendor = (const char *)glGetString(GL_VENDOR);
	const char *renderer = (const char *)glGetString(GL_RENDERER);
	const char *version = (const char *)glGetString(GL_VERSION);
	printf("[mali450-gles] EGL %d.%d | %s | %s | %s | scene=%d | bo=%s\n",
	       maj, min, vendor ? vendor : "?", renderer ? renderer : "?",
	       version ? version : "?", scene,
	       linear_mode ? "LINEAR+NEON4x" : (use_fb ? "glReadPixels" : "offscreen"));
	fflush(stdout);

	if (!allow_sw && (!renderer || !strstr(renderer, "Mali450"))) {
		fprintf(stderr, "[mali450-gles] REFUSING non-Mali450 renderer: %s\n",
			renderer ? renderer : "NULL");
		return 1;
	}

	/* 2. Open 1080p simpledrm /dev/fb0 for live TV scanout */
	int fb_fd = use_fb ? open(fb_node, O_RDWR) : -1;
	uint32_t *fb_map = NULL;
	size_t fb_bytes = 0;
	int fb_w = 0, fb_h = 0, fb_stride_px = 0;
	if (fb_fd >= 0) {
		struct fb_var_screeninfo vinfo;
		struct fb_fix_screeninfo finfo;
		if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &vinfo) == 0 &&
		    ioctl(fb_fd, FBIOGET_FSCREENINFO, &finfo) == 0 &&
		    vinfo.bits_per_pixel == 32) {
			fb_w = (int)vinfo.xres;
			fb_h = (int)vinfo.yres;
			fb_stride_px = (int)(finfo.line_length / 4);
			fb_bytes = (size_t)finfo.line_length * (size_t)vinfo.yres;
			fb_map = mmap(NULL, fb_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
			if (fb_map == MAP_FAILED)
				fb_map = NULL;
			else
				printf("[mali450-gles] scanout /dev/fb0: %dx%d <- GPU %dx%d (%d NEON threads)\n",
				       fb_w, fb_h, width, height, BLIT_THREADS);
		}
	}

	int ir_fd = open(ir_node, O_RDONLY | O_NONBLOCK);

	/* 3. Compile shaders & upload 3D meshes to Mali-450 VBOs */
	GLuint bg_prog = link_program(BG_VS, BG_FS);
	GLuint mesh_prog = link_program(MESH_VS, MESH_FS);
	if (!bg_prog || !mesh_prog)
		return 1;

	static const float quad[8] = { -1,-1,  1,-1,  -1,1,  1,1 };
	GLuint vbo_quad, vbo_cube, vbo_torus, vbo_sphere;
	struct vertex cube_v[36];
	struct vertex torus_v[36 * 18 * 6];
	struct vertex sphere_v[20 * 32 * 6];
	int n_cube = build_cube(cube_v, 0.88f);
	int n_torus = build_torus(torus_v, 36, 18, 1.85f, 0.22f);
	int n_sphere = build_sphere(sphere_v, 20, 32, 1.25f);

	glGenBuffers(1, &vbo_quad);
	glBindBuffer(GL_ARRAY_BUFFER, vbo_quad);
	glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);

	glGenBuffers(1, &vbo_cube);
	glBindBuffer(GL_ARRAY_BUFFER, vbo_cube);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n_cube * sizeof(struct vertex)), cube_v, GL_STATIC_DRAW);

	glGenBuffers(1, &vbo_torus);
	glBindBuffer(GL_ARRAY_BUFFER, vbo_torus);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n_torus * sizeof(struct vertex)), torus_v, GL_STATIC_DRAW);

	glGenBuffers(1, &vbo_sphere);
	glBindBuffer(GL_ARRAY_BUFFER, vbo_sphere);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n_sphere * sizeof(struct vertex)), sphere_v, GL_STATIC_DRAW);

	GLint bg_a_pos = glGetAttribLocation(bg_prog, "a_pos");
	GLint bg_u_time = glGetUniformLocation(bg_prog, "u_time");
	GLint bg_u_scene = glGetUniformLocation(bg_prog, "u_scene");

	GLint m_a_pos = glGetAttribLocation(mesh_prog, "a_pos");
	GLint m_a_norm = glGetAttribLocation(mesh_prog, "a_norm");
	GLint m_a_col = glGetAttribLocation(mesh_prog, "a_col");
	GLint m_u_mvp = glGetUniformLocation(mesh_prog, "u_mvp");
	GLint m_u_model = glGetUniformLocation(mesh_prog, "u_model");
	GLint m_u_planet = glGetUniformLocation(mesh_prog, "u_planet");

	uint32_t *readbuf = malloc((size_t)width * (size_t)height * 4);
	if (!readbuf)
		return 1;

	struct blit_pool pool;
	struct worker_arg wargs[BLIT_THREADS];
	if (fb_map)
		pool_init(&pool, wargs);

	float proj[16], view[16], vp[16];
	mat4_perspective(proj, (float)(48.0 * M_PI / 180.0),
			 (float)width / (float)height, 0.1f, 30.0f);
	mat4_translate(view, 0.0f, 0.0f, -5.2f);
	mat4_mul(vp, proj, view);

	glViewport(0, 0, width, height);

	double t0 = now_sec();
	double angle = 0.75;
	float speed = 1.0f;
	int paused = 0;
	int frames = 0;
	int snap_frame = (max_frames > 0) ? (max_frames / 2) : 30;
	int snapped = 0;
	uint32_t nonblack = 0;
	int linear_maps_ok = 0;

	/* Hub telemetry, auto-dim backlight state, and live IPC command buffer */
	struct m612_telemetry tel;
	m612_collect_telemetry(&tel);
	int saved_day_bl = tel.backlight >= 100 ? tel.backlight : 640;
	int night_dimmed = 0;
	int prev_scene = scene;
	double last_state_t = 0.0;
	double fps_win_t = t0;
	int fps_win_frames = 0;
	double live_fps = 0.0;
	char pending_snap[192] = { 0 };
	int want_reboot = 0;

	if (scene == 3) {
		m612_write_backlight(M612_BL_NIGHT);
		night_dimmed = 1;
	}

	while (!g_hub_stop && (max_frames <= 0 || frames < max_frames)) {
		int state_dirty = 0;

		if (ir_fd >= 0) {
			struct input_event ev;
			while (read(ir_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
				if (ev.type == EV_KEY && ev.value == 1) {
					if (ev.code == KEY_LEFT) { speed -= 0.5f; state_dirty = 1; }
					else if (ev.code == KEY_RIGHT) { speed += 0.5f; state_dirty = 1; }
					else if (ev.code == KEY_UP || ev.code == KEY_CHANNELUP) {
						scene = (scene + 1) % 5;
						state_dirty = 1;
					}
					else if (ev.code == KEY_DOWN || ev.code == KEY_CHANNELDOWN) {
						scene = (scene + 4) % 5;
						state_dirty = 1;
					}
					else if (ev.code == KEY_VOLUMEUP) {
						int cur = m612_read_backlight();
						int nxt = m612_write_backlight(cur + 64);
						if (scene != 3 && nxt > 0) saved_day_bl = nxt;
						state_dirty = 1;
					}
					else if (ev.code == KEY_VOLUMEDOWN) {
						int cur = m612_read_backlight();
						int nxt = m612_write_backlight(cur - 64);
						if (scene != 3 && nxt > 0) saved_day_bl = nxt;
						state_dirty = 1;
					}
					else if (ev.code == KEY_MUTE) {
						if (!night_dimmed) {
							int cur = m612_read_backlight();
							if (cur >= 100) saved_day_bl = cur;
							m612_write_backlight(M612_BL_NIGHT);
							night_dimmed = 1;
						} else {
							m612_write_backlight(saved_day_bl);
							night_dimmed = 0;
						}
						state_dirty = 1;
					}
					else if (ev.code == KEY_ENTER) { paused = !paused; state_dirty = 1; }
					else if (ev.code == KEY_ESC || ev.code == KEY_BACK || ev.code == KEY_POWER) {
						if (hub_mode)
							want_reboot = 1;
						g_hub_stop = 1;
						break;
					}
				}
			}
		}

		/* Poll non-blocking IPC command file from Web Remote (:8080) or SSH */
		if (hub_mode) {
			FILE *cf = fopen(M612_CMD_PATH, "r");
			if (cf) {
				char cmd[192] = { 0 };
				if (fgets(cmd, sizeof(cmd), cf)) {
					size_t cl = strlen(cmd);
					while (cl > 0 && (cmd[cl - 1] == '\n' || cmd[cl - 1] == '\r'))
						cmd[--cl] = '\0';
					if (strncmp(cmd, "mode ", 5) == 0) {
						int nm = atoi(cmd + 5);
						if (nm >= 0 && nm <= 4) { scene = nm; state_dirty = 1; }
					} else if (strncmp(cmd, "bl ", 3) == 0) {
						int nb = m612_write_backlight(atoi(cmd + 3));
						if (scene != 3 && nb > 0) saved_day_bl = nb;
						state_dirty = 1;
					} else if (strncmp(cmd, "speed ", 6) == 0) {
						speed = (float)atof(cmd + 6);
						state_dirty = 1;
					} else if (strcmp(cmd, "faster") == 0) {
						speed += 0.5f;
						state_dirty = 1;
					} else if (strcmp(cmd, "slower") == 0) {
						speed -= 0.5f;
						state_dirty = 1;
					} else if (strcmp(cmd, "toggle_pause") == 0) {
						paused = !paused;
						state_dirty = 1;
					} else if (strncmp(cmd, "snap ", 5) == 0) {
						snprintf(pending_snap, sizeof(pending_snap), "%s", cmd + 5);
					} else if (strcmp(cmd, "reboot") == 0) {
						want_reboot = 1;
						g_hub_stop = 1;
					}
				}
				fclose(cf);
				unlink(M612_CMD_PATH);
			}
		}

		/* Auto-dim hardware backlight on entering Night Clock (Mode 3) & restore on exit */
		if (scene != prev_scene) {
			if (scene == 3 && !night_dimmed) {
				int cur = m612_read_backlight();
				if (cur >= 100) saved_day_bl = cur;
				m612_write_backlight(M612_BL_NIGHT);
				night_dimmed = 1;
			} else if (prev_scene == 3 && scene != 3 && night_dimmed) {
				m612_write_backlight(saved_day_bl);
				night_dimmed = 0;
			}
			prev_scene = scene;
			state_dirty = 1;
		}

		if (g_hub_stop)
			break;

		double now_t = now_sec();
		if (now_t - fps_win_t >= 1.0) {
			live_fps = (double)fps_win_frames / (now_t - fps_win_t);
			fps_win_t = now_t;
			fps_win_frames = 0;
		}
		if (hub_mode && (state_dirty || (now_t - last_state_t >= 1.0))) {
			m612_collect_telemetry(&tel);
			m612_write_state_json(&tel, scene, live_fps, paused, speed, renderer);
			last_state_t = now_t;
		}

		/* Modes 3 (Night Clock) & 4 (Live Telemetry HUD): zero-flicker NEON canvas */
		if (scene == 3 || scene == 4) {
			if (!hub_mode || (now_t - last_state_t >= 0.25))
				m612_collect_telemetry(&tel);
			if (scene == 3)
				m612_render_night_clock(readbuf, width, height, &tel, now_t);
			else
				m612_render_telemetry_hud(readbuf, width, height, &tel, renderer);

			if (fb_map) {
				struct blit_job job = {
					.fb = fb_map,
					.fb_w = fb_w,
					.fb_h = fb_h,
					.fb_stride_px = fb_stride_px,
					.src = (const uint8_t *)readbuf,
					.src_stride = (uint32_t)width * 4U,
					.w = width,
					.h = height,
					.linear_bgra = 1,
				};
				pool_run(&pool, &job);
			}
			if (!snapped && (frames == snap_frame || !hub_mode)) {
				nonblack = (uint32_t)(width * height);
				if (snap_path)
					save_ppm_linear_bgra(snap_path, (const uint8_t *)readbuf, (uint32_t)width * 4U, width, height);
				snapped = 1;
			}
			if (pending_snap[0]) {
				char tmp_s[224];
				snprintf(tmp_s, sizeof(tmp_s), "%s.tmp", pending_snap);
				save_ppm_linear_bgra(tmp_s, (const uint8_t *)readbuf, (uint32_t)width * 4U, width, height);
				rename(tmp_s, pending_snap);
				pending_snap[0] = '\0';
			}
			frames++;
			fps_win_frames++;
			if (hub_mode)
				usleep(180000);
			continue;
		}

		float t = (float)angle;
		glClearColor(0.02f, 0.05f, 0.13f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		/* Pass 1: Animated GLSL Backdrop */
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glUseProgram(bg_prog);
		glUniform1f(bg_u_time, t);
		glUniform1f(bg_u_scene, (float)scene);
		glBindBuffer(GL_ARRAY_BUFFER, vbo_quad);
		glEnableVertexAttribArray((GLuint)bg_a_pos);
		glVertexAttribPointer((GLuint)bg_a_pos, 2, GL_FLOAT, GL_FALSE, 0, 0);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		glDisableVertexAttribArray((GLuint)bg_a_pos);

		/* Pass 2: Hardware Z-buffered 3D Scene */
		glEnable(GL_DEPTH_TEST);
		glEnable(GL_CULL_FACE);
		glUseProgram(mesh_prog);
		glEnableVertexAttribArray((GLuint)m_a_pos);
		glEnableVertexAttribArray((GLuint)m_a_norm);
		glEnableVertexAttribArray((GLuint)m_a_col);

		float rx[16], ry[16], rz[16], tr[16], sc[16], model[16], mvp[16], tmp[16];

		if (scene == 0) {
			/* Scene 0: Midnight-Aurora Crystal Cube + Tilted Z-Buffered Golden Torus */
			glUniform1f(m_u_planet, 0.0f);
			mat4_rot_y(ry, t * 0.9f);
			mat4_rot_x(rx, t * 0.6f);
			mat4_mul(model, ry, rx);
			mat4_mul(mvp, vp, model);
			glUniformMatrix4fv(m_u_model, 1, GL_FALSE, model);
			glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
			bind_mesh_vbo(vbo_cube, m_a_pos, m_a_norm, m_a_col);
			glDrawArrays(GL_TRIANGLES, 0, n_cube);

			/* Tilted at ~26 deg so front arc crosses in front of cube & back arc behind! */
			mat4_rot_z(rz, 0.42f);
			mat4_rot_x(rx, 0.44f + 0.14f * sinf(t * 0.8f));
			mat4_rot_y(ry, -t * 1.1f);
			mat4_mul(tmp, rz, rx);
			mat4_mul(model, tmp, ry);
			mat4_mul(mvp, vp, model);
			glUniformMatrix4fv(m_u_model, 1, GL_FALSE, model);
			glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
			bind_mesh_vbo(vbo_torus, m_a_pos, m_a_norm, m_a_col);
			glDrawArrays(GL_TRIANGLES, 0, n_torus);
		} else if (scene == 1) {
			/* Scene 1: Procedural 3D Exoplanet + Twin Orbital Rings */
			glUniform1f(m_u_planet, 1.0f);
			mat4_rot_z(rz, 0.25f);
			mat4_rot_y(ry, t * 0.7f);
			mat4_mul(model, rz, ry);
			mat4_mul(mvp, vp, model);
			glUniformMatrix4fv(m_u_model, 1, GL_FALSE, model);
			glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
			bind_mesh_vbo(vbo_sphere, m_a_pos, m_a_norm, m_a_col);
			glDrawArrays(GL_TRIANGLES, 0, n_sphere);

			glUniform1f(m_u_planet, 0.0f);
			bind_mesh_vbo(vbo_torus, m_a_pos, m_a_norm, m_a_col);
			for (int ring = 0; ring < 2; ++ring) {
				float tilt = ring ? -0.52f : 0.36f;
				mat4_rot_z(rz, ring ? -0.35f : 0.30f);
				mat4_rot_x(rx, tilt);
				mat4_rot_y(ry, (ring ? 1.0f : -1.0f) * t * 0.9f);
				mat4_scale(sc, ring ? 1.22f : 0.98f);
				mat4_mul(tmp, rz, rx);
				mat4_mul(model, tmp, ry);
				mat4_mul(tmp, model, sc);
				mat4_mul(mvp, vp, tmp);
				glUniformMatrix4fv(m_u_model, 1, GL_FALSE, tmp);
				glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
				glDrawArrays(GL_TRIANGLES, 0, n_torus);
			}
		} else {
			/* Scene 2: 12-Cube Orbital Stress Lattice + Central Torus */
			glUniform1f(m_u_planet, 0.0f);
			mat4_rot_x(rx, 0.50f + t * 0.4f);
			mat4_rot_y(ry, t * 0.8f);
			mat4_mul(model, rx, ry);
			mat4_mul(mvp, vp, model);
			glUniformMatrix4fv(m_u_model, 1, GL_FALSE, model);
			glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
			bind_mesh_vbo(vbo_torus, m_a_pos, m_a_norm, m_a_col);
			glDrawArrays(GL_TRIANGLES, 0, n_torus);

			bind_mesh_vbo(vbo_cube, m_a_pos, m_a_norm, m_a_col);
			for (int k = 0; k < 12; ++k) {
				float a = t * 0.85f + (float)k * (2.0f * (float)M_PI / 12.0f);
				float rad = 1.95f + 0.35f * sinf(t * 1.4f + (float)k);
				mat4_translate(tr, rad * cosf(a), 0.75f * sinf(a * 2.0f), rad * sinf(a));
				mat4_rot_y(ry, t * 2.0f + (float)k);
				mat4_rot_x(rx, t * 1.3f - (float)k);
				mat4_scale(sc, 0.34f);
				mat4_mul(tmp, tr, ry);
				mat4_mul(model, tmp, rx);
				mat4_mul(tmp, model, sc);
				mat4_mul(mvp, vp, tmp);
				glUniformMatrix4fv(m_u_model, 1, GL_FALSE, tmp);
				glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
				glDrawArrays(GL_TRIANGLES, 0, n_cube);
			}
		}

		glDisableVertexAttribArray((GLuint)m_a_pos);
		glDisableVertexAttribArray((GLuint)m_a_norm);
		glDisableVertexAttribArray((GLuint)m_a_col);

		/* Fast path: linear GBM BO map -> 4-core NEON burst blit (zero glReadPixels!) */
		if (linear_mode && fb_map) {
			eglSwapBuffers(dpy, surf);
			struct gbm_bo *bo = gbm_surface_lock_front_buffer(gsurf);
			if (bo) {
				uint32_t stride = 0;
				void *map_data = NULL;
				void *ptr = gbm_bo_map(bo, 0, 0, (uint32_t)width, (uint32_t)height,
						       GBM_BO_TRANSFER_READ, &stride, &map_data);
				if (ptr) {
					linear_maps_ok++;
					struct blit_job job = {
						.fb = fb_map,
						.fb_w = fb_w,
						.fb_h = fb_h,
						.fb_stride_px = fb_stride_px,
						.src = (const uint8_t *)ptr,
						.src_stride = stride,
						.w = width,
						.h = height,
						.linear_bgra = 1,
					};
					pool_run(&pool, &job);
					if (!snapped && frames == snap_frame) {
						for (int y = 0; y < height; ++y) {
							const uint32_t *row = (const uint32_t *)((const uint8_t *)ptr + (size_t)y * stride);
							for (int x = 0; x < width; ++x)
								if ((row[x] & 0x00ffffffU) != 0)
									nonblack++;
						}
						if (snap_path)
							save_ppm_linear_bgra(snap_path, (const uint8_t *)ptr, stride, width, height);
						snapped = 1;
					}
					if (pending_snap[0]) {
						char tmp_s[224];
						snprintf(tmp_s, sizeof(tmp_s), "%s.tmp", pending_snap);
						save_ppm_linear_bgra(tmp_s, (const uint8_t *)ptr, stride, width, height);
						rename(tmp_s, pending_snap);
						pending_snap[0] = '\0';
					}
					gbm_bo_unmap(bo, map_data);
				} else {
					linear_mode = 0; /* fall back cleanly if driver refuses map */
				}
				gbm_surface_release_buffer(gsurf, bo);
			}
		} else {
			if (fb_map || (!snapped && frames == snap_frame)) {
				glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, readbuf);
				if (fb_map) {
					struct blit_job job = {
						.fb = fb_map,
						.fb_w = fb_w,
						.fb_h = fb_h,
						.fb_stride_px = fb_stride_px,
						.src = (const uint8_t *)readbuf,
						.src_stride = (uint32_t)width * 4U,
						.w = width,
						.h = height,
						.linear_bgra = 0,
					};
					pool_run(&pool, &job);
				}
			}
			eglSwapBuffers(dpy, surf);
			struct gbm_bo *bo = gbm_surface_lock_front_buffer(gsurf);
			if (bo)
				gbm_surface_release_buffer(gsurf, bo);

			if (!snapped && frames == snap_frame) {
				for (int k = 0; k < width * height; ++k)
					if ((readbuf[k] & 0x00ffffffU) != 0)
						nonblack++;
				if (snap_path)
					save_ppm_rgba_flipped(snap_path, (const uint8_t *)readbuf, width, height);
				snapped = 1;
			}
		}

		if (!paused)
			angle += 0.032 * (double)speed;
		frames++;
		fps_win_frames++;
	}

	if (night_dimmed)
		m612_write_backlight(saved_day_bl);
	if (want_reboot) {
		FILE *rf = fopen(M612_REBOOT_FLAG, "w");
		if (rf) {
			fprintf(rf, "hub\n");
			fclose(rf);
		}
	}

	double dt = now_sec() - t0;
	double fps = (dt > 0.0) ? ((double)frames / dt) : 0.0;
	printf("[mali450-gles] scene=%d rendered %d frames (%dx%d, linear_maps=%d) in %.3fs = %.2f FPS (%.2f ms/frame, nonblack=%u/%d)\n",
	       scene, frames, width, height, linear_maps_ok, dt, fps,
	       frames ? (dt * 1000.0 / frames) : 0.0, nonblack, width * height);
	printf("MALI450_MESA_GLES2_CHECK: %s\n",
	       (frames > 0 && nonblack > (uint32_t)(width * height / 2)) ? "PASS" : "FAIL");

	if (fb_map)
		pool_destroy(&pool);
	free(readbuf);
	if (fb_map)
		munmap(fb_map, fb_bytes);
	if (fb_fd >= 0)
		close(fb_fd);
	if (ir_fd >= 0)
		close(ir_fd);
	eglDestroySurface(dpy, surf);
	eglDestroyContext(dpy, ctx);
	eglTerminate(dpy);
	gbm_surface_destroy(gsurf);
	gbm_device_destroy(gbm);
	close(drm_fd);
	return (frames > 0 && nonblack > (uint32_t)(width * height / 2)) ? 0 : 1;
}
