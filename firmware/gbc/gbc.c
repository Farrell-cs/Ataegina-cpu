#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "gbc_ui.h"
#include "keyboard.h"

#define ENABLE_SOUND            0
#define ENABLE_LCD              1
#define WALNUT_GB_12_COLOUR     1
#define WALNUT_FULL_GBC_SUPPORT 1

/* Bare-metal libc primitives required by walnut_cgb.h when built with -nostdlib */
void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n >= 4 && (((uintptr_t)d & 3U) == 0U) && (((uintptr_t)s & 3U) == 0U)) {
        *(uint32_t *)d = *(const uint32_t *)s;
        d += 4;
        s += 4;
        n -= 4;
    }
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n--) {
        *d++ = v;
    }
    return dst;
}

static volatile int g_fatal_error = 0;

void abort(void) {
    g_fatal_error = 1;
    while (1) {
        if (kbd_read() & KBD_HOME) {
            kbd_return_home();
        }
    }
}

struct gb_s;
#include "walnut_cgb.h"

#define BUTTONS  (*(volatile uint32_t *)0x80010000U)
#define TIMER_MS (*(volatile uint32_t *)0x80010004U)

#ifndef GBC_ROM_ADDR
#define GBC_ROM_ADDR 0x13800000U
#endif
#define GBC_MAX_ROM_SIZE (8U * 1024U * 1024U)
#define CART_RAM_MAX     (128U * 1024U)

static struct gb_s g_gb;
static uint8_t g_cart_ram[CART_RAM_MAX];
static const uint8_t *g_rom_base = (const uint8_t *)GBC_ROM_ADDR;
static uint32_t g_rom_mask = 0x7FFFU;

/* Classic GBC-style warm colorization for DMG (non-CGB) cartridges */
static const uint8_t DMG_PALETTE[3][4] = {
    /* OBJ0: warm orange/brown sprites */
    { RGB332(7, 7, 3), RGB332(7, 5, 1), RGB332(5, 2, 0), RGB332(0, 0, 0) },
    /* OBJ1: cool blue/teal sprites */
    { RGB332(7, 7, 3), RGB332(3, 6, 3), RGB332(1, 3, 2), RGB332(0, 0, 0) },
    /* BG: crisp warm cream & forest tones */
    { RGB332(7, 7, 3), RGB332(5, 6, 1), RGB332(2, 4, 1), RGB332(0, 1, 0) },
};

static int rom_present(const uint8_t *rom) {
    /* Verify first 8 bytes of mandatory Nintendo logo at 0x0104..0x010B */
    static const uint8_t NINTENDO_LOGO_HEAD[8] = {
        0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B
    };
    for (int i = 0; i < 8; i++) {
        if (rom[0x0104 + i] != NINTENDO_LOGO_HEAD[i]) {
            return 0;
        }
    }
    return 1;
}

static uint32_t detect_rom_mask(const uint8_t *rom) {
    uint8_t size_code = rom[0x0148];
    uint32_t size = 32768U;
    if (size_code <= 8U) {
        size = 32768U << size_code;
    }
    if (size > GBC_MAX_ROM_SIZE) {
        size = GBC_MAX_ROM_SIZE;
    }
    return size - 1U;
}

static uint8_t gb_rom_read_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    return g_rom_base[addr & g_rom_mask];
}

static uint16_t gb_rom_read16_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    uint32_t a = addr & g_rom_mask;
    if ((a & 1U) == 0U) {
        return *(const uint16_t *)(g_rom_base + a);
    }
    return (uint16_t)g_rom_base[a] | ((uint16_t)g_rom_base[(a + 1U) & g_rom_mask] << 8);
}

static uint32_t gb_rom_read32_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    uint32_t a = addr & g_rom_mask;
    if ((a & 3U) == 0U) {
        return *(const uint32_t *)(g_rom_base + a);
    }
    return (uint32_t)g_rom_base[a] |
           ((uint32_t)g_rom_base[(a + 1U) & g_rom_mask] << 8) |
           ((uint32_t)g_rom_base[(a + 2U) & g_rom_mask] << 16) |
           ((uint32_t)g_rom_base[(a + 3U) & g_rom_mask] << 24);
}

static uint8_t gb_cart_ram_read_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    return g_cart_ram[addr & (CART_RAM_MAX - 1U)];
}

static void gb_cart_ram_write_cb(struct gb_s *gb, const uint_fast32_t addr, const uint8_t val) {
    (void)gb;
    g_cart_ram[addr & (CART_RAM_MAX - 1U)] = val;
}

static void gb_error_cb(struct gb_s *gb, const enum gb_error_e err, const uint16_t addr) {
    (void)gb;
    (void)err;
    (void)addr;
    gbc_ui_draw_error("CPU FAULT", "CHECK ROM");
    while (1) {
        uint32_t k = kbd_read();
        if (k & KBD_HOME) {
            kbd_return_home();
        }
        if (k & KBD_RESET) {
            gb_reset(&g_gb);
            return;
        }
    }
}

