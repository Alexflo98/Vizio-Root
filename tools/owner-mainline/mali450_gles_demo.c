// SPDX-License-Identifier: MIT
/*
 * Real Hardware-Accelerated ARM Mali-450 MP4 OpenGL ES 2.0 3D Demo for MG186
 * Mainline Linux 6.12 LTS (Mesa Gallium3D lima on /dev/dri/renderD128 -> /dev/fb0).
 *
 * Uses zero X11/Wayland dependencies:
 *   - Opens /dev/dri/renderD128 (Mali-450 MP4) via GBM + EGL + OpenGL ES 2.0.
 *   - Compiles & executes real GLSL ES 1.00 vertex + fragment shaders on the
 *     Mali-450 Geometry Processor (GP) and all 4 Pixel Processors (pp0..pp3):
 *       1. Animated full-screen Midnight-Aurora plasma shader backdrop.
 *       2. Hardware depth-tested 3D rotating crystal cube + orbiting metallic
 *          torus ring with per-fragment Blinn-Phong + Fresnel rim lighting.
 *   - Scales/blits each GPU-rendered frame straight to the TV's 1080p simpledrm
 *     framebuffer (/dev/fb0) with live Vizio NEC IR remote control (/dev/input/event0).
 *   - Supports --frames N (benchmark mode) and --snapshot <file.ppm>.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <math.h>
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
	"uniform float u_theme;\n"
	"void main() {\n"
	"  vec2 p = v_uv * 2.0 - 1.0;\n"
	"  float wave1 = sin(p.x * 3.2 + u_time * 0.9 + sin(p.y * 2.5 - u_time * 0.5));\n"
	"  float wave2 = cos(p.y * 4.0 - u_time * 0.7 + cos(p.x * 2.1 + u_time * 0.4));\n"
	"  float band = exp(-abs(p.y - 0.18 * wave1 - 0.10 * wave2) * 3.8);\n"
	"  float glow = exp(-dot(p, p) * 1.4);\n"
	"  vec3 base = mix(vec3(0.02, 0.05, 0.13), vec3(0.06, 0.03, 0.16), v_uv.y);\n"
	"  vec3 c1 = (u_theme < 0.5) ? vec3(0.08, 0.78, 0.98) : vec3(0.98, 0.42, 0.18);\n"
	"  vec3 c2 = (u_theme < 0.5) ? vec3(0.22, 0.92, 0.56) : vec3(0.82, 0.20, 0.92);\n"
	"  vec3 col = base + band * mix(c1, c2, 0.5 + 0.5 * wave2) * 0.58 + glow * c1 * 0.16;\n"
	"  gl_FragColor = vec4(col, 1.0);\n"
	"}\n";

static const char *MESH_VS =
	"attribute vec3 a_pos;\n"
	"attribute vec3 a_norm;\n"
	"attribute vec3 a_col;\n"
	"uniform mat4 u_mvp;\n"
	"uniform mat4 u_model;\n"
	"varying vec3 v_norm;\n"
	"varying vec3 v_world;\n"
	"varying vec3 v_col;\n"
	"void main() {\n"
	"  vec4 wpos = u_model * vec4(a_pos, 1.0);\n"
	"  v_world = wpos.xyz;\n"
	"  v_norm = normalize((u_model * vec4(a_norm, 0.0)).xyz);\n"
	"  v_col = a_col;\n"
	"  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
	"}\n";

static const char *MESH_FS =
	"precision mediump float;\n"
	"varying vec3 v_norm;\n"
	"varying vec3 v_world;\n"
	"varying vec3 v_col;\n"
	"void main() {\n"
	"  vec3 N = normalize(v_norm);\n"
	"  vec3 L1 = normalize(vec3(2.2, 2.8, 3.5) - v_world);\n"
	"  vec3 L2 = normalize(vec3(-2.6, -1.2, 2.2) - v_world);\n"
	"  vec3 V = normalize(vec3(0.0, 0.0, 5.2) - v_world);\n"
	"  vec3 H1 = normalize(L1 + V);\n"
	"  float diff1 = max(dot(N, L1), 0.0);\n"
	"  float diff2 = max(dot(N, L2), 0.0);\n"
	"  float spec = pow(max(dot(N, H1), 0.0), 28.0);\n"
	"  float fresnel = pow(1.0 - max(dot(N, V), 0.0), 2.6);\n"
	"  vec3 col = v_col * (0.20 + 0.85 * diff1 + 0.30 * diff2)\n"
	"           + vec3(0.95, 0.98, 1.0) * spec * 0.65\n"
	"           + vec3(0.25, 0.82, 1.0) * fresnel * 0.45;\n"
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

/* ---------------- Procedural 3D Geometry (Cube + Torus Ring) ---------------- */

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
				q[k].r  = 0.96f;
				q[k].g  = 0.76f + 0.16f * sinf(uu[k] * 2.0f);
				q[k].b  = 0.24f + 0.30f * cosf(uu[k] * 2.0f);
			}
			v[n++] = q[0]; v[n++] = q[1]; v[n++] = q[2];
			v[n++] = q[0]; v[n++] = q[2]; v[n++] = q[3];
		}
	}
	return n;
}

