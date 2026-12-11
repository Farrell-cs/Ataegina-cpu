#include <stdint.h>
#include "gfx.h"
#include "keyboard.h"
#include "audio_pcm.h"

/* DDR3 Cartridge Slot Map */
#define SLOT_PONG       0x10200000U
#define SLOT_RAYCAST    0x10400000U
#define SLOT_MANDELBROT 0x10600000U
#define SLOT_BAD_APPLE  0x10800000U
#define SLOT_GBC        0x10A00000U
#define SLOT_GAMEBOY    0x10C00000U
#define SLOT_MUSIC      0x10E00000U
#define SLOT_DOOM       0x12000000U

/* DDR3 Asset Addresses */
#define DOOM_WAD_ADDR       0x11000000U
#define BAD_APPLE_DATA_ADDR 0x19000000U
#define GBC_ROM_ADDR        0x13800000U
#define GB_ROM_ADDR         0x14000000U
#define MUSIC_PACK_ADDR     0x1D000000U

#define MAGIC_IWAD    0x44415749U /* "IWAD" little-endian */
#define MAGIC_BAPP    0x42415050U /* BappHeader.magic */
#define MAGIC_GB_LOGO 0x6666EDCEU /* Game Boy header Nintendo logo @ +0x104 */

typedef struct {
    const char *title;
    const char *subtitle;
    int         icon_id;
    uint32_t    entry_addr;
    uint32_t    asset_addr;
    uint32_t    asset_magic;
} GameEntry;

static const GameEntry GAMES[] = {
    {
        "DOOM",
        "1993 FPS - RV32IM DDR3",
        ICON_DOOM,
        SLOT_DOOM,
        DOOM_WAD_ADDR,
        MAGIC_IWAD
    },
    {
        "GAME BOY COLOR",
        "WALNUT-CGB PIKACHU EDITION",
        ICON_GBC,
        SLOT_GBC,
        0,
        0
    },
    {
        "GAME BOY",
        "PEANUT-GB MULTI-ROM",
        ICON_GAMEBOY,
        SLOT_GAMEBOY,
        GB_ROM_ADDR + 0x104U,
        MAGIC_GB_LOGO
    },
    {
        "MUSIC PLAYER",
        "48KHZ STEREO FLAC MIX",
        ICON_MUSIC,
        SLOT_MUSIC,
        0,
        0
    },
    {
        "BAD APPLE",
        "DELTA-RLE VIDEO PLAYER",
        ICON_BAD_APPLE,
        SLOT_BAD_APPLE,
        BAD_APPLE_DATA_ADDR,
        MAGIC_BAPP
    },
    {
        "RAYCASTER",
        "3D FIXED-POINT ENGINE",
        ICON_RAYCAST,
        SLOT_RAYCAST,
        0,
        0
    },
    {
        "MANDELBROT",
        "FRACTAL ZOOM EXPLORER",
        ICON_MANDELBROT,
        SLOT_MANDELBROT,
        0,
        0
    },
    {
        "PONG",
        "CLASSIC ARCADE DUEL",
        ICON_PONG,
        SLOT_PONG,
        0,
        0
    }
};

#define NUM_GAMES ((int)(sizeof(GAMES) / sizeof(GAMES[0])))

/* Timing constants: hardware runs at 36.875 MHz; SIM_FAST avoids multi-million-cycle waits in GHDL */
#ifdef SIM_FAST
#define DEBOUNCE_MS      0U
#define PULSE_MS         6U
#define LAUNCH_SPLASH_MS 2U
#define TOAST_MS         6U
#else
#define DEBOUNCE_MS      120U
#define PULSE_MS         350U
#define LAUNCH_SPLASH_MS 350U
#define TOAST_MS         900U
#endif

/* Layout constants (320x180) */
#define TOP_BAR_H      20
#define BOT_BAR_Y      160
#define CARD_CTR_W     76
#define CARD_CTR_H     76
#define CARD_CTR_X     ((SCREEN_W - CARD_CTR_W) / 2) /* 122 */
#define CARD_CTR_Y     34
#define CARD_SIDE_W    56
#define CARD_SIDE_H    56
#define CARD_LEFT_X    40
#define CARD_RIGHT_X   (SCREEN_W - CARD_LEFT_X - CARD_SIDE_W) /* 224 */
#define CARD_SIDE_Y    44

static int slot_is_ready(const GameEntry *g) {
    volatile const uint32_t *code = (volatile const uint32_t *)g->entry_addr;
    uint32_t first_word = *code;
    if (first_word == 0x00000000U || first_word == 0xFFFFFFFFU) {
        return 0;
    }
    if (g->asset_addr != 0) {
        volatile const uint32_t *asset = (volatile const uint32_t *)g->asset_addr;
        if (*asset != g->asset_magic) {
            return 0;
        }
    }
    return 1;
}

