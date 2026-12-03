/* SPDX-License-Identifier: MIT
 * Portable core implementation for the MG186 owner-kernel 1080p terminal.
 */
#include "fbterm_core.h"
#include "font8x16.h"

#include <string.h>

static const uint32_t ansi_colors[8] = {
    0xff0f1722U, /* 0 black */
    0xfff87171U, /* 1 red */
    0xff4ade80U, /* 2 green */
    0xfffacc15U, /* 3 yellow */
    0xff60a5faU, /* 4 blue */
    0xffc084fcU, /* 5 magenta */
    0xff22d3eeU, /* 6 cyan */
    0xffe6eef8U, /* 7 white */
};

static const uint32_t ansi_bright[8] = {
    0xff475569U, /* 0 bright black */
    0xfffca5a5U, /* 1 bright red */
    0xff86efacU, /* 2 bright green */
    0xfffef08aU, /* 3 bright yellow */
    0xff93c5fdU, /* 4 bright blue */
    0xffd8b4feU, /* 5 bright magenta */
    0xff67e8f9U, /* 6 bright cyan */
    0xffffffffU, /* 7 bright white */
};

static void clear_row(struct owner_term *t, int r)
{
    int c;
    for (c = 0; c < TERM_COLS; ++c) {
        t->cells[r][c].ch = ' ';
        t->cells[r][c].fg = t->cur_fg;
        t->cells[r][c].bg = t->cur_bg;
    }
    t->row_dirty[r] = 1;
}

static void scroll_up(struct owner_term *t)
{
    int r;
    for (r = 0; r < TERM_ROWS - 1; ++r) {
        memcpy(t->cells[r], t->cells[r + 1], sizeof(t->cells[r]));
        t->row_dirty[r] = 1;
    }
    clear_row(t, TERM_ROWS - 1);
}

void owner_term_init(struct owner_term *t)
{
    int r;
    memset(t, 0, sizeof(*t));
    t->cur_fg = COLOR_FG;
    t->cur_bg = COLOR_BG;
    t->cursor_visible = true;
    t->dirty_all = true;
    for (r = 0; r < TERM_ROWS; ++r)
        clear_row(t, r);
}

static void clamp_cursor(struct owner_term *t)
{
    if (t->row < 0) t->row = 0;
    if (t->row >= TERM_ROWS) t->row = TERM_ROWS - 1;
    if (t->col < 0) t->col = 0;
    if (t->col >= TERM_COLS) t->col = TERM_COLS - 1;
}

static void apply_sgr(struct owner_term *t)
{
    int i;
    if (t->csi_count == 0) {
        t->cur_fg = COLOR_FG;
        t->cur_bg = COLOR_BG;
        return;
    }
    for (i = 0; i < t->csi_count; ++i) {
        int p = t->csi_params[i];
        if (p == 0) {
            t->cur_fg = COLOR_FG;
            t->cur_bg = COLOR_BG;
        } else if (p >= 30 && p <= 37) {
            t->cur_fg = ansi_colors[p - 30];
        } else if (p == 39) {
            t->cur_fg = COLOR_FG;
        } else if (p >= 40 && p <= 47) {
            t->cur_bg = ansi_colors[p - 40];
        } else if (p == 49) {
            t->cur_bg = COLOR_BG;
        } else if (p >= 90 && p <= 97) {
            t->cur_fg = ansi_bright[p - 90];
        }
    }
}

