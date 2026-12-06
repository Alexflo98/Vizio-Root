/* SPDX-License-Identifier: MIT
 * TV-local HTTP launcher for MG186 Owner Linux (127.0.0.1:8872 only).
 *
 * Designed for Vizio webview's native 1280x720 CSS viewport (scales cleanly to
 * 1080p with zero clipping). Runs --prepare synchronously before --commit so
 * any pre-jump issue (e.g., DMA order-10 == 0) is shown immediately on screen.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BIND_PORT 8872
#define USB_DIR   "/tmp/mnt/usb/sda1"
#define OS_DIR    "/tmp/mnt/usb/sda1/owner-os"
#define M612_DIR  "/tmp/mnt/usb/sda1/mainline-612"

static char g_token[128];
static char g_script[256] = "/vendor/3rd_rw/owner-ssh/owner-linux/launch-on-tv.sh";
static char g_mainline_script[256] = "/tmp/mnt/usb/sda1/mainline-612/launch-mainline-612.sh";

static const char INDEX_HTML[] =
"<!doctype html><html lang='en'><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>Owner Linux Dual-Boot — Bedroom TV</title><style>"
"*{box-sizing:border-box;margin:0;padding:0}"
"html,body{width:100vw;height:100vh;overflow:hidden;font-family:Arial,sans-serif;"
"background:radial-gradient(ellipse at 15% 10%,#1a2e4a 0%,#0d1524 58%,#080d17 100%);color:#f0f6fc;}"
".wrap{padding:3.4vh 3.8vw;height:100vh;display:flex;flex-direction:column;justify-content:space-between;}"
".hdr{display:flex;justify-content:space-between;align-items:center;}"
".eyebrow{font-size:1.05vw;letter-spacing:.18em;color:#7dd3fc;font-weight:700;text-transform:uppercase;}"
"h1{font-size:2.5vw;font-weight:700;margin-top:.4vh;letter-spacing:-0.01em;}"
".pill{background:#15253d;border:2px solid #263b59;border-radius:999px;padding:.9vh 1.5vw;"
"font-size:1.05vw;color:#94f0d5;font-weight:600;}"
".cards{display:flex;gap:1.3vw;margin-top:2vh;}"
".card{flex:1;background:rgba(20,32,52,0.92);border:2px solid #263852;border-radius:16px;padding:1.9vh 1.5vw;}"
".card h3{font-size:.95vw;letter-spacing:.1em;text-transform:uppercase;color:#9bafc4;margin-bottom:.8vh;}"
".val{font-size:1.85vw;font-weight:700;color:#f3f7fc;}"
".sub{font-size:1.02vw;color:#9bafc4;margin-top:.6vh;}"
".ok{color:#4ade80;}.warn{color:#f5c17d;}.bad{color:#f87171;}"
".actions{display:flex;gap:1vw;margin-top:2vh;}"
"button.btn{flex:1;padding:1.9vh 1.2vw;border-radius:15px;border:2px solid #293d5a;background:#142034;"
"color:#f0f6fc;font-size:1.3vw;font-weight:700;text-align:left;cursor:pointer;outline:none;}"
"button.btn span{display:block;font-size:.95vw;font-weight:400;color:#9bafc4;margin-top:.55vh;line-height:1.25;}"
"button.btn.primary{flex:1.35;border-color:#0284c7;background:linear-gradient(135deg,#0c3554 0%,#12373e 100%);}"
"button.btn.legacy{flex:1.15;border-color:#2d6a5c;background:linear-gradient(135deg,#13352f 0%,#14263d 100%);}"
"button.btn:focus,button.btn.focused{border-color:#7dd3fc;background:#1c3150;box-shadow:0 0 0 3px rgba(125,211,252,0.38);}"
"button.btn.primary:focus,button.btn.primary.focused{background:linear-gradient(135deg,#0369a1 0%,#0f766e 100%);}"
"button.btn.legacy:focus,button.btn.legacy.focused{background:linear-gradient(135deg,#1b5449 0%,#1a3a5c 100%);}"
".term{margin-top:1.8vh;flex:1;background:#0a111d;border:2px solid #22324a;border-radius:14px;"
"padding:1.6vh 1.4vw;font-family:monospace;font-size:1.08vw;line-height:1.42;"
"color:#cbd5e1;overflow:hidden;white-space:pre-wrap;}"
".ftr{display:flex;justify-content:space-between;font-size:1.05vw;color:#8fa6bf;padding-top:1.2vh;}"
".modal{position:fixed;inset:0;background:rgba(5,10,18,0.84);display:none;align-items:center;justify-content:center;}"
".modal.open{display:flex;}"
".mbox{width:58vw;background:#142034;border:3px solid #7dd3fc;border-radius:20px;padding:3.4vh 2.6vw;}"
".mbox h2{font-size:2vw;color:#7dd3fc;margin-bottom:1.4vh;}"
".mbox p{font-size:1.25vw;line-height:1.5;color:#dbe7f3;margin-bottom:2.6vh;}"
".mbtns{display:flex;gap:1.2vw;}"
"</style></head><body><div class='wrap'>"
"<div><div class='hdr'><div><div class='eyebrow'>BEDROOM TV • OWNER LINUX DUAL-BOOT</div>"
"<h1>Mainline 6.12 GPU OS &amp; Legacy 3.18</h1></div>"
"<div class='pill' id='pill'>Checking hardware...</div></div>"
"<div class='cards'>"
"<div class='card'><h3>Mainline 6.12 LTS GPU OS</h3><div class='val' id='m6_v'>...</div><div class='sub' id='m6_s'></div></div>"
"<div class='card'><h3>Legacy 3.18 Alpine OS</h3><div class='val' id='rfs_v'>...</div><div class='sub' id='rfs_s'></div></div>"
"<div class='card'><h3>Warm-Handoff RAM &amp; USB</h3><div class='val' id='dma_v'>...</div><div class='sub' id='dma_s'></div></div>"
"</div>"
"<div class='actions'>"
"<button class='btn primary' id='b_m612'>Launch Mainline 6.12 GPU OS<span>4x SMP • Mali-450 3D Hub • 5 GHz Wi-Fi • Web :8080</span></button>"
"<button class='btn legacy' id='b_launch'>Launch Legacy 3.18 OS<span>Original Alpine 3.18 USB OS (untouched fallback)</span></button>"
"<button class='btn' id='b_dry'>Dry-Run 6.12 Check<span>Verify OSD, FDT bind &amp; arm=0 without reboot</span></button>"
"<button class='btn' id='b_reclaim'>Reclaim Cache<span>Free contiguous DMA blocks</span></button>"
"<button class='btn' id='b_refresh'>Refresh<span>Re-scan USB &amp; RAM</span></button>"
"</div></div>"
"<div class='term' id='log'>Ready. Use LEFT / RIGHT arrows and OK on the Vizio remote.</div>"
"<div class='ftr'><div>ARROWS Select  •  OK Run  •  HOME Return to Bedroom Home</div>"
"<div>Zero eMMC writes  •  IR EXIT/BACK or Web :8080 returns to Stock Vizio</div></div>"
"</div>"
"<div class='modal' id='modal'><div class='mbox'><h2 id='m_title'>Boot Linux Now?</h2>"
"<p id='m_body'></p>"
"<div class='mbtns'><button class='btn' id='m_cancel'>Cancel<span>Stay on Bedroom Home</span></button>"
"<button class='btn primary' id='m_confirm'>Confirm &amp; Launch<span>Warm-boot now</span></button></div>"
"</div></div>"
"<script>"
"const tok=(location.hash||'').replace(/^#/,'');"
"const btns=['b_m612','b_launch','b_dry','b_reclaim','b_refresh'].map(id=>document.getElementById(id));"
"const mbtns=['m_cancel','m_confirm'].map(id=>document.getElementById(id));"
"let idx=0,midx=0,inModal=false,busy=false,pendingTarget='m612',apiToken=null;"
"async function goHome(){try{if(!apiToken){const d=await(await fetch('http://127.0.0.1:7346/app/get_auth_token')).json();apiToken=d.ITEM.VALUE;}"
"await fetch('http://127.0.0.1:7346/key_command/',{method:'PUT',headers:{AUTH:apiToken,'Content-Type':'application/json'},"
"body:JSON.stringify({KEYLIST:[{CODESET:4,CODE:15,ACTION:'KEYPRESS'}]})});}catch(e){setLog('Press HOME on your remote to return.');}}"
"function focusCur(){(inModal?mbtns:btns).forEach((b,i)=>{b.classList.toggle('focused',i===(inModal?midx:idx));if(i===(inModal?midx:idx))b.focus();});}"
"function setLog(t){document.getElementById('log').textContent=t;}"
"async function api(method,path){const r=await fetch(path,{method,headers:{'X-Owner-Token':tok}});return r.json();}"
"async function refresh(){try{const s=await api('GET','/api/status');"
"document.getElementById('pill').textContent='Stock 3.18.25 • Up '+Math.floor(s.uptime_s/60)+'m';"
"const mv=document.getElementById('m6_v');mv.textContent=s.mainline_ok?'READY (6.12 LTS)':'NOT STAGED';mv.className='val '+(s.mainline_ok?'ok':'warn');"
"document.getElementById('m6_s').textContent=s.mainline_ok?('Alpine 3.21 '+s.mainline_rfs_mb+' MB • Mali-450 + Wi-Fi'):'/usb/mainline-612/ missing';"
"const rv=document.getElementById('rfs_v');rv.textContent=s.zimage_ok?(s.rootfs_ok?(s.rootfs_mb+' MB ext4'):'Initramfs'):'NOT FOUND';rv.className='val '+(s.zimage_ok?'ok':'warn');"
"document.getElementById('rfs_s').textContent=s.zimage_ok?'/usb/owner-os/ (preserved)':'Plug in USB stick';"
"const dv=document.getElementById('dma_v');dv.textContent=s.usb_ok?(s.usb_free_mb+' MB USB free'):'NO USB';dv.className='val '+(s.usb_ok?'ok':'bad');"
"document.getElementById('dma_s').textContent=(s.dma_order10>0?(s.dma_order10+' DMA10 blocks'):'Scatter-Gather OK')+' • Zero eMMC writes';"
"}catch(e){setLog('Status error: '+e);}}"
"function openModal(target){pendingTarget=target;inModal=true;midx=0;"
"if(target==='m612'){document.getElementById('m_title').textContent='Boot Mainline Linux 6.12 GPU OS?';"
"document.getElementById('m_body').textContent='Warm-boots 4-core Mainline 6.12 LTS + Alpine 3.21 + ARM Mali-450 5-Mode GPU Hub (3D scenes, Hardware-Dimmed Night Clock, Telemetry HUD, 5 GHz Wi-Fi, Web Remote :8080). Internal eMMC is strictly isolated (CONFIG_MMC=n). Press EXIT/BACK on the Vizio remote or tap Reboot on :8080 to return to Stock Vizio anytime.';}"
"else{document.getElementById('m_title').textContent='Boot Legacy 3.18 Owner Linux?';"
"document.getElementById('m_body').textContent='Warm-boots the original 3.18 Alpine USB Live OS in ~4 seconds. Nothing is written to internal TV flash; press F10 or reboot-stock (or wait 45s WDT) to return.';}"
"document.getElementById('modal').classList.add('open');focusCur();}"
"async function runAction(which){if(busy)return;busy=true;"
"try{if(which==='refresh'){setLog('Refreshing hardware status...');await refresh();setLog('Status refreshed.');}"
"else if(which==='reclaim'){setLog('Dropping caches...');const r=await api('POST','/api/reclaim');await refresh();setLog(r.output||'Cache reclaimed.');}"
"else if(which==='dry'){setLog('Running safe Mainline 6.12 arm=0 dry-run (alloc + OSD probe + FDT bind + arm=0)...');const r=await api('POST','/api/dryrun-mainline');await refresh();setLog((r.ok?'[PASS]\\n':'[FAIL]\\n')+(r.output||''));}"
"else if(which==='m612'){setLog('Preparing Mainline 6.12 LTS GPU OS warm handoff...');const r=await api('POST','/api/launch-mainline');await refresh();setLog((r.ok?'[JUMPING TO MAINLINE 6.12 GPU OS]\\n':'[LAUNCH BLOCKED]\\n')+(r.output||''));}"
"else if(which==='launch'){setLog('Preparing Legacy 3.18 warm handoff...');const r=await api('POST','/api/launch');await refresh();setLog((r.ok?'[JUMPING TO LEGACY 3.18 OS]\\n':'[LAUNCH BLOCKED]\\n')+(r.output||''));}}"
"catch(e){setLog('Request error: '+e);}finally{busy=false;}}"
"btns[0].onclick=()=>openModal('m612');btns[1].onclick=()=>openModal('launch');"
"btns[2].onclick=()=>runAction('dry');btns[3].onclick=()=>runAction('reclaim');btns[4].onclick=()=>runAction('refresh');"
"mbtns[0].onclick=()=>{inModal=false;document.getElementById('modal').classList.remove('open');focusCur();};"
"mbtns[1].onclick=()=>{inModal=false;document.getElementById('modal').classList.remove('open');focusCur();runAction(pendingTarget);};"
"document.addEventListener('keydown',e=>{const k=e.keyCode;"
"if(k===37||k===38){e.preventDefault();if(inModal)midx=(midx+1)%2;else idx=(idx+btns.length-1)%btns.length;focusCur();}"
"else if(k===39||k===40){e.preventDefault();if(inModal)midx=(midx+1)%2;else idx=(idx+1)%btns.length;focusCur();}"
"else if(k===13){e.preventDefault();if(!e.repeat)(inModal?mbtns[midx]:btns[idx]).click();}"
"else if(k===27||k===8||k===461||k===10009){e.preventDefault();if(!e.repeat){if(inModal)mbtns[0].click();else goHome();}}},true);"
"(async()=>{try{const d=await(await fetch('http://127.0.0.1:7346/app/get_auth_token')).json();apiToken=d.ITEM.VALUE;"
"await fetch('http://127.0.0.1:7346/app/key/register',{method:'PUT',headers:{AUTH:apiToken,'Content-Type':'application/json'},body:JSON.stringify({KEYLIST:[]})});}catch(e){}"
"focusCur();refresh();})();"
"</script></body></html>";

static void write_all(int fd, const char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) break;
        p += w;
        n -= (size_t)w;
    }
}

static void send_resp(int fd, const char *status, const char *ctype, const char *body)
{
    char hdr[512];
    size_t blen = strlen(body);
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        status, ctype, blen);
    write_all(fd, hdr, (size_t)hlen);
    write_all(fd, body, blen);
}

static int read_dma_order10(void)
{
    FILE *fp = fopen("/proc/buddyinfo", "r");
    char line[512];
    int val = 0;
    if (!fp) return 0;
    while (fgets(line, sizeof(line), fp)) {
        char *p = strstr(line, "DMA");
        if (!p) continue;
        p += 3;
        for (int i = 0; i <= 10; ++i) {
            while (*p && isspace((unsigned char)*p)) ++p;
            char *end = NULL;
            long v = strtol(p, &end, 10);
            if (end == p) break;
            if (i == 10) val = (int)v;
            p = end;
        }
        break;
    }
    fclose(fp);
    return val;
}

static long read_uptime_s(void)
{
    FILE *fp = fopen("/proc/uptime", "r");
    double up = 0;
    if (!fp) return 0;
    if (fscanf(fp, "%lf", &up) != 1) up = 0;
    fclose(fp);
    return (long)up;
}

static void json_escape(const char *src, char *dst, size_t dsz)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 6 < dsz; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') { dst[j++] = '\\'; dst[j++] = (char)c; }
        else if (c == '\n') { dst[j++] = '\\'; dst[j++] = 'n'; }
        else if (c == '\r') { /* skip */ }
        else if (c >= 0x20 && c <= 0x7e) { dst[j++] = (char)c; }
        else { dst[j++] = ' '; }
    }
    dst[j] = '\0';
}