static void delay_ms(uint32_t ms) {
    uint32_t start = TIMER_MS;
    while ((uint32_t)(TIMER_MS - start) < ms) {
        audio_mgr_menu_bgm_update();
    }
}

static void format_clock(uint32_t secs, char out[6]) {
    uint32_t mins = (secs / 60U) % 100U;
    uint32_t s    = secs % 60U;
    out[0] = (char)('0' + (mins / 10U));
    out[1] = (char)('0' + (mins % 10U));
    out[2] = ':';
    out[3] = (char)('0' + (s / 10U));
    out[4] = (char)('0' + (s % 10U));
    out[5] = '\0';
}

static void draw_top_bar_clock(uint32_t secs) {
    char buf[6];
    format_clock(secs, buf);
    gfx_fill_rect(SCREEN_W - 44, 5, 38, 10, COL_BAR);
    gfx_draw_text(SCREEN_W - 40, 6, buf, COL_TEXT_SUB, 1);
}

static void draw_static_chrome(void) {
    gfx_clear(COL_BG);

    /* Top bar */
    gfx_fill_rect(0, 0, SCREEN_W, TOP_BAR_H, COL_BAR);
    gfx_hline(0, TOP_BAR_H, SCREEN_W, COL_DIVIDER);

    /* Switch-style mini badge + OS name */
    gfx_fill_rounded_rect(8, 5, 10, 10, COL_CYAN_HI);
    gfx_fill_rect(11, 8, 4, 4, COL_BAR);
    gfx_draw_text(24, 6, "ATAEGINA OS", COL_WHITE, 1);

    /* Bottom bar */
    gfx_hline(0, BOT_BAR_Y, SCREEN_W, COL_DIVIDER);
    gfx_fill_rect(0, BOT_BAR_Y + 1, SCREEN_W, SCREEN_H - BOT_BAR_Y - 1, COL_BAR);
    gfx_draw_text_centered(
        SCREEN_W / 2,
        BOT_BAR_Y + 7,
        "A/BTN0:<  D/BTN1:>  ENT/BTN2:PLAY  BKSP:HOME",
        COL_TEXT_SUB,
        1
    );
}

static void draw_kbd_badge(int connected) {
    if (connected) {
        gfx_fill_rounded_rect(SCREEN_W - 68, 5, 20, 10, RGB332(0, 2, 0));
        gfx_draw_text(SCREEN_W - 64, 6, "KB", COL_GREEN, 1);
    } else {
        gfx_fill_rect(SCREEN_W - 68, 5, 20, 10, COL_BAR);
    }
}

static void draw_vol_badge(uint8_t vol) {
    gfx_fill_rect(192, 5, 56, 10, COL_BAR);
    if (audio_pcm_is_muted()) {
        gfx_draw_text(196, 6, "VOL:MUTE", COL_AMBER, 1);
        return;
    }
    char buf[9];
    uint32_t pct = ((uint32_t)vol * 100U + 127U) / 255U;
    buf[0] = 'V';
    buf[1] = 'O';
    buf[2] = 'L';
    buf[3] = ':';
    if (pct >= 100U) {
        buf[4] = '1';
        buf[5] = '0';
        buf[6] = '0';
        buf[7] = '%';
        buf[8] = '\0';
    } else {
        buf[4] = (pct >= 10U) ? (char)('0' + (pct / 10U)) : ' ';
        buf[5] = (char)('0' + (pct % 10U));
        buf[6] = '%';
        buf[7] = '\0';
    }
    gfx_draw_text(196, 6, buf, COL_TEXT_SUB, 1);
}

static void draw_selection_ring(int pulse_hi) {
    uint8_t outer = pulse_hi ? COL_CYAN_HI : COL_CYAN_LO;
    uint8_t inner = pulse_hi ? COL_WHITE   : COL_CYAN_HI;
    gfx_draw_rounded_outline(CARD_CTR_X - 3, CARD_CTR_Y - 3, CARD_CTR_W + 6, CARD_CTR_H + 6, 2, outer);
    gfx_draw_rounded_outline(CARD_CTR_X - 1, CARD_CTR_Y - 1, CARD_CTR_W + 2, CARD_CTR_H + 2, 1, inner);
}