static void handle_csi(struct owner_term *t, char cmd)
{
    int p0 = (t->csi_count >= 1) ? t->csi_params[0] : 0;
    int p1 = (t->csi_count >= 2) ? t->csi_params[1] : 0;
    int r, c;

    if (t->csi_private) {
        if (p0 == 25 && (cmd == 'h' || cmd == 'l'))
            t->cursor_visible = (cmd == 'h');
        return;
    }

    switch (cmd) {
    case 'H':
    case 'f':
        t->row = (p0 > 0 ? p0 - 1 : 0);
        t->col = (p1 > 0 ? p1 - 1 : 0);
        clamp_cursor(t);
        break;
    case 'A':
        t->row -= (p0 > 0 ? p0 : 1);
        clamp_cursor(t);
        break;
    case 'B':
        t->row += (p0 > 0 ? p0 : 1);
        clamp_cursor(t);
        break;
    case 'C':
        t->col += (p0 > 0 ? p0 : 1);
        clamp_cursor(t);
        break;
    case 'D':
        t->col -= (p0 > 0 ? p0 : 1);
        clamp_cursor(t);
        break;
    case 'J':
        if (p0 == 2 || p0 == 3) {
            for (r = 0; r < TERM_ROWS; ++r)
                clear_row(t, r);
            if (p0 == 2) {
                t->row = 0;
                t->col = 0;
            }
        } else if (p0 == 0) {
            for (c = t->col; c < TERM_COLS; ++c) {
                t->cells[t->row][c].ch = ' ';
                t->cells[t->row][c].fg = t->cur_fg;
                t->cells[t->row][c].bg = t->cur_bg;
            }
            t->row_dirty[t->row] = 1;
            for (r = t->row + 1; r < TERM_ROWS; ++r)
                clear_row(t, r);
        }
        break;
    case 'K':
        if (p0 == 0) {
            for (c = t->col; c < TERM_COLS; ++c) {
                t->cells[t->row][c].ch = ' ';
                t->cells[t->row][c].fg = t->cur_fg;
                t->cells[t->row][c].bg = t->cur_bg;
            }
            t->row_dirty[t->row] = 1;
        } else if (p0 == 2) {
            clear_row(t, t->row);
        }
        break;
    case 'm':
        apply_sgr(t);
        break;
    default:
        break;
    }
}

static void put_char(struct owner_term *t, unsigned char ch)
{
    int old_row = t->row;

    if (t->esc_state == 1) {
        if (ch == '[') {
            t->esc_state = 2;
            memset(t->csi_params, 0, sizeof(t->csi_params));
            t->csi_count = 0;
            t->csi_has_digit = false;
            t->csi_private = false;
        } else {
            t->esc_state = 0;
        }
        return;
    }

    if (t->esc_state == 2) {
        if (ch == '?') {
            t->csi_private = true;
            return;
        }
        if (ch >= '0' && ch <= '9') {
            if (!t->csi_has_digit) {
                if (t->csi_count < 8)
                    t->csi_params[t->csi_count] = 0;
                t->csi_has_digit = true;
            }
            if (t->csi_count < 8) {
                int v = t->csi_params[t->csi_count] * 10 + (ch - '0');
                t->csi_params[t->csi_count] = (v > 9999) ? 9999 : v;
            }
            return;
        }
        if (ch == ';') {
            if (t->csi_count < 8)
                t->csi_count++;
            t->csi_has_digit = false;
            return;
        }
        if (t->csi_has_digit && t->csi_count < 8)
            t->csi_count++;
        t->esc_state = 0;
        t->row_dirty[old_row] = 1;
        handle_csi(t, (char)ch);
        t->row_dirty[t->row] = 1;
        return;
    }

    if (ch == 0x1b) {
        t->esc_state = 1;
        return;
    }
    if (ch == '\r') {
        t->row_dirty[t->row] = 1;
        t->col = 0;
        return;
    }
    if (ch == '\n') {
        t->row_dirty[t->row] = 1;
        if (t->row + 1 >= TERM_ROWS)
            scroll_up(t);
        else
            t->row++;
        t->row_dirty[t->row] = 1;
        return;
    }
    if (ch == '\b' || ch == 0x7f) {
        if (t->col > 0)
            t->col--;
        t->row_dirty[t->row] = 1;
        return;
    }
    if (ch == '\t') {
        int next = (t->col + 8) & ~7;
        if (next >= TERM_COLS) next = TERM_COLS - 1;
        while (t->col < next) {
            t->cells[t->row][t->col].ch = ' ';
            t->cells[t->row][t->col].fg = t->cur_fg;
            t->cells[t->row][t->col].bg = t->cur_bg;
            t->col++;
        }
        t->row_dirty[t->row] = 1;
        return;
    }
    if (ch < 0x20 || ch > 0x7e)
        return;

    if (t->col >= TERM_COLS) {
        t->col = 0;
        if (t->row + 1 >= TERM_ROWS)
            scroll_up(t);
        else
            t->row++;
    }
    t->cells[t->row][t->col].ch = (char)ch;
    t->cells[t->row][t->col].fg = t->cur_fg;
    t->cells[t->row][t->col].bg = t->cur_bg;
    t->row_dirty[t->row] = 1;
    t->col++;
}

void owner_term_feed(struct owner_term *t, const char *data, size_t len)
{
    size_t i;
    for (i = 0; i < len; ++i)
        put_char(t, (unsigned char)data[i]);
}