static int run_cmd_capture(const char *const argv[], char *out, size_t out_sz)
{
    int fds[2];
    pid_t pid;
    int status = 0;
    size_t got = 0;
    if (pipe(fds) != 0) return -1;
    pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[1]);
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(fds[1]);
    while (got + 1 < out_sz) {
        ssize_t n = read(fds[0], out + got, out_sz - 1 - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    out[got] = '\0';
    close(fds[0]);
    if (waitpid(pid, &status, 0) < 0) return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : 1;
}

static bool check_token(const char *req)
{
    const char *p = req;
    size_t tlen = strlen(g_token);
    if (tlen < 16) return false;
    while ((p = strstr(p, "\r\n")) != NULL) {
        p += 2;
        if (strncasecmp(p, "X-Owner-Token:", 14) == 0) {
            const char *v = p + 14;
            while (*v == ' ' || *v == '\t') ++v;
            const char *e = strstr(v, "\r\n");
            size_t len = e ? (size_t)(e - v) : strlen(v);
            return len == tlen && memcmp(v, g_token, tlen) == 0;
        }
    }
    return false;
}

static void handle_client(int cfd)
{
    char req[4096];
    ssize_t n = read(cfd, req, sizeof(req) - 1);
    if (n <= 0) return;
    req[n] = '\0';

    char method[16] = {0}, path[128] = {0};
    if (sscanf(req, "%15s %127s", method, path) != 2) {
        send_resp(cfd, "400 Bad Request", "text/plain", "bad request");
        return;
    }

    if (strcmp(method, "GET") == 0 && (strcmp(path, "/") == 0 || strncmp(path, "/?", 2) == 0)) {
        send_resp(cfd, "200 OK", "text/html; charset=utf-8", INDEX_HTML);
        return;
    }

    if (strncmp(path, "/api/", 5) == 0) {
        if (!check_token(req)) {
            send_resp(cfd, "403 Forbidden", "application/json", "{\"error\":\"unauthorized\"}");
            return;
        }
        if (strcmp(method, "GET") == 0 && strcmp(path, "/api/status") == 0) {
            struct stat st;
            struct statvfs vfs;
            int usb_ok = (stat(USB_DIR "/MG186.ID", &st) == 0 || stat(M612_DIR "/zImage-mainline-6.12", &st) == 0);
            int zimg_ok = (stat(OS_DIR "/zImage-owner-interactive", &st) == 0);
            int rfs_ok = (stat(OS_DIR "/rootfs.ext4", &st) == 0);
            long rfs_mb = rfs_ok ? (long)(st.st_size / (1024 * 1024)) : 0;
            int m6_ok = (stat(M612_DIR "/zImage-mainline-6.12", &st) == 0 &&
                         stat(M612_DIR "/mg186-mainline.dtb", &st) == 0 &&
                         stat(M612_DIR "/mainline-bind", &st) == 0 &&
                         stat(g_mainline_script, &st) == 0);
            long m6_rfs_mb = (stat(M612_DIR "/rootfs.ext4", &st) == 0)
                ? (long)(st.st_size / (1024 * 1024)) : 0;
            long free_mb = (usb_ok && statvfs(USB_DIR, &vfs) == 0)
                ? (long)((unsigned long long)vfs.f_bavail * vfs.f_frsize / (1024ULL * 1024ULL)) : 0;
            char body[640];
            snprintf(body, sizeof(body),
                "{\"uptime_s\":%ld,\"dma_order10\":%d,\"usb_ok\":%s,"
                "\"zimage_ok\":%s,\"rootfs_ok\":%s,\"rootfs_mb\":%ld,"
                "\"mainline_ok\":%s,\"mainline_rfs_mb\":%ld,\"usb_free_mb\":%ld}",
                read_uptime_s(), read_dma_order10(),
                usb_ok ? "true" : "false", zimg_ok ? "true" : "false",
                rfs_ok ? "true" : "false", rfs_mb,
                m6_ok ? "true" : "false", m6_rfs_mb, free_mb);
            send_resp(cfd, "200 OK", "application/json", body);
            return;
        }
        if (strcmp(method, "POST") == 0 && strcmp(path, "/api/reclaim") == 0) {
            sync();
            int fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
            if (fd >= 0) {
                ssize_t w = write(fd, "3\n", 2);
                (void)w;
                close(fd);
            }
            struct timespec ts = { 0, 500000000L };
            nanosleep(&ts, NULL);
            int d10 = read_dma_order10();
            char body[256];
            snprintf(body, sizeof(body),
                "{\"ok\":true,\"dma_order10\":%d,\"output\":\"Dropped page caches. DMA order-10 free=%d.\"}",
                d10, d10);
            send_resp(cfd, "200 OK", "application/json", body);
            return;
        }
        if (strcmp(method, "POST") == 0 &&
            (strcmp(path, "/api/dryrun") == 0 || strcmp(path, "/api/dryrun-mainline") == 0)) {
            const char *sc = (strcmp(path, "/api/dryrun-mainline") == 0) ? g_mainline_script : g_script;
            char raw[4096] = {0}, esc[8192] = {0}, body[8600];
            const char *argv[] = { "/bin/sh", sc, "--dry-run", NULL };
            int rc = run_cmd_capture(argv, raw, sizeof(raw));
            json_escape(raw, esc, sizeof(esc));
            snprintf(body, sizeof(body), "{\"ok\":%s,\"output\":\"%s\"}",
                     rc == 0 ? "true" : "false", esc);
            send_resp(cfd, "200 OK", "application/json", body);
            return;
        }
        if (strcmp(method, "POST") == 0 &&
            (strcmp(path, "/api/launch") == 0 || strcmp(path, "/api/launch-mainline") == 0)) {
            const char *sc = (strcmp(path, "/api/launch-mainline") == 0) ? g_mainline_script : g_script;
            char raw[4096] = {0}, esc[8192] = {0}, body[8600];
            const char *prep_argv[] = { "/bin/sh", sc, "--prepare", NULL };
            int rc = run_cmd_capture(prep_argv, raw, sizeof(raw));
            json_escape(raw, esc, sizeof(esc));
            if (rc != 0) {
                snprintf(body, sizeof(body), "{\"ok\":false,\"output\":\"%s\"}", esc);
                send_resp(cfd, "200 OK", "application/json", body);
                return;
            }
            snprintf(body, sizeof(body),
                "{\"ok\":true,\"output\":\"%s\\nCommitting arm=1 warm handoff now...\"}", esc);
            send_resp(cfd, "200 OK", "application/json", body);
            /* Double-fork so the --commit worker detaches cleanly without zombies
             * while keeping SIGCHLD=SIG_DFL so waitpid() in run_cmd_capture works. */
            pid_t pid = fork();
            if (pid == 0) {
                pid_t gpid = fork();
                if (gpid == 0) {
                    struct timespec ts = { 0, 350000000L };
                    setsid();
                    nanosleep(&ts, NULL);
                    execl("/bin/sh", "sh", sc, "--commit", (char *)NULL);
                    _exit(127);
                }
                _exit(0);
            } else if (pid > 0) {
                int st = 0;
                (void)waitpid(pid, &st, 0);
            }
            return;
        }
    }

    send_resp(cfd, "404 Not Found", "text/plain", "not found");
}

int main(int argc, char **argv)
{
    const char *tok_path = "/vendor/3rd_rw/owner-ssh/owner-linux/token";
    for (int i = 1; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "--token-file") == 0) tok_path = argv[i + 1];
        else if (strcmp(argv[i], "--script") == 0)
            snprintf(g_script, sizeof(g_script), "%s", argv[i + 1]);
        else if (strcmp(argv[i], "--mainline-script") == 0)
            snprintf(g_mainline_script, sizeof(g_mainline_script), "%s", argv[i + 1]);
    }
    FILE *fp = fopen(tok_path, "r");
    if (!fp || !fgets(g_token, sizeof(g_token), fp)) {
        fprintf(stderr, "owner-bootd: cannot read token file %s\n", tok_path);
        return 1;
    }
    fclose(fp);
    g_token[strcspn(g_token, "\r\n")] = '\0';

    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_DFL);

    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) return 1;
    int one = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    addr.sin_port = htons(BIND_PORT);
    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(sfd, 16) != 0) {
        perror("owner-bootd bind/listen");
        return 1;
    }

    for (;;) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        /* Bound idle browser preconnect sockets so accept() loop can never stall. */
        struct timeval rtv = { 2, 0 }, stv = { 5, 0 };
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof(stv));
        handle_client(cfd);
        close(cfd);
    }
    return 0;
}