static void draw_carousel(int sel, int pulse_hi) {
    int prev_idx = (sel - 1 + NUM_GAMES) % NUM_GAMES;
    int next_idx = (sel + 1) % NUM_GAMES;

    /* Clear main content area */
    gfx_fill_rect(0, TOP_BAR_H + 1, SCREEN_W, BOT_BAR_Y - TOP_BAR_H - 1, COL_BG);

    /* Left card (dimmed) */
    gfx_fill_rounded_rect(CARD_LEFT_X, CARD_SIDE_Y, CARD_SIDE_W, CARD_SIDE_H, COL_CARD_DIM);
    gfx_draw_card_icon(GAMES[prev_idx].icon_id, CARD_LEFT_X + 3, CARD_SIDE_Y + 3, CARD_SIDE_W - 6, CARD_SIDE_H - 6, 1);
    gfx_draw_rounded_outline(CARD_LEFT_X, CARD_SIDE_Y, CARD_SIDE_W, CARD_SIDE_H, 1, COL_DIVIDER);

    /* Right card (dimmed) */
    gfx_fill_rounded_rect(CARD_RIGHT_X, CARD_SIDE_Y, CARD_SIDE_W, CARD_SIDE_H, COL_CARD_DIM);
    gfx_draw_card_icon(GAMES[next_idx].icon_id, CARD_RIGHT_X + 3, CARD_SIDE_Y + 3, CARD_SIDE_W - 6, CARD_SIDE_H - 6, 1);
    gfx_draw_rounded_outline(CARD_RIGHT_X, CARD_SIDE_Y, CARD_SIDE_W, CARD_SIDE_H, 1, COL_DIVIDER);

    /* Center active card */
    gfx_fill_rounded_rect(CARD_CTR_X, CARD_CTR_Y, CARD_CTR_W, CARD_CTR_H, COL_CARD_BG);
    gfx_draw_card_icon(GAMES[sel].icon_id, CARD_CTR_X + 4, CARD_CTR_Y + 4, CARD_CTR_W - 8, CARD_CTR_H - 8, 0);
    draw_selection_ring(pulse_hi);

    /* Navigation chevrons */
    gfx_draw_text(14, 65, "<", COL_TEXT_SUB, 2);
    gfx_draw_text(SCREEN_W - 24, 65, ">", COL_TEXT_SUB, 2);

    /* Game title (2x) + subtitle (1x) */
    gfx_draw_text_centered(SCREEN_W / 2, 117, GAMES[sel].title, COL_WHITE, 2);
    gfx_draw_text_centered(SCREEN_W / 2, 136, GAMES[sel].subtitle, COL_TEXT_SUB, 1);

    /* Ready / Empty status pill in top-right of card area */
    int ready = slot_is_ready(&GAMES[sel]);
    if (ready) {
        gfx_fill_rounded_rect(SCREEN_W - 56, 25, 48, 11, RGB332(0, 2, 0));
        gfx_draw_text_centered(SCREEN_W - 32, 27, "READY", COL_GREEN, 1);
    } else {
        gfx_fill_rounded_rect(SCREEN_W - 56, 25, 48, 11, RGB332(2, 1, 0));
        gfx_draw_text_centered(SCREEN_W - 32, 27, "EMPTY", COL_AMBER, 1);
    }

    /* Pagination dots */
    int total_dots_w = NUM_GAMES * 12 - 6;
    int dot_x0 = (SCREEN_W - total_dots_w) / 2;
    for (int i = 0; i < NUM_GAMES; i++) {
        int dx = dot_x0 + i * 12;
        if (i == sel) {
            gfx_fill_rect(dx - 1, 149, 8, 4, COL_CYAN_HI);
        } else {
            gfx_fill_rect(dx, 150, 4, 2, COL_TEXT_DIM);
        }
    }
}

static void show_toast(const char *msg, uint8_t bg_col, uint8_t fg_col, uint32_t duration_ms) {
    gfx_fill_rounded_rect(40, 144, SCREEN_W - 80, 14, bg_col);
    gfx_draw_text_centered(SCREEN_W / 2, 148, msg, fg_col, 1);
    delay_ms(duration_ms);
}

static void launch_game(const GameEntry *g) {
    audio_pcm_sfx_trigger(523U, 1046U, 140U, 10000, 0);
    gfx_clear(COL_BLACK);
    gfx_draw_rounded_outline(70, 56, SCREEN_W - 140, 68, 2, COL_CYAN_HI);
    gfx_draw_text_centered(SCREEN_W / 2, 72, "LAUNCHING", COL_TEXT_SUB, 1);
    gfx_draw_text_centered(SCREEN_W / 2, 88, g->title, COL_WHITE, 2);
    delay_ms(LAUNCH_SPLASH_MS);
    audio_pcm_disable();
    gfx_clear(COL_BLACK);

    /* Jump directly to the game's DDR3 _start entry point */
    void (*entry)(void) = (void (*)(void))g->entry_addr;
    entry();

    /* Should never return, but if a game does, reboot Home OS cleanly */
}