static void draw_glyph_2x(uint32_t *fb, int px, int py, char ch,
                          uint32_t fg, uint32_t bg, bool underline)
{
    const uint8_t *glyph;
    int gy, gx, dy, dx;
    if (ch < 0x20 || ch > 0x7e)
        ch = ' ';
    glyph = owner_font8x8[(unsigned char)ch - 0x20];

    /* 8x8 -> 16x32 (2px wide, 4px tall per font row -> crisp 16x32 terminal cell). */
    for (gy = 0; gy < 8; ++gy) {
        uint8_t bits = glyph[gy];
        int base_y = py + gy * 4;
        for (dy = 0; dy < 4; ++dy) {
            uint32_t *dst = fb + (base_y + dy) * FB_STRIDE_PX + px;
            bool is_ul = underline && (gy == 7 && dy >= 2);
            for (gx = 0; gx < 8; ++gx) {
                uint32_t color = (is_ul || ((bits >> (7 - gx)) & 1)) ? fg : bg;
                for (dx = 0; dx < 2; ++dx)
                    dst[gx * 2 + dx] = color;
            }
        }
    }
}

static void draw_bar_glyph(uint32_t *fb, int px, int py, char ch,
                           uint32_t fg, uint32_t bg)
{
    const uint8_t *glyph;
    int gy, gx, dy, dx;
    if (ch < 0x20 || ch > 0x7e)
        ch = ' ';
    glyph = owner_font8x8[(unsigned char)ch - 0x20];

    /* 8x8 -> 16x24 for the 44px top status bar. */
    for (gy = 0; gy < 8; ++gy) {
        uint8_t bits = glyph[gy];
        int base_y = py + gy * 3;
        for (dy = 0; dy < 3; ++dy) {
            uint32_t *dst = fb + (base_y + dy) * FB_STRIDE_PX + px;
            for (gx = 0; gx < 8; ++gx) {
                uint32_t color = ((bits >> (7 - gx)) & 1) ? fg : bg;
                for (dx = 0; dx < 2; ++dx)
                    dst[gx * 2 + dx] = color;
            }
        }
    }
}

static void fill_rect(uint32_t *fb, int x, int y, int w, int h, uint32_t color)
{
    int iy, ix;
    for (iy = y; iy < y + h; ++iy) {
        uint32_t *row = fb + iy * FB_STRIDE_PX + x;
        for (ix = 0; ix < w; ++ix)
            row[ix] = color;
    }
}

void owner_term_render(struct owner_term *t,
                       uint32_t *const *planes, size_t plane_count,
                       const char *status_bar)
{
    size_t p;
    int r, c;

    for (p = 0; p < plane_count; ++p) {
        uint32_t *fb = planes[p];
        if (!fb)
            continue;

        if (t->dirty_all)
            fill_rect(fb, 0, 0, FB_WIDTH, FB_HEIGHT, COLOR_BG);

        /* Always refresh the overscan-safe top status bar (44px tall at y=SAFE_TOP). */
        fill_rect(fb, PAD_X - 16, SAFE_TOP, FB_WIDTH - 2 * (PAD_X - 16), BAR_HEIGHT - 2, COLOR_BAR_BG);
        fill_rect(fb, PAD_X - 16, SAFE_TOP + BAR_HEIGHT - 2, FB_WIDTH - 2 * (PAD_X - 16), 2, COLOR_BAR_ACC);
        if (status_bar) {
            size_t len = strlen(status_bar);
            size_t max_chars = (FB_WIDTH - 2 * PAD_X) / CELL_W;
            size_t i;
            if (len > max_chars)
                len = max_chars;
            for (i = 0; i < len; ++i)
                draw_bar_glyph(fb, PAD_X + (int)i * CELL_W, SAFE_TOP + 10,
                               status_bar[i], COLOR_BAR_FG, COLOR_BAR_BG);
        }

        for (r = 0; r < TERM_ROWS; ++r) {
            int py;
            if (!t->dirty_all && !t->row_dirty[r])
                continue;
            py = PAD_Y + r * CELL_H;
            for (c = 0; c < TERM_COLS; ++c) {
                bool is_cur = t->cursor_visible && (r == t->row) && (c == t->col);
                uint32_t fg = is_cur ? COLOR_BG : t->cells[r][c].fg;
                uint32_t bg = is_cur ? COLOR_CURSOR : t->cells[r][c].bg;
                draw_glyph_2x(fb, PAD_X + c * CELL_W, py,
                              t->cells[r][c].ch, fg, bg, false);
            }
        }
    }

    t->dirty_all = false;
    memset(t->row_dirty, 0, sizeof(t->row_dirty));
}

