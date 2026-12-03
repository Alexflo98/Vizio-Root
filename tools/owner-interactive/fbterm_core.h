/* SPDX-License-Identifier: MIT
 * Portable core for the MG186 owner-kernel 1080p framebuffer terminal:
 *  - 110x29 overscan-safe terminal grid (16x32 cells, 44px top & 80px side safe margins)
 *  - ANSI/VT100 escape parser (cursor, clear, colors, scrolling)
 *  - Multi-plane ARGB8888 renderer (mirrors cleanly across fb0..fb2)
 *  - Linux evdev US-QWERTY keycode translator (Shift/Ctrl/Alt/arrows/F2/F10)
 *  - Safety-first watchdog keepalive state machine (unattended never feeds!)
 */
#ifndef OWNER_FBTERM_CORE_H
#define OWNER_FBTERM_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FB_WIDTH       1920
#define FB_HEIGHT      1080
#define FB_STRIDE_PX   1920
#define FB_PIXELS      (FB_WIDTH * FB_HEIGHT)
#define FB_BYTES       (FB_PIXELS * 4U)

#define CELL_W         16
#define CELL_H         32
#define SAFE_TOP       44    /* ~4.1% top overscan clearance for 1080p TV panels */
#define BAR_HEIGHT     44
#define PAD_X          80    /* ~4.2% left/right overscan clearance */
#define PAD_Y          (SAFE_TOP + BAR_HEIGHT + 12)  /* 100px */
#define TERM_COLS      110   /* (1920 - 160) / 16 = 110 */
#define TERM_ROWS      29    /* 100 + 29*32 = 1028 -> 52px (4.8%) bottom safe margin */

#define COLOR_BG       0xff0f1722U
#define COLOR_FG       0xffe6eef8U
#define COLOR_BAR_BG   0xff1b2b42U
#define COLOR_BAR_FG   0xfff2f7ffU
#define COLOR_BAR_ACC  0xff38bdf8U
#define COLOR_CURSOR   0xff38bdf8U

/* Watchdog keepalive safety bounds (seconds). */
#define WDT_PERIOD_S          45
#define WDT_PING_INTERVAL_S   15
#define WDT_IDLE_LIMIT_S      120

enum owner_key_action {
    OWNER_ACT_NONE = 0,
    OWNER_ACT_BYTES,
    OWNER_ACT_REBOOT_STOCK,
    OWNER_ACT_DUMP_LOG,
};

struct owner_cell {
    char ch;
    uint32_t fg;
    uint32_t bg;
};

struct owner_term {
    struct owner_cell cells[TERM_ROWS][TERM_COLS];
    int row;
    int col;
    uint32_t cur_fg;
    uint32_t cur_bg;
    bool cursor_visible;
    bool dirty_all;
    uint8_t row_dirty[TERM_ROWS];

    /* ANSI CSI parser state */
    int esc_state; /* 0=normal, 1=ESC, 2=CSI */
    int csi_params[8];
    int csi_count;
    bool csi_has_digit;
    bool csi_private;
};

struct owner_kbd_state {
    bool shift_l, shift_r;
    bool ctrl_l, ctrl_r;
    bool alt_l, alt_r;
    bool caps_lock;
};

struct owner_wdt_policy {
    bool interactive_active;
    int64_t boot_time_s;
    int64_t last_input_s;
    int64_t last_ping_s;
    unsigned int pings_sent;
};

void owner_term_init(struct owner_term *t);
void owner_term_feed(struct owner_term *t, const char *data, size_t len);
void owner_term_render(struct owner_term *t,
                       uint32_t *const *planes, size_t plane_count,
                       const char *status_bar);

void owner_kbd_init(struct owner_kbd_state *k);
enum owner_key_action owner_kbd_translate(struct owner_kbd_state *k,
                                          uint16_t code, int32_t value,
                                          char *out_buf, size_t *out_len);

void owner_wdt_init(struct owner_wdt_policy *w, int64_t now_s);
bool owner_wdt_on_input(struct owner_wdt_policy *w, int64_t now_s);
bool owner_wdt_tick(struct owner_wdt_policy *w, int64_t now_s);
int owner_wdt_remaining_s(const struct owner_wdt_policy *w, int64_t now_s);

#endif