static uint32_t poll_gui_nav(void) {
    uint32_t nav = BUTTONS & 0x7U;
    uint32_t k = kbd_read();
    if (k & KBD_LEFT)                  nav |= 0x1U;
    if (k & KBD_RIGHT)                 nav |= 0x2U;
    if (k & (KBD_ENTER | KBD_USE))     nav |= 0x4U;
    return nav;
}

int main(void) {
    int selected = 0;
    int pulse_hi = 1;
    uint32_t last_pulse_ms = TIMER_MS;
    uint32_t last_sec = 0xFFFFFFFFU;
    int last_kbd_conn = -1;
    uint32_t prev_btn = poll_gui_nav();
    uint32_t prev_k = kbd_read();

    audio_mgr_menu_bgm_start();
    draw_static_chrome();
    draw_vol_badge(audio_pcm_get_volume());
    (void)audio_mgr_consume_changed();
    draw_carousel(selected, pulse_hi);

    while (1) {
        audio_mgr_menu_bgm_update();
        uint32_t now = TIMER_MS;

        /* Update uptime clock + KB indicator once per second */
        uint32_t sec = now / 1000U;
        if (sec != last_sec) {
            last_sec = sec;
            draw_top_bar_clock(sec);
            int kbd_conn = kbd_is_connected();
            if (kbd_conn != last_kbd_conn) {
                last_kbd_conn = kbd_conn;
                draw_kbd_badge(kbd_conn);
            }
        }

        /* Pulse active selection border */
        if ((uint32_t)(now - last_pulse_ms) >= PULSE_MS) {
            last_pulse_ms = now;
            pulse_hi = !pulse_hi;
            draw_selection_ring(pulse_hi);
        }

        /* Edge-triggered button + keyboard polling with simple debounce */
        uint32_t btn = poll_gui_nav();
        uint32_t pressed = btn & ~prev_btn;
        prev_btn = btn;

        uint32_t k = kbd_read();
        uint32_t k_pressed = k & ~prev_k;
        prev_k = k;

        if (k_pressed & KBD_UP) {
            (void)audio_pcm_volume_up(16U);
            audio_pcm_sfx_trigger(784U, 988U, 25U, 6000, 0);
        } else if (k_pressed & KBD_DOWN) {
            (void)audio_pcm_volume_down(16U);
            audio_pcm_sfx_trigger(659U, 523U, 25U, 6000, 0);
        }
        if (audio_mgr_consume_changed()) {
            draw_vol_badge(audio_pcm_get_volume());
        }

        if (pressed & 0x1U) {
            /* BTN0 / A / Left: Previous game */
            audio_pcm_sfx_trigger(880U, 1175U, 40U, 8000, 0);
            selected = (selected - 1 + NUM_GAMES) % NUM_GAMES;
            pulse_hi = 1;
            last_pulse_ms = TIMER_MS;
            draw_carousel(selected, pulse_hi);
            if (DEBOUNCE_MS) delay_ms(DEBOUNCE_MS);
        } else if (pressed & 0x2U) {
            /* BTN1 / D / Right: Next game */
            audio_pcm_sfx_trigger(880U, 1175U, 40U, 8000, 0);
            selected = (selected + 1) % NUM_GAMES;
            pulse_hi = 1;
            last_pulse_ms = TIMER_MS;
            draw_carousel(selected, pulse_hi);
            if (DEBOUNCE_MS) delay_ms(DEBOUNCE_MS);
        } else if (pressed & 0x4U) {
            /* BTN2 / Enter / Space: Launch selected game */
            if (slot_is_ready(&GAMES[selected])) {
                launch_game(&GAMES[selected]);
                /* If a game ever returns, restore menu audio and redraw Home OS */
                audio_mgr_menu_bgm_start();
                draw_static_chrome();
                draw_vol_badge(audio_pcm_get_volume());
                (void)audio_mgr_consume_changed();
                last_kbd_conn = -1;
                draw_carousel(selected, pulse_hi);
            } else {
                audio_pcm_sfx_trigger(220U, 165U, 120U, 9000, 0);
                show_toast("SLOT EMPTY - LOAD VIA XSDB", RGB332(3, 0, 0), COL_WHITE, TOAST_MS);
                draw_carousel(selected, pulse_hi);
            }
            if (DEBOUNCE_MS) delay_ms(DEBOUNCE_MS);
        }
    }

    return 0;
}