static void save_ppm(const char *path, const uint8_t *rgba, int w, int h)
{
	FILE *fp = fopen(path, "wb");
	if (!fp) {
		perror(path);
		return;
	}
	fprintf(fp, "P6\n%d %d\n255\n", w, h);
	/* Flip Y from OpenGL bottom-left origin to top-left image */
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
	printf("[mali450-gles] saved live GPU snapshot -> %s (%dx%d)\n", path, w, h);
}

/* Blit RGBA (OpenGL bottom-up) onto 1920x1080 ARGB8888 /dev/fb0 (2x or 1x centered) */
static void blit_to_fb(uint32_t *fb, int fb_w, int fb_h, int fb_stride_px,
		       const uint32_t *rgba, int w, int h)
{
	if (!fb)
		return;
	if (w * 2 == fb_w && h * 2 == fb_h) {
		/* Exact 2x integer scale (960x540 -> 1920x1080) with RGBA->BGRA swap */
		for (int y = 0; y < h; ++y) {
			const uint32_t *src = rgba + (size_t)(h - 1 - y) * (size_t)w;
			uint32_t *dst0 = fb + (size_t)(y * 2) * (size_t)fb_stride_px;
			uint32_t *dst1 = dst0 + fb_stride_px;
			for (int x = 0; x < w; ++x) {
				uint32_t p = src[x];
				uint32_t bgra = 0xff000000U |
						((p & 0x000000ffU) << 16) |
						(p & 0x0000ff00U) |
						((p & 0x00ff0000U) >> 16);
				dst0[x * 2] = bgra;
				dst0[x * 2 + 1] = bgra;
				dst1[x * 2] = bgra;
				dst1[x * 2 + 1] = bgra;
			}
		}
	} else {
		int ox = (fb_w - w) / 2;
		int oy = (fb_h - h) / 2;
		if (ox < 0) ox = 0;
		if (oy < 0) oy = 0;
		int cw = (w < fb_w) ? w : fb_w;
		int ch = (h < fb_h) ? h : fb_h;
		for (int y = 0; y < ch; ++y) {
			const uint32_t *src = rgba + (size_t)(h - 1 - y) * (size_t)w;
			uint32_t *dst = fb + (size_t)(oy + y) * (size_t)fb_stride_px + ox;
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

int main(int argc, char **argv)
{
	const char *render_node = "/dev/dri/renderD128";
	const char *fb_node = "/dev/fb0";
	const char *ir_node = "/dev/input/event0";
	const char *snap_path = NULL;
	int width = 960, height = 540;
	int max_frames = 120;
	int allow_sw = 0;
	int use_fb = 1;

	for (int i = 1; i < argc; ++i) {
		if (!strcmp(argv[i], "--frames") && i + 1 < argc)
			max_frames = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--width") && i + 1 < argc)
			width = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--height") && i + 1 < argc)
			height = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc)
			snap_path = argv[++i];
		else if (!strcmp(argv[i], "--node") && i + 1 < argc)
			render_node = argv[++i];
		else if (!strcmp(argv[i], "--allow-sw"))
			allow_sw = 1;
		else if (!strcmp(argv[i], "--no-fb"))
			use_fb = 0;
	}

	/* 1. Open Mali-450 render node & create GBM + EGL + GLES2 context */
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
	struct gbm_surface *gsurf = gbm_surface_create(
		gbm, (uint32_t)width, (uint32_t)height,
		GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING);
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
		fprintf(stderr, "[mali450-gles] EGL context/surface bind failed (0x%x)\n", eglGetError());
		return 1;
	}

	const char *vendor = (const char *)glGetString(GL_VENDOR);
	const char *renderer = (const char *)glGetString(GL_RENDERER);
	const char *version = (const char *)glGetString(GL_VERSION);
	const char *glsl = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);
	printf("[mali450-gles] EGL %d.%d | GL_VENDOR=%s | GL_RENDERER=%s | GL_VERSION=%s | GLSL=%s\n",
	       maj, min, vendor ? vendor : "?", renderer ? renderer : "?",
	       version ? version : "?", glsl ? glsl : "?");
	fflush(stdout);

	if (!allow_sw && (!renderer || !strstr(renderer, "Mali450"))) {
		fprintf(stderr, "[mali450-gles] REFUSING non-Mali450 renderer: %s\n",
			renderer ? renderer : "NULL");
		return 1;
	}

	/* 2. Open 1080p simpledrm /dev/fb0 for live TV scanout (optional if --no-fb) */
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
				printf("[mali450-gles] scanout /dev/fb0: %dx%d (stride=%d px) <- GPU %dx%d\n",
				       fb_w, fb_h, fb_stride_px, width, height);
		}
	}

	/* 3. Optional non-blocking Vizio IR remote input (/dev/input/event0) */
	int ir_fd = open(ir_node, O_RDONLY | O_NONBLOCK);
	if (ir_fd >= 0)
		printf("[mali450-gles] Vizio IR remote listening on %s\n", ir_node);

	/* 4. Compile shaders & upload geometry to Mali-450 VBOs */
	GLuint bg_prog = link_program(BG_VS, BG_FS);
	GLuint mesh_prog = link_program(MESH_VS, MESH_FS);
	if (!bg_prog || !mesh_prog)
		return 1;

	static const float quad[8] = { -1,-1,  1,-1,  -1,1,  1,1 };
	GLuint vbo_quad, vbo_cube, vbo_torus;
	struct vertex cube_v[36];
	struct vertex torus_v[36 * 18 * 6];
	int n_cube = build_cube(cube_v, 0.92f);
	int n_torus = build_torus(torus_v, 36, 18, 1.85f, 0.24f);

	glGenBuffers(1, &vbo_quad);
	glBindBuffer(GL_ARRAY_BUFFER, vbo_quad);
	glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);

	glGenBuffers(1, &vbo_cube);
	glBindBuffer(GL_ARRAY_BUFFER, vbo_cube);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n_cube * sizeof(struct vertex)), cube_v, GL_STATIC_DRAW);

	glGenBuffers(1, &vbo_torus);
	glBindBuffer(GL_ARRAY_BUFFER, vbo_torus);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n_torus * sizeof(struct vertex)), torus_v, GL_STATIC_DRAW);

	GLint bg_a_pos = glGetAttribLocation(bg_prog, "a_pos");
	GLint bg_u_time = glGetUniformLocation(bg_prog, "u_time");
	GLint bg_u_theme = glGetUniformLocation(bg_prog, "u_theme");

	GLint m_a_pos = glGetAttribLocation(mesh_prog, "a_pos");
	GLint m_a_norm = glGetAttribLocation(mesh_prog, "a_norm");
	GLint m_a_col = glGetAttribLocation(mesh_prog, "a_col");
	GLint m_u_mvp = glGetUniformLocation(mesh_prog, "u_mvp");
	GLint m_u_model = glGetUniformLocation(mesh_prog, "u_model");

	uint32_t *readbuf = malloc((size_t)width * (size_t)height * 4);
	if (!readbuf)
		return 1;

	float proj[16], view[16], vp[16];
	mat4_perspective(proj, (float)(48.0 * M_PI / 180.0),
			 (float)width / (float)height, 0.1f, 30.0f);
	mat4_translate(view, 0.0f, 0.0f, -5.2f);
	mat4_mul(vp, proj, view);

	glViewport(0, 0, width, height);
	glEnable(GL_CULL_FACE);

	double t0 = now_sec();
	double angle = 0.65;
	float speed = 1.0f;
	float theme = 0.0f;
	int paused = 0;
	int frames = 0;
	int snap_frame = (max_frames > 0) ? (max_frames / 2) : 30;
	int snapped = 0;
	uint32_t nonblack = 0;

	while (max_frames <= 0 || frames < max_frames) {
		/* Poll Vizio IR remote if present */
		if (ir_fd >= 0) {
			struct input_event ev;
			while (read(ir_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
				if (ev.type == EV_KEY && ev.value == 1) {
					if (ev.code == KEY_LEFT) speed -= 0.5f;
					else if (ev.code == KEY_RIGHT) speed += 0.5f;
					else if (ev.code == KEY_UP || ev.code == KEY_DOWN) theme = 1.0f - theme;
					else if (ev.code == KEY_ENTER) paused = !paused;
					else if (ev.code == KEY_ESC || ev.code == KEY_BACK) {
						max_frames = frames;
						break;
					}
				}
			}
		}

		float t = (float)angle;
		glClearColor(0.02f, 0.05f, 0.13f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		/* Pass 1: Animated Aurora GLSL Backdrop */
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glUseProgram(bg_prog);
		glUniform1f(bg_u_time, t);
		glUniform1f(bg_u_theme, theme);
		glBindBuffer(GL_ARRAY_BUFFER, vbo_quad);
		glEnableVertexAttribArray((GLuint)bg_a_pos);
		glVertexAttribPointer((GLuint)bg_a_pos, 2, GL_FLOAT, GL_FALSE, 0, 0);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		glDisableVertexAttribArray((GLuint)bg_a_pos);

		/* Pass 2: Hardware Z-buffered 3D Crystal Cube + Orbiting Torus Ring */
		glEnable(GL_DEPTH_TEST);
		glEnable(GL_CULL_FACE);
		glUseProgram(mesh_prog);
		glEnableVertexAttribArray((GLuint)m_a_pos);
		glEnableVertexAttribArray((GLuint)m_a_norm);
		glEnableVertexAttribArray((GLuint)m_a_col);

		/* Crystal cube */
		float rx[16], ry[16], rz[16], model[16], mvp[16], tmp[16];
		mat4_rot_y(ry, t * 0.9f);
		mat4_rot_x(rx, t * 0.6f);
		mat4_mul(model, ry, rx);
		mat4_mul(mvp, vp, model);
		glUniformMatrix4fv(m_u_model, 1, GL_FALSE, model);
		glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
		glBindBuffer(GL_ARRAY_BUFFER, vbo_cube);
		glVertexAttribPointer((GLuint)m_a_pos, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)0);
		glVertexAttribPointer((GLuint)m_a_norm, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)(3 * sizeof(float)));
		glVertexAttribPointer((GLuint)m_a_col, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)(6 * sizeof(float)));
		glDrawArrays(GL_TRIANGLES, 0, n_cube);

		/* Orbiting golden torus ring (tilted diagonally to showcase 3D Z-buffer) */
		mat4_rot_z(rz, 0.55f + 0.25f * sinf(t * 0.7f));
		mat4_rot_x(rx, 1.05f + 0.35f * sinf(t * 0.5f));
		mat4_rot_y(ry, -t * 1.15f);
		mat4_mul(tmp, rz, rx);
		mat4_mul(model, tmp, ry);
		mat4_mul(mvp, vp, model);
		glUniformMatrix4fv(m_u_model, 1, GL_FALSE, model);
		glUniformMatrix4fv(m_u_mvp, 1, GL_FALSE, mvp);
		glBindBuffer(GL_ARRAY_BUFFER, vbo_torus);
		glVertexAttribPointer((GLuint)m_a_pos, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)0);
		glVertexAttribPointer((GLuint)m_a_norm, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)(3 * sizeof(float)));
		glVertexAttribPointer((GLuint)m_a_col, 3, GL_FLOAT, GL_FALSE, sizeof(struct vertex), (void *)(6 * sizeof(float)));
		glDrawArrays(GL_TRIANGLES, 0, n_torus);

		glDisableVertexAttribArray((GLuint)m_a_pos);
		glDisableVertexAttribArray((GLuint)m_a_norm);
		glDisableVertexAttribArray((GLuint)m_a_col);

		/* Read back Mali-450 rendered frame when scanning out to /dev/fb0 or snapshotting */
		if (fb_map || (!snapped && frames == snap_frame)) {
			glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, readbuf);
			if (fb_map)
				blit_to_fb(fb_map, fb_w, fb_h, fb_stride_px, readbuf, width, height);
		}

		eglSwapBuffers(dpy, surf);
		struct gbm_bo *bo = gbm_surface_lock_front_buffer(gsurf);
		if (bo)
			gbm_surface_release_buffer(gsurf, bo);

		if (!snapped && frames == snap_frame) {
			for (int k = 0; k < width * height; ++k) {
				if ((readbuf[k] & 0x00ffffffU) != 0)
					nonblack++;
			}
			if (snap_path)
				save_ppm(snap_path, (const uint8_t *)readbuf, width, height);
			snapped = 1;
		}

		if (!paused)
			angle += 0.032 * (double)speed;
		frames++;
	}

	double dt = now_sec() - t0;
	double fps = (dt > 0.0) ? ((double)frames / dt) : 0.0;
	printf("[mali450-gles] rendered %d frames (%dx%d -> /dev/fb0) in %.3fs = %.2f FPS (%.2f ms/frame, nonblack=%u/%d)\n",
	       frames, width, height, dt, fps, frames ? (dt * 1000.0 / frames) : 0.0,
	       nonblack, width * height);
	printf("MALI450_MESA_GLES2_CHECK: %s\n",
	       (frames > 0 && nonblack > (uint32_t)(width * height / 2)) ? "PASS" : "FAIL");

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