/* Linux input-event-codes.h keycode constants (kept self-contained for host tests). */
enum {
    K_ESC = 1, K_1 = 2, K_2 = 3, K_3 = 4, K_4 = 5, K_5 = 6, K_6 = 7,
    K_7 = 8, K_8 = 9, K_9 = 10, K_0 = 11, K_MINUS = 12, K_EQUAL = 13,
    K_BACKSPACE = 14, K_TAB = 15,
    K_Q = 16, K_W = 17, K_E = 18, K_R = 19, K_T = 20, K_Y = 21, K_U = 22,
    K_I = 23, K_O = 24, K_P = 25, K_LBRACE = 26, K_RBRACE = 27, K_ENTER = 28,
    K_LCTRL = 29,
    K_A = 30, K_S = 31, K_D = 32, K_F = 33, K_G = 34, K_H = 35, K_J = 36,
    K_K = 37, K_L = 38, K_SEMI = 39, K_APOS = 40, K_GRAVE = 41, K_LSHIFT = 42,
    K_BSLASH = 43,
    K_Z = 44, K_X = 45, K_C = 46, K_V = 47, K_B = 48, K_N = 49, K_M = 50,
    K_COMMA = 51, K_DOT = 52, K_SLASH = 53, K_RSHIFT = 54,
    K_LALT = 56, K_SPACE = 57, K_CAPSLOCK = 58,
    K_F2 = 60, K_F10 = 68,
    K_KPENTER = 96, K_RCTRL = 97, K_RALT = 100,
    K_HOME = 102, K_UP = 103, K_PGUP = 104, K_LEFT = 105, K_RIGHT = 106,
    K_END = 107, K_DOWN = 108, K_PGDN = 109, K_DELETE = 111
};

void owner_kbd_init(struct owner_kbd_state *k)
{
    memset(k, 0, sizeof(*k));
}

static char lookup_char(uint16_t code, bool shift, bool caps)
{
    static const char row1_lo[] = "1234567890-=";
    static const char row1_hi[] = "!@#$%^&*()_+";
    static const char row2_lo[] = "qwertyuiop[]";
    static const char row2_hi[] = "QWERTYUIOP{}";
    static const char row3_lo[] = "asdfghjkl;'`";
    static const char row3_hi[] = "ASDFGHJKL:\"~";
    static const char row4_lo[] = "zxcvbnm,./";
    static const char row4_hi[] = "ZXCVBNM<>?";
    char c = 0;
    bool is_alpha = false;

    if (code >= K_1 && code <= K_EQUAL)
        c = shift ? row1_hi[code - K_1] : row1_lo[code - K_1];
    else if (code >= K_Q && code <= K_RBRACE) {
        is_alpha = (code <= K_P);
        c = (is_alpha ? (shift ^ caps) : shift) ? row2_hi[code - K_Q] : row2_lo[code - K_Q];
    } else if (code >= K_A && code <= K_GRAVE) {
        is_alpha = (code <= K_L);
        c = (is_alpha ? (shift ^ caps) : shift) ? row3_hi[code - K_A] : row3_lo[code - K_A];
    } else if (code == K_BSLASH) {
        c = shift ? '|' : '\\';
    } else if (code >= K_Z && code <= K_SLASH) {
        is_alpha = (code <= K_M);
        c = (is_alpha ? (shift ^ caps) : shift) ? row4_hi[code - K_Z] : row4_lo[code - K_Z];
    } else if (code == K_SPACE) {
        c = ' ';
    }
    return c;
}

static enum owner_key_action emit_str(const char *s, char *out_buf, size_t *out_len)
{
    size_t n = strlen(s);
    memcpy(out_buf, s, n);
    *out_len = n;
    return OWNER_ACT_BYTES;
}