static void lcd_draw_line_cb(struct gb_s *gb, const uint8_t *pixels, const uint_fast8_t line) {
    if (line >= GBC_LCD_H) return;
    volatile uint8_t *dst = VRAM + (GBC_LCD_Y + line) * SCREEN_W + GBC_LCD_X;

    if (gb->cgb.cgbMode) {
        const uint16_t *pal = gb->cgb.fixPalette;
        for (int x = 0; x < GBC_LCD_W; x++) {
            uint16_t c565 = pal[pixels[x] & 0x3FU];
            dst[x] = (uint8_t)(((c565 >> 8) & 0xE0U) |
                               ((c565 >> 6) & 0x1CU) |
                               ((c565 >> 3) & 0x03U));
        }
    } else {
        for (int x = 0; x < GBC_LCD_W; x++) {
            uint8_t p = pixels[x];
            uint8_t pal_idx = (uint8_t)((p >> 4) & 0x03U);
            if (pal_idx > 2U) pal_idx = 2U;
            dst[x] = DMG_PALETTE[pal_idx][p & 0x03U];
        }
    }
}

static uint8_t poll_joypad(int *out_reset, int *out_toggle_fskip) {
    uint32_t k = kbd_read();
    uint32_t b = BUTTONS & 0x7U;

    if (k & KBD_HOME) {
        kbd_return_home();
    }
    *out_reset = ((k & KBD_RESET) != 0U);
    *out_toggle_fskip = ((k & KBD_1) != 0U);

    /* Joypad register bits are active-low (0 = pressed, 1 = released) */
    uint8_t joy = 0xFFU;
    if (k & KBD_UP)                        joy &= (uint8_t)~JOYPAD_UP;
    if (k & KBD_DOWN)                      joy &= (uint8_t)~JOYPAD_DOWN;
    if (k & KBD_LEFT)                      joy &= (uint8_t)~JOYPAD_LEFT;
    if (k & KBD_RIGHT)                     joy &= (uint8_t)~JOYPAD_RIGHT;
    if ((k & (KBD_USE | KBD_YES)) || (b & 0x1U))    joy &= (uint8_t)~JOYPAD_A;
    if ((k & (KBD_FIRE | KBD_NO)) || (b & 0x2U))    joy &= (uint8_t)~JOYPAD_B;
    if ((k & KBD_ENTER) || (b & 0x4U))              joy &= (uint8_t)~JOYPAD_START;
    if (k & (KBD_TAB | KBD_RUN))                    joy &= (uint8_t)~JOYPAD_SELECT;
    return joy;
}

static void run_no_cart_idle(void) {
    gbc_ui_draw_no_cart();
    uint32_t last_led_ms = TIMER_MS;
    int led_bright = 1;

    while (1) {
        uint32_t now = TIMER_MS;
        if ((uint32_t)(now - last_led_ms) >= 450U) {
            last_led_ms = now;
            led_bright = !led_bright;
            gbc_ui_set_power_led(led_bright);
        }
        if ((kbd_read() & KBD_HOME) || (BUTTONS & 0x4U)) {
            if (kbd_read() & KBD_HOME) {
                kbd_return_home();
            }
        }
    }
}

int main(void) {
    /* Draw the Pokemon Pikachu Yellow Edition Game Boy Color bezel */
    gbc_ui_draw_bezel(1);

    if (!rom_present(g_rom_base)) {
        run_no_cart_idle();
        return 0;
    }

    g_rom_mask = detect_rom_mask(g_rom_base);
    memset(g_cart_ram, 0, sizeof(g_cart_ram));

    enum gb_init_error_e ret = gb_init(
        &g_gb,
        gb_rom_read_cb,
        gb_rom_read16_cb,
        gb_rom_read32_cb,
        gb_cart_ram_read_cb,
        gb_cart_ram_write_cb,
        gb_error_cb,
        NULL
    );

    if (ret != GB_INIT_NO_ERROR) {
        const char *msg = (ret == GB_INIT_INVALID_CHECKSUM) ? "BAD ROM CHECKSUM" : "UNSUPPORTED MBC";
        gbc_ui_draw_error(msg, "CHECK .GBC FILE");
        while (1) {
            if (kbd_read() & KBD_HOME) kbd_return_home();
        }
    }

    gb_init_lcd(&g_gb, lcd_draw_line_cb);
    g_gb.direct.frame_skip = false;

    uint32_t next_frame_ms = TIMER_MS;
    uint32_t last_led_ms = TIMER_MS;
    int led_bright = 1;
    int prev_reset = 0;
    int prev_fskip = 0;

    while (1) {
        int do_reset = 0;
        int do_fskip = 0;
        g_gb.direct.joypad = poll_joypad(&do_reset, &do_fskip);

        if (do_reset && !prev_reset) {
            gb_reset(&g_gb);
        }
        prev_reset = do_reset;

        if (do_fskip && !prev_fskip) {
            g_gb.direct.frame_skip = !g_gb.direct.frame_skip;
        }
        prev_fskip = do_fskip;

        gb_run_frame(&g_gb);

        /* Subtle breathing pulse on Pokeball POWER LED */
        uint32_t now = TIMER_MS;
        if ((uint32_t)(now - last_led_ms) >= 600U) {
            last_led_ms = now;
            led_bright = !led_bright;
            gbc_ui_set_power_led(led_bright);
        }

        /* Pace to ~60 FPS (16.7 ms) without spiraling if CPU runs behind */
        next_frame_ms += 17U;
        int32_t rem = (int32_t)(next_frame_ms - TIMER_MS);
        if (rem > 0 && rem < 50) {
            while ((int32_t)(TIMER_MS - next_frame_ms) < 0) {
                if (kbd_read() & KBD_HOME) {
                    kbd_return_home();
                }
            }
        } else if (rem < -50) {
            next_frame_ms = TIMER_MS;
        }
    }

    return 0;
}
