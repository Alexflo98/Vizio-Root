/* SPDX-License-Identifier: MIT
 * Host unit tests for fbterm_core (terminal, rendering, HID keymap, WDT policy).
 */
#include "fbterm_core.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_terminal_and_ansi(void)
{
    struct owner_term t;
    owner_term_init(&t);

    owner_term_feed(&t, "Hello\r\n\x1b[32mOK\x1b[0m", 18);
    assert(t.cells[0][0].ch == 'H');
    assert(t.cells[0][4].ch == 'o');
    assert(t.row == 1 && t.col == 2);
    assert(t.cells[1][0].ch == 'O');
    assert(t.cells[1][0].fg == 0xff4ade80U);
    assert(t.cur_fg == COLOR_FG);

    /* Cursor movement and clear-to-EOL */
    owner_term_feed(&t, "\x1b[1;2H\x1b[K", 9);
    assert(t.row == 0 && t.col == 1);
    assert(t.cells[0][0].ch == 'H');
    assert(t.cells[0][1].ch == ' ');

    /* Clear screen */
    owner_term_feed(&t, "\x1b[2J", 4);
    assert(t.row == 0 && t.col == 0);
    assert(t.cells[0][0].ch == ' ');

    /* Scroll beyond TERM_ROWS */
    for (int i = 0; i < TERM_ROWS + 5; ++i) {
        char line[16];
        int n = snprintf(line, sizeof(line), "L%02d\r\n", i);
        owner_term_feed(&t, line, (size_t)n);
    }
    assert(t.row == TERM_ROWS - 1);
    assert(t.cells[0][0].ch == 'L');
}

static void test_multiplane_render(void)
{
    struct owner_term t;
    uint32_t *fb0 = calloc(FB_PIXELS, sizeof(uint32_t));
    uint32_t *fb1 = calloc(FB_PIXELS, sizeof(uint32_t));
    uint32_t *planes[2] = { fb0, fb1 };
    assert(fb0 && fb1);

    owner_term_init(&t);
    owner_term_feed(&t, "MG186", 5);
    owner_term_render(&t, planes, 2, "MG186 OWNER KERNEL | WDT: 45s");

    /* Both planes must be byte-identical. */
    assert(memcmp(fb0, fb1, FB_BYTES) == 0);
    /* Top overscan margin stays clean background color. */
    assert(fb0[0] == COLOR_BG);
    assert(fb0[(SAFE_TOP - 1) * FB_STRIDE_PX + 100] == COLOR_BG);
    /* Overscan-safe top status bar accent line at y = SAFE_TOP + BAR_HEIGHT - 1. */
    assert(fb0[(SAFE_TOP + BAR_HEIGHT - 1) * FB_STRIDE_PX + PAD_X] == COLOR_BAR_ACC);
    /* Cursor block drawn at col 5, row 0. */
    assert(fb0[PAD_Y * FB_STRIDE_PX + PAD_X + 5 * CELL_W] == COLOR_CURSOR);
    /* Dirty flags cleared after render. */
    assert(!t.dirty_all);

    free(fb0);
    free(fb1);
}

static void test_keyboard_translation(void)
{
    struct owner_kbd_state k;
    char buf[16];
    size_t n = 0;
    enum owner_key_action act;

    owner_kbd_init(&k);

    /* Lowercase 'a' (KEY_A = 30) */
    act = owner_kbd_translate(&k, 30, 1, buf, &n);
    assert(act == OWNER_ACT_BYTES && n == 1 && buf[0] == 'a');

    /* Shift + 'a' -> 'A' */
    assert(owner_kbd_translate(&k, 42, 1, buf, &n) == OWNER_ACT_NONE);
    act = owner_kbd_translate(&k, 30, 1, buf, &n);
    assert(act == OWNER_ACT_BYTES && n == 1 && buf[0] == 'A');
    assert(owner_kbd_translate(&k, 42, 0, buf, &n) == OWNER_ACT_NONE);

    /* Ctrl + 'c' (KEY_C = 46) -> 0x03 */
    assert(owner_kbd_translate(&k, 29, 1, buf, &n) == OWNER_ACT_NONE);
    act = owner_kbd_translate(&k, 46, 1, buf, &n);
    assert(act == OWNER_ACT_BYTES && n == 1 && buf[0] == 0x03);

    /* Ctrl + Alt + Del -> REBOOT_STOCK */
    assert(owner_kbd_translate(&k, 56, 1, buf, &n) == OWNER_ACT_NONE);
    act = owner_kbd_translate(&k, 111, 1, buf, &n);
    assert(act == OWNER_ACT_REBOOT_STOCK);
    assert(owner_kbd_translate(&k, 29, 0, buf, &n) == OWNER_ACT_NONE);
    assert(owner_kbd_translate(&k, 56, 0, buf, &n) == OWNER_ACT_NONE);

    /* F10 -> REBOOT_STOCK, F2 -> DUMP_LOG */
    assert(owner_kbd_translate(&k, 68, 1, buf, &n) == OWNER_ACT_REBOOT_STOCK);
    assert(owner_kbd_translate(&k, 60, 1, buf, &n) == OWNER_ACT_DUMP_LOG);

    /* Up arrow -> ESC [ A */
    act = owner_kbd_translate(&k, 103, 1, buf, &n);
    assert(act == OWNER_ACT_BYTES && n == 3 && memcmp(buf, "\x1b[A", 3) == 0);

    /* Key release produces nothing */
    assert(owner_kbd_translate(&k, 30, 0, buf, &n) == OWNER_ACT_NONE);
}

static void test_watchdog_safety_policy(void)
{
    struct owner_wdt_policy w;
    owner_wdt_init(&w, 100);

    /* Unattended boot MUST NEVER feed the watchdog. */
    assert(!owner_wdt_tick(&w, 115));
    assert(!owner_wdt_tick(&w, 130));
    assert(w.pings_sent == 0);
    assert(owner_wdt_remaining_s(&w, 130) == 15);

    /* First real keypress activates interactive mode and triggers an immediate ping. */
    assert(owner_wdt_on_input(&w, 132));
    assert(w.interactive_active);
    assert(w.pings_sent == 1);
    assert(owner_wdt_remaining_s(&w, 132) == 45);

    /* Rapid keypresses within interval do not spam hardware MMIO. */
    assert(!owner_wdt_on_input(&w, 135));
    assert(w.pings_sent == 1);

    /* Tick after interval while within idle limit refreshes watchdog. */
    assert(owner_wdt_tick(&w, 150));
    assert(w.pings_sent == 2);

    /* Once idle past WDT_IDLE_LIMIT_S (120s since 135s = >255s), STOP feeding! */
    assert(!owner_wdt_tick(&w, 260));
    assert(w.pings_sent == 2);
}

int main(void)
{
    test_terminal_and_ansi();
    test_multiplane_render();
    test_keyboard_translation();
    test_watchdog_safety_policy();
    printf("fbterm_core: all 4 test groups PASS\n");
    return 0;
}