enum owner_key_action owner_kbd_translate(struct owner_kbd_state *k,
                                          uint16_t code, int32_t value,
                                          char *out_buf, size_t *out_len)
{
    bool pressed = (value == 1 || value == 2);
    bool shift, ctrl, alt;
    char ch;

    *out_len = 0;

    if (code == K_LSHIFT) { k->shift_l = (value != 0); return OWNER_ACT_NONE; }
    if (code == K_RSHIFT) { k->shift_r = (value != 0); return OWNER_ACT_NONE; }
    if (code == K_LCTRL)  { k->ctrl_l  = (value != 0); return OWNER_ACT_NONE; }
    if (code == K_RCTRL)  { k->ctrl_r  = (value != 0); return OWNER_ACT_NONE; }
    if (code == K_LALT)   { k->alt_l   = (value != 0); return OWNER_ACT_NONE; }
    if (code == K_RALT)   { k->alt_r   = (value != 0); return OWNER_ACT_NONE; }
    if (code == K_CAPSLOCK) {
        if (value == 1) k->caps_lock = !k->caps_lock;
        return OWNER_ACT_NONE;
    }

    if (!pressed)
        return OWNER_ACT_NONE;

    shift = k->shift_l || k->shift_r;
    ctrl  = k->ctrl_l  || k->ctrl_r;
    alt   = k->alt_l   || k->alt_r;

    /* Hotkeys: F10 or Ctrl+Alt+Del -> clean return to stock; F2 -> log dump. */
    if (code == K_F10 || (code == K_DELETE && ctrl && alt))
        return OWNER_ACT_REBOOT_STOCK;
    if (code == K_F2)
        return OWNER_ACT_DUMP_LOG;

    switch (code) {
    case K_ENTER:
    case K_KPENTER:   return emit_str("\r", out_buf, out_len);
    case K_BACKSPACE: return emit_str("\x7f", out_buf, out_len);
    case K_TAB:       return emit_str("\t", out_buf, out_len);
    case K_ESC:       return emit_str("\x1b", out_buf, out_len);
    case K_UP:        return emit_str("\x1b[A", out_buf, out_len);
    case K_DOWN:      return emit_str("\x1b[B", out_buf, out_len);
    case K_RIGHT:     return emit_str("\x1b[C", out_buf, out_len);
    case K_LEFT:      return emit_str("\x1b[D", out_buf, out_len);
    case K_HOME:      return emit_str("\x1b[H", out_buf, out_len);
    case K_END:       return emit_str("\x1b[F", out_buf, out_len);
    case K_DELETE:    return emit_str("\x1b[3~", out_buf, out_len);
    case K_PGUP:      return emit_str("\x1b[5~", out_buf, out_len);
    case K_PGDN:      return emit_str("\x1b[6~", out_buf, out_len);
    default:
        break;
    }

    ch = lookup_char(code, shift, k->caps_lock);
    if (!ch)
        return OWNER_ACT_NONE;

    if (ctrl) {
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 1);
        else if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 1);
        else if (ch == '[') ch = 0x1b;
        else if (ch == '\\') ch = 0x1c;
        else if (ch == ']') ch = 0x1d;
        else return OWNER_ACT_NONE;
    }

    out_buf[0] = ch;
    *out_len = 1;
    return OWNER_ACT_BYTES;
}

void owner_wdt_init(struct owner_wdt_policy *w, int64_t now_s)
{
    memset(w, 0, sizeof(*w));
    w->boot_time_s = now_s;
    w->last_input_s = now_s;
    w->last_ping_s = now_s;
}

bool owner_wdt_on_input(struct owner_wdt_policy *w, int64_t now_s)
{
    bool first_activation = !w->interactive_active;
    w->interactive_active = true;
    w->last_input_s = now_s;
    if (first_activation || (now_s - w->last_ping_s) >= WDT_PING_INTERVAL_S) {
        w->last_ping_s = now_s;
        w->pings_sent++;
        return true;
    }
    return false;
}

bool owner_wdt_tick(struct owner_wdt_policy *w, int64_t now_s)
{
    /* Unattended boots NEVER feed the watchdog so 45s auto-recovery holds. */
    if (!w->interactive_active)
        return false;
    /* Stop feeding if the user has been idle past the bounded safety window. */
    if ((now_s - w->last_input_s) > WDT_IDLE_LIMIT_S)
        return false;
    if ((now_s - w->last_ping_s) >= WDT_PING_INTERVAL_S) {
        w->last_ping_s = now_s;
        w->pings_sent++;
        return true;
    }
    return false;
}

int owner_wdt_remaining_s(const struct owner_wdt_policy *w, int64_t now_s)
{
    int64_t elapsed = now_s - w->last_ping_s;
    int64_t rem = (int64_t)WDT_PERIOD_S - elapsed;
    if (rem < 0)
        return 0;
    if (rem > WDT_PERIOD_S)
        return WDT_PERIOD_S;
    return (int)rem;
}
