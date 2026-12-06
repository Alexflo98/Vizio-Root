// SPDX-License-Identifier: MIT
/*
 * Lightweight Web Remote & Telemetry Server for MG186 Mainline Linux 6.12 GPU Hub.
 * Listens on 0.0.0.0:8080 (LAN-accessible from phone/laptop):
 *   GET  /                    -> Responsive dark-glass GPU Hub Web Remote UI
 *   GET  /api/status          -> Live JSON telemetry (mode, FPS, Mali IRQs, RAM, PWM, WDT)
 *   POST /api/mode?m=0..4     -> Switch live GPU Hub mode (3D scenes, Night Clock, HUD)
 *   POST /api/backlight?duty= -> Set physical TV LED backlight PWM (25..1025)
 *   POST /api/control?act=... -> 3D playback control (pause, faster, slower, reset)
 *   GET  /api/snapshot.ppm    -> Live TV screen capture (rendered directly onto HTML canvas)
 *   POST /api/reboot          -> Clean unmount + instant reboot back to Stock Vizio OS
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define M612_CMD_PATH     "/tmp/m612-cmd"
#define M612_STATE_PATH   "/tmp/m612-state.json"
#define M612_REBOOT_FLAG  "/tmp/m612-reboot"
#define M612_BL_PATH      "/sys/module/mg186_earlycon/parameters/backlight"
#define M612_SNAP_PATH    "/tmp/m612-web-snap.ppm"

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int s)
{
	(void)s;
	g_stop = 1;
}

static void send_all(int fd, const void *buf, size_t len)
{
	const char *p = (const char *)buf;
	while (len > 0) {
		ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
		if (n <= 0) {
			if (n < 0 && errno == EINTR)
				continue;
			break;
		}
		p += n;
		len -= (size_t)n;
	}
}

static void send_http(int fd, int code, const char *status, const char *ctype,
		      const void *body, size_t blen)
{
	char hdr[512];
	int hn = snprintf(hdr, sizeof(hdr),
			  "HTTP/1.1 %d %s\r\n"
			  "Content-Type: %s\r\n"
			  "Content-Length: %zu\r\n"
			  "Cache-Control: no-store\r\n"
			  "Connection: close\r\n\r\n",
			  code, status, ctype, blen);
	send_all(fd, hdr, (size_t)hn);
	if (body && blen > 0)
		send_all(fd, body, blen);
}

static void write_cmd(const char *cmd)
{
	char tmp[96];
	snprintf(tmp, sizeof(tmp), "%s.tmp", M612_CMD_PATH);
	FILE *f = fopen(tmp, "w");
	if (!f)
		return;
	fprintf(f, "%s\n", cmd);
	fclose(f);
	rename(tmp, M612_CMD_PATH);
}

static int parse_int_param(const char *query, const char *key, int *out)
{
	if (!query)
		return 0;
	size_t klen = strlen(key);
	const char *p = query;
	while (*p) {
		if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
			*out = atoi(p + klen + 1);
			return 1;
		}
		p = strchr(p, '&');
		if (!p)
			break;
		++p;
	}
	return 0;
}

static int parse_str_param(const char *query, const char *key, char *out, size_t sz)
{
	if (!query)
		return 0;
	size_t klen = strlen(key);
	const char *p = query;
	while (*p) {
		if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
			const char *v = p + klen + 1;
			size_t i = 0;
			while (v[i] && v[i] != '&' && i + 1 < sz) {
				out[i] = v[i];
				++i;
			}
			out[i] = '\0';
			return 1;
		}
		p = strchr(p, '&');
		if (!p)
			break;
		++p;
	}
	return 0;
}

static const char INDEX_HTML[] =
"<!doctype html><html lang='en'><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>MG186 Mainline 6.12 GPU Hub</title><style>"
":root{--bg:#060c18;--card:#0e1a2e;--b:#1f3557;--acc:#38bdf8;--ok:#4ade80;--warn:#f59e0b;--red:#ef4444;--txt:#e2e8f0;--mut:#94a3b8}"
"*{box-sizing:border-box;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif}"
"body{margin:0;background:radial-gradient(circle at 20% 0%,#0f2442,var(--bg) 60%);color:var(--txt);padding:16px;min-height:100vh}"
".wrap{max-width:860px;margin:0 auto}"
".hdr{display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap;margin-bottom:16px}"
"h1{margin:0;font-size:1.3rem;letter-spacing:.4px;color:var(--acc)}"
".pill{background:#0b263d;border:1px solid var(--acc);color:var(--acc);padding:4px 10px;border-radius:999px;font-size:.82rem}"
".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(175px,1fr));gap:10px;margin-bottom:14px}"
".card{background:var(--card);border:1px solid var(--b);border-radius:14px;padding:12px 14px}"
".lbl{font-size:.74rem;color:var(--mut);text-transform:uppercase;letter-spacing:.7px}"
".val{font-size:1.25rem;font-weight:700;margin-top:4px}"
".sub{font-size:.78rem;color:var(--mut);margin-top:2px}"
".modes{display:grid;grid-template-columns:repeat(auto-fit,minmax(145px,1fr));gap:10px;margin-top:8px}"
"button{cursor:pointer;border:1px solid var(--b);background:#13233d;color:var(--txt);padding:12px 10px;border-radius:12px;font-weight:600;font-size:.9rem;transition:.15s}"
"button:hover{border-color:var(--acc);transform:translateY(-1px)}"
"button.active{background:linear-gradient(135deg,#0284c7,#0369a1);border-color:#7dd3fc;color:#fff}"
"button.danger{background:#3b1219;border-color:#7f1d1d;color:#fecaca}"
"button.danger:hover{background:#991b1b;border-color:#f87171}"
".row{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin-top:10px}"
"input[type=range]{flex:1;accent-color:var(--acc);min-width:180px;height:8px}"
"canvas{width:100%;max-height:360px;object-fit:contain;border-radius:10px;border:1px solid var(--b);background:#020617;margin-top:10px;display:none}"
"</style></head><body><div class='wrap'>"
"<div class='hdr'><h1>Vizio V505-G9 &bull; Mainline Linux 6.12 GPU Hub</h1><span class='pill' id='clk'>Connecting...</span></div>"
"<div class='grid'>"
"<div class='card'><div class='lbl'>Active Mode</div><div class='val' id='mname'>--</div><div class='sub' id='fps'>-- FPS</div></div>"
"<div class='card'><div class='lbl'>ARM Mali-450 MP4</div><div class='val' id='gpu'>--</div><div class='sub' id='irqs'>GP/PP IRQs</div></div>"
"<div class='card'><div class='lbl'>Memory &amp; CPU</div><div class='val' id='mem'>--</div><div class='sub' id='cpu'>4x Cortex-A53</div></div>"
"<div class='card'><div class='lbl'>Safety &amp; Uptime</div><div class='val' id='up'>--</div><div class='sub' id='wdt'>WDT pings: --</div></div>"
"</div>"
"<div class='card'><div class='lbl'>Display Mode</div><div class='modes' id='modes'>"
"<button data-m='0' onclick='setMode(0)'>Crystal Core 3D</button>"
"<button data-m='1' onclick='setMode(1)'>Exoplanet 3D</button>"
"<button data-m='2' onclick='setMode(2)'>12-Cube Lattice</button>"
"<button data-m='3' onclick='setMode(3)'>Night Clock (Dim)</button>"
"<button data-m='4' onclick='setMode(4)'>Telemetry HUD</button>"
"</div>"
"<div class='row'>"
"<button onclick='ctrl(\"slower\")'>Slower</button>"
"<button onclick='ctrl(\"pause\")' id='pbtn'>Pause / Resume</button>"
"<button onclick='ctrl(\"faster\")'>Faster</button>"
"<button onclick='ctrl(\"reset\")'>Reset Speed</button>"
"</div></div>"
"<div class='card' style='margin-top:12px'><div class='lbl'>Hardware LED Backlight PWM (0xf0029100)</div>"
"<div class='row'><input id='bl' type='range' min='25' max='1025' value='512' oninput='blPrev(this.value)' onchange='setBl(this.value)'>"
"<strong id='blv' style='min-width:96px;text-align:right'>--%</strong>"
"<button onclick='setBl(70)'>Night 7%</button><button onclick='setBl(512)'>50%</button><button onclick='setBl(1025)'>100%</button></div></div>"
"<div class='card' style='margin-top:12px'><div class='row' style='justify-content:space-between;margin-top:0'>"
"<div class='lbl'>Live TV Screen Capture &amp; Power</div>"
"<div class='row' style='margin-top:0'><button onclick='snap()'>Capture Live TV Frame</button>"
"<button class='danger' onclick='doReboot()'>Reboot to Stock Vizio</button></div></div>"
"<canvas id='cv'></canvas></div></div><script>"
"let drag=false;"
"async function poll(){try{const r=await fetch('/api/status');const s=await r.json();"
"document.getElementById('clk').textContent=s.clock+'  |  '+s.kernel;"
"document.getElementById('mname').textContent=s.mode_name;"
"document.getElementById('fps').textContent=(s.mode<3?s.fps.toFixed(1)+' FPS  |  ':'')+(s.paused?'Paused':'Speed '+s.speed.toFixed(1)+'x');"
"document.getElementById('gpu').textContent=s.renderer;"
"document.getElementById('irqs').textContent='GP '+s.mali_gp_irqs+' / PP '+s.mali_pp_irqs;"
"document.getElementById('mem').textContent=s.mem_used_mb+' / '+s.mem_total_mb+' MB';"
"document.getElementById('cpu').textContent='CPUs '+s.cpu_online+'  |  Load '+s.loadavg;"
"const u=Math.floor(s.uptime_s);document.getElementById('up').textContent=Math.floor(u/60)+'m '+(u%60)+'s';"
"document.getElementById('wdt').textContent='WDT pings: '+s.wdt_pings+' (eMMC isolated)';"
"if(!drag){document.getElementById('bl').value=s.backlight;document.getElementById('blv').textContent=s.backlight_pct+'% ('+s.backlight+')';}"
"document.querySelectorAll('#modes button').forEach(b=>b.classList.toggle('active',Number(b.dataset.m)===s.mode));"
"}catch(e){}}setInterval(poll,1500);poll();"
"function blPrev(v){drag=true;document.getElementById('blv').textContent=Math.round(v*100/1025)+'% ('+v+')';}"
"async function setBl(v){drag=false;await fetch('/api/backlight?duty='+v,{method:'POST'});setTimeout(poll,250);}"
"async function setMode(m){await fetch('/api/mode?m='+m,{method:'POST'});setTimeout(poll,250);}"
"async function ctrl(a){await fetch('/api/control?act='+a,{method:'POST'});setTimeout(poll,250);}"
"async function snap(){const r=await fetch('/api/snapshot.ppm?t='+Date.now());if(!r.ok)return;"
"const buf=new Uint8Array(await r.arrayBuffer());let i=0,tok=[];"
"while(tok.length<4&&i<buf.length){while(i<buf.length&&buf[i]<=32)i++;if(buf[i]===35){while(i<buf.length&&buf[i]!==10)i++;continue;}"
"let s='';while(i<buf.length&&buf[i]>32)s+=String.fromCharCode(buf[i++]);tok.push(s);}i++;"
"const w=parseInt(tok[1]),h=parseInt(tok[2]),cv=document.getElementById('cv');cv.width=w;cv.height=h;cv.style.display='block';"
"const ctx=cv.getContext('2d'),img=ctx.createImageData(w,h),d=img.data;"
"for(let p=0,q=0;p<w*h*3;p+=3,q+=4){d[q]=buf[i+p];d[q+1]=buf[i+p+1];d[q+2]=buf[i+p+2];d[q+3]=255;}ctx.putImageData(img,0,0);}"
"async function doReboot(){if(!confirm('Cleanly unmount USB and reboot back to Stock Vizio OS?'))return;"
"await fetch('/api/reboot',{method:'POST'});document.getElementById('clk').textContent='Rebooting to Stock Vizio...';}"
"</script></body></html>";

static void handle_client(int cfd)
{
	char req[2048];
	ssize_t n = recv(cfd, req, sizeof(req) - 1, 0);
	if (n <= 0)
		return;
	req[n] = '\0';

	char method[16] = { 0 }, target[512] = { 0 };
	if (sscanf(req, "%15s %511s", method, target) != 2) {
		send_http(cfd, 400, "Bad Request", "text/plain", "bad request\n", 12);
		return;
	}

	char *q = strchr(target, '?');
	if (q)
		*q++ = '\0';

	if (strcmp(target, "/") == 0 || strcmp(target, "/index.html") == 0) {
		send_http(cfd, 200, "OK", "text/html; charset=utf-8", INDEX_HTML, sizeof(INDEX_HTML) - 1);
		return;
	}

	if (strcmp(target, "/api/status") == 0) {
		FILE *f = fopen(M612_STATE_PATH, "rb");
		if (f) {
			char buf[4096];
			size_t r = fread(buf, 1, sizeof(buf), f);
			fclose(f);
			send_http(cfd, 200, "OK", "application/json", buf, r);
		} else {
			const char *fb = "{\"mode\":0,\"mode_name\":\"Starting...\",\"fps\":0,\"paused\":false,\"speed\":1,\"backlight\":512,\"backlight_pct\":50,\"uptime_s\":0,\"loadavg\":\"0\",\"cpu_online\":\"0-3\",\"kernel\":\"6.12\",\"renderer\":\"Mali450\",\"mem_used_mb\":0,\"mem_total_mb\":0,\"mali_gp_irqs\":0,\"mali_pp_irqs\":0,\"wdt_pings\":0,\"ip\":\"\",\"clock\":\"00:00:00\"}\n";
			send_http(cfd, 200, "OK", "application/json", fb, strlen(fb));
		}
		return;
	}

	if (strcmp(target, "/api/mode") == 0) {
		int m = 0;
		if (parse_int_param(q, "m", &m) && m >= 0 && m <= 4) {
			char cmd[32];
			snprintf(cmd, sizeof(cmd), "mode %d", m);
			write_cmd(cmd);
			send_http(cfd, 200, "OK", "application/json", "{\"ok\":true}\n", 12);
		} else {
			send_http(cfd, 400, "Bad Request", "application/json", "{\"ok\":false}\n", 13);
		}
		return;
	}

	if (strcmp(target, "/api/backlight") == 0) {
		int duty = 512;
		if (parse_int_param(q, "duty", &duty)) {
			if (duty < 25) duty = 25;
			if (duty > 1025) duty = 1025;
			char cmd[32];
			snprintf(cmd, sizeof(cmd), "bl %d", duty);
			write_cmd(cmd);
			/* Also apply directly so brightness responds even between frames */
			FILE *f = fopen(M612_BL_PATH, "w");
			if (f) {
				fprintf(f, "%d\n", duty);
				fclose(f);
			}
			send_http(cfd, 200, "OK", "application/json", "{\"ok\":true}\n", 12);
		} else {
			send_http(cfd, 400, "Bad Request", "application/json", "{\"ok\":false}\n", 13);
		}
		return;
	}

	if (strcmp(target, "/api/control") == 0) {
		char act[32] = { 0 };
		if (parse_str_param(q, "act", act, sizeof(act))) {
			if (strcmp(act, "pause") == 0) write_cmd("toggle_pause");
			else if (strcmp(act, "faster") == 0) write_cmd("faster");
			else if (strcmp(act, "slower") == 0) write_cmd("slower");
			else if (strcmp(act, "reset") == 0) write_cmd("speed 1.0");
			send_http(cfd, 200, "OK", "application/json", "{\"ok\":true}\n", 12);
		} else {
			send_http(cfd, 400, "Bad Request", "application/json", "{\"ok\":false}\n", 13);
		}
		return;
	}

	if (strcmp(target, "/api/snapshot.ppm") == 0) {
		unlink(M612_SNAP_PATH);
		write_cmd("snap " M612_SNAP_PATH);
		for (int i = 0; i < 40; ++i) {
			struct stat st;
			if (stat(M612_SNAP_PATH, &st) == 0 && st.st_size > 1024)
				break;
			usleep(50000);
		}
		FILE *f = fopen(M612_SNAP_PATH, "rb");
		if (!f) {
			send_http(cfd, 503, "Service Unavailable", "text/plain", "snapshot busy\n", 14);
			return;
		}
		fseek(f, 0, SEEK_END);
		long sz = ftell(f);
		fseek(f, 0, SEEK_SET);
		if (sz <= 0 || sz > 8 * 1024 * 1024) {
			fclose(f);
			send_http(cfd, 500, "Error", "text/plain", "bad snapshot\n", 13);
			return;
		}
		char *buf = malloc((size_t)sz);
		if (!buf) {
			fclose(f);
			send_http(cfd, 500, "Error", "text/plain", "oom\n", 4);
			return;
		}
		size_t r = fread(buf, 1, (size_t)sz, f);
		fclose(f);
		send_http(cfd, 200, "OK", "image/x-portable-pixmap", buf, r);
		free(buf);
		return;
	}

	if (strcmp(target, "/api/reboot") == 0) {
		FILE *f = fopen(M612_REBOOT_FLAG, "w");
		if (f) {
			fprintf(f, "web\n");
			fclose(f);
		}
		write_cmd("reboot");
		send_http(cfd, 200, "OK", "application/json", "{\"ok\":true,\"rebooting\":true}\n", 29);
		return;
	}

	send_http(cfd, 404, "Not Found", "text/plain", "not found\n", 10);
}

int main(int argc, char **argv)
{
	int port = 8080;
	if (argc >= 2)
		port = atoi(argv[1]);

	signal(SIGPIPE, SIG_IGN);
	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);

	int sfd = socket(AF_INET, SOCK_STREAM, 0);
	if (sfd < 0) {
		perror("socket");
		return 1;
	}
	int one = 1;
	setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)port);
	addr.sin_addr.s_addr = INADDR_ANY;

	if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
	    listen(sfd, 16) != 0) {
		perror("bind/listen");
		close(sfd);
		return 1;
	}

	fprintf(stderr, "[mainline-webd] listening on 0.0.0.0:%d\n", port);
	while (!g_stop) {
		int cfd = accept(sfd, NULL, NULL);
		if (cfd < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
		setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		handle_client(cfd);
		close(cfd);
	}
	close(sfd);
	return 0;
}
