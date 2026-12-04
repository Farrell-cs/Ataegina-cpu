#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "gbc_ui.h"
#include "keyboard.h"
#include "audio_pcm.h"
#include "gb_apu.h"

#define ENABLE_SOUND               1
#define ENABLE_LCD                 1
#define WALNUT_GB_12_COLOUR        1
#define WALNUT_FULL_GBC_SUPPORT    1
#define WALNUT_GB_HIGH_LCD_ACCURACY 0
#define WALNUT_GB_EXTERNAL_RAM     1

#ifndef GBC_ROM_ADDR
#define GBC_ROM_ADDR 0x13800000U
#endif
#define GBC_MAX_ROM_SIZE (8U * 1024U * 1024U)

static const uint8_t *g_rom_base = (const uint8_t *)GBC_ROM_ADDR;
static uint32_t g_rom_mask = 0x7FFFU;

static inline uint8_t gbc_direct_rom_read(const uint_fast32_t addr) {
    return g_rom_base[addr & g_rom_mask];
}

static inline uint16_t gbc_direct_rom_read16(const uint_fast32_t addr) {
    uint32_t a = addr & g_rom_mask;
    if ((a & 1U) == 0U) {
        return *(const uint16_t *)(g_rom_base + a);
    }
    return (uint16_t)g_rom_base[a] | ((uint16_t)g_rom_base[(a + 1U) & g_rom_mask] << 8);
}

static inline uint32_t gbc_direct_rom_read32(const uint_fast32_t addr) {
    uint32_t a = addr & g_rom_mask;
    if ((a & 3U) == 0U) {
        return *(const uint32_t *)(g_rom_base + a);
    }
    return (uint32_t)g_rom_base[a] |
           ((uint32_t)g_rom_base[(a + 1U) & g_rom_mask] << 8) |
           ((uint32_t)g_rom_base[(a + 2U) & g_rom_mask] << 16) |
           ((uint32_t)g_rom_base[(a + 3U) & g_rom_mask] << 24);
}

#define WALNUT_GB_DIRECT_ROM_READ(a)   gbc_direct_rom_read(a)
#define WALNUT_GB_DIRECT_ROM_READ16(a) gbc_direct_rom_read16(a)
#define WALNUT_GB_DIRECT_ROM_READ32(a) gbc_direct_rom_read32(a)

/* Bare-metal libc primitives required by walnut_cgb.h when built with -nostdlib */
__attribute__((used))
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

__attribute__((used))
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
            audio_pcm_disable();
            kbd_return_home();
        }
    }
}

struct gb_s;
static inline uint8_t audio_read(const uint16_t addr) {
    return gb_apu_read(addr);
}
static inline void audio_write(const uint16_t addr, const uint8_t val) {
    gb_apu_write(addr, val);
}
#include "walnut_cgb.h"

#define BUTTONS  (*(volatile uint32_t *)0x80010000U)
#define TIMER_MS (*(volatile uint32_t *)0x80010004U)

#define GB_ROM_BASE      0x14000000U
#define GB_SLOT_STRIDE   0x00200000U
#define GB_MAX_SLOTS     16
#define GBC_MENU_SLOTS   (1 + GB_MAX_SLOTS)
#define CART_RAM_MAX     (128U * 1024U)

typedef struct {
    const uint8_t *rom;
    char           label[24];
} GbcRomSlot;

/* Place hot struct gb_s (cpu_reg, counter, hram_io, oam, cgb) in 1-cycle on-chip BRAM!
 * Leaves ~2.7 KB (0x00000540..0x00000FF0) for the 1-cycle BRAM stack. */
_Static_assert(sizeof(struct gb_s) <= 1280, "struct gb_s must fit in BRAM 0x40..0x540");
#define g_gb (*(struct gb_s *)0x00000040U)

static uint8_t g_wram_buf[WRAM_SIZE];
static uint8_t g_vram_buf[VRAM_SIZE];
static uint8_t g_cart_ram[CART_RAM_MAX];
static GbcRomSlot g_roms[GBC_MENU_SLOTS];
static int g_num_roms = 0;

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

static void add_rom_slot(const uint8_t *base, const char *prefix) {
    if (g_num_roms >= GBC_MENU_SLOTS || !rom_present(base)) {
        return;
    }
    GbcRomSlot *s = &g_roms[g_num_roms++];
    s->rom = base;

    int pos = 0;
    while (prefix[pos] && pos < 5) {
        s->label[pos] = prefix[pos];
        pos++;
    }

    int title_start = pos;
    for (int c = 0; c < 15 && pos < 23; c++) {
        uint8_t ch = base[0x0134 + c];
        if (ch == 0 || ch < 0x20U || ch > 0x7EU) {
            break;
        }
        s->label[pos++] = (char)ch;
    }
    while (pos > title_start && s->label[pos - 1] == ' ') {
        pos--;
    }
    if (pos == title_start) {
        const char *fb = "UNTITLED";
        for (int i = 0; fb[i] && pos < 23; i++) {
            s->label[pos++] = fb[i];
        }
    }
    s->label[pos] = '\0';
}

static void scan_gbc_roms(void) {
    g_num_roms = 0;
    add_rom_slot((const uint8_t *)GBC_ROM_ADDR, "GBC: ");
    for (int i = 0; i < GB_MAX_SLOTS; i++) {
        const uint8_t *base = (const uint8_t *)(GB_ROM_BASE + (uint32_t)i * GB_SLOT_STRIDE);
        add_rom_slot(base, "GB : ");
    }
}

static void vram_fill_rect(int x, int y, int w, int h, uint8_t col) {
    if (w <= 0 || h <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > SCREEN_W) ? SCREEN_W : x + w;
    int y1 = (y + h > SCREEN_H) ? SCREEN_H : y + h;
    for (int j = y0; j < y1; j++) {
        volatile uint8_t *row = VRAM + j * SCREEN_W;
        for (int i = x0; i < x1; i++) {
            row[i] = col;
        }
    }
}

static void draw_gbc_rom_menu(int sel, int scroll) {
    vram_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGB332(1, 1, 1));

    /* Top header bar */
    vram_fill_rect(0, 0, SCREEN_W, 20, RGB332(1, 1, 2));
    vram_fill_rect(0, 20, SCREEN_W, 1, RGB332(2, 2, 2));
    gbc_ui_draw_text_centered(SCREEN_W / 2, 6, "GAME BOY COLOR ROM SELECT", RGB332(7, 6, 0), 1);

    const int max_vis = 8;
    const int list_y  = 28;
    const int row_h   = 15;

    for (int r = 0; r < max_vis; r++) {
        int idx = scroll + r;
        if (idx >= g_num_roms) break;
        int y = list_y + r * row_h;
        if (idx == sel) {
            vram_fill_rect(24, y, SCREEN_W - 48, 13, RGB332(4, 3, 0));
            vram_fill_rect(24, y, SCREEN_W - 48, 1, RGB332(7, 6, 0));
            vram_fill_rect(24, y + 12, SCREEN_W - 48, 1, RGB332(7, 6, 0));
            vram_fill_rect(24, y, 1, 13, RGB332(7, 6, 0));
            vram_fill_rect(SCREEN_W - 25, y, 1, 13, RGB332(7, 6, 0));
            gbc_ui_draw_text(32, y + 3, ">", RGB332(7, 7, 3), 1);
            gbc_ui_draw_text(44, y + 3, g_roms[idx].label, RGB332(7, 7, 3), 1);
        } else {
            gbc_ui_draw_text(44, y + 3, g_roms[idx].label, RGB332(5, 5, 2), 1);
        }
    }

    /* Bottom controls bar */
    vram_fill_rect(0, 160, SCREEN_W, 20, RGB332(1, 1, 2));
    vram_fill_rect(0, 160, SCREEN_W, 1, RGB332(2, 2, 2));
    gbc_ui_draw_text_centered(SCREEN_W / 2, 167, "W/S:MOVE  ENT:PLAY  BKSP:HOME", RGB332(3, 3, 2), 1);
}

static int run_gbc_rom_menu(int initial_sel) {
    int sel = initial_sel;
    if (sel < 0 || sel >= g_num_roms) sel = 0;
    int scroll = 0;
    const int max_vis = 8;
    if (sel >= max_vis) scroll = sel - max_vis + 1;

    draw_gbc_rom_menu(sel, scroll);

    while (kbd_read() & (KBD_ENTER | KBD_USE | KBD_ESC)) {}

    uint32_t prev_k = kbd_read();
    uint32_t prev_b = BUTTONS & 0x7U;

    while (1) {
        uint32_t k  = kbd_read();
        uint32_t b  = BUTTONS & 0x7U;
        uint32_t kd = k & ~prev_k;
        uint32_t bd = b & ~prev_b;
        prev_k = k;
        prev_b = b;

        if (kd & KBD_HOME) {
            kbd_return_home();
        }
        if ((kd & KBD_UP) || (bd & 0x1U)) {
            sel = (sel - 1 + g_num_roms) % g_num_roms;
            if (sel < scroll) scroll = sel;
            if (sel >= scroll + max_vis) scroll = sel - max_vis + 1;
            draw_gbc_rom_menu(sel, scroll);
        } else if ((kd & KBD_DOWN) || (bd & 0x2U)) {
            sel = (sel + 1) % g_num_roms;
            if (sel < scroll) scroll = sel;
            if (sel >= scroll + max_vis) scroll = sel - max_vis + 1;
            draw_gbc_rom_menu(sel, scroll);
        } else if ((kd & (KBD_ENTER | KBD_USE)) || (bd & 0x4U)) {
            return sel;
        }
    }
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
            audio_pcm_disable();
            kbd_return_home();
        }
        if (k & KBD_RESET) {
            gb_reset(&g_gb);
            gb_apu_reset();
            return;
        }
    }
}

static void lcd_draw_line_cb(struct gb_s *gb, const uint8_t *pixels, const uint_fast8_t line) {
    if (line >= GBC_LCD_H) return;
    if ((line & 7U) == 0U) {
        gb_apu_pump(96U);
    }
    volatile uint8_t *dst = VRAM + (GBC_LCD_Y + line) * SCREEN_W + GBC_LCD_X;

    if (gb->cgb.cgbMode) {
        const uint16_t *pal = gb->cgb.fixPalette;
        for (int x = 0; x < GBC_LCD_W; x += 4) {
            uint16_t c0 = pal[pixels[x]     & 0x3FU];
            uint16_t c1 = pal[pixels[x + 1] & 0x3FU];
            uint16_t c2 = pal[pixels[x + 2] & 0x3FU];
            uint16_t c3 = pal[pixels[x + 3] & 0x3FU];
            dst[x]     = (uint8_t)(((c0 >> 8) & 0xE0U) | ((c0 >> 6) & 0x1CU) | ((c0 >> 3) & 0x03U));
            dst[x + 1] = (uint8_t)(((c1 >> 8) & 0xE0U) | ((c1 >> 6) & 0x1CU) | ((c1 >> 3) & 0x03U));
            dst[x + 2] = (uint8_t)(((c2 >> 8) & 0xE0U) | ((c2 >> 6) & 0x1CU) | ((c2 >> 3) & 0x03U));
            dst[x + 3] = (uint8_t)(((c3 >> 8) & 0xE0U) | ((c3 >> 6) & 0x1CU) | ((c3 >> 3) & 0x03U));
        }
    } else {
        for (int x = 0; x < GBC_LCD_W; x += 4) {
            uint8_t p0 = pixels[x];
            uint8_t p1 = pixels[x + 1];
            uint8_t p2 = pixels[x + 2];
            uint8_t p3 = pixels[x + 3];
            uint8_t idx0 = (uint8_t)((p0 >> 4) & 0x03U); if (idx0 > 2U) idx0 = 2U;
            uint8_t idx1 = (uint8_t)((p1 >> 4) & 0x03U); if (idx1 > 2U) idx1 = 2U;
            uint8_t idx2 = (uint8_t)((p2 >> 4) & 0x03U); if (idx2 > 2U) idx2 = 2U;
            uint8_t idx3 = (uint8_t)((p3 >> 4) & 0x03U); if (idx3 > 2U) idx3 = 2U;
            dst[x]     = DMG_PALETTE[idx0][p0 & 0x03U];
            dst[x + 1] = DMG_PALETTE[idx1][p1 & 0x03U];
            dst[x + 2] = DMG_PALETTE[idx2][p2 & 0x03U];
            dst[x + 3] = DMG_PALETTE[idx3][p3 & 0x03U];
        }
    }
}

static uint8_t poll_joypad(int *out_reset, int *out_toggle_fskip, int *out_rom_menu) {
    uint32_t k = kbd_read();
    uint32_t b = BUTTONS & 0x7U;

    if (k & KBD_HOME) {
        audio_pcm_disable();
        kbd_return_home();
    }
    *out_reset = ((k & KBD_RESET) != 0U);
    *out_toggle_fskip = ((k & KBD_1) != 0U);
    *out_rom_menu = ((k & KBD_ESC) != 0U);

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
    gbc_ui_draw_bezel(1);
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
        if (kbd_read() & KBD_HOME) {
            kbd_return_home();
        }
    }
}

static void run_gbc_emulator(int rom_idx) {
    g_rom_base = g_roms[rom_idx].rom;
    g_rom_mask = detect_rom_mask(g_rom_base);

    /* Draw the Pokemon Pikachu Yellow Edition Game Boy Color bezel */
    gbc_ui_draw_bezel(1);

    memset(&g_gb, 0, sizeof(g_gb));
    memset(g_wram_buf, 0, sizeof(g_wram_buf));
    memset(g_vram_buf, 0, sizeof(g_vram_buf));
    memset(g_cart_ram, 0, sizeof(g_cart_ram));
    g_gb.wram = g_wram_buf;
    g_gb.vram = g_vram_buf;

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
        gbc_ui_draw_error(msg, "ESC:ROM  BKSP:HOME");
        while (1) {
            uint32_t k = kbd_read();
            if (k & KBD_HOME) kbd_return_home();
            if (k & KBD_ESC)  return;
        }
    }

    gb_init_lcd(&g_gb, lcd_draw_line_cb);
    g_gb.direct.frame_skip = true; /* 2x faster LCD rendering (30 FPS LCD, 100% CPU speed); toggle with 1 */

    audio_pcm_init();
    gb_apu_reset();

    uint32_t next_frame_ms = TIMER_MS;
    uint32_t last_led_ms = TIMER_MS;
    int led_bright = 1;
    int prev_reset = 0;
    int prev_fskip = 0;
    int prev_menu  = 1;

    while (1) {
        int do_reset = 0;
        int do_fskip = 0;
        int do_menu  = 0;
        g_gb.direct.joypad = poll_joypad(&do_reset, &do_fskip, &do_menu);

        if (do_menu && !prev_menu) {
            audio_pcm_disable();
            return;
        }
        prev_menu = do_menu;

        if (do_reset && !prev_reset) {
            gb_reset(&g_gb);
            gb_apu_reset();
        }
        prev_reset = do_reset;

        if (do_fskip && !prev_fskip) {
            g_gb.direct.frame_skip = !g_gb.direct.frame_skip;
        }
        prev_fskip = do_fskip;

        gb_run_frame(&g_gb);
        gb_apu_pump(896U);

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
                gb_apu_pump(256U);
                uint32_t k = kbd_read();
                if (k & KBD_HOME) {
                    audio_pcm_disable();
                    kbd_return_home();
                }
                if ((k & KBD_ESC) && !prev_menu) {
                    audio_pcm_disable();
                    return;
                }
            }
        } else if (rem < -50) {
            next_frame_ms = TIMER_MS;
        }
    }
}

static void __attribute__((noinline, noreturn, used)) gbc_main(void) {
    scan_gbc_roms();
    if (g_num_roms == 0) {
        run_no_cart_idle();
        while (1) {}
    }

    int sel = 0;
    while (1) {
        sel = run_gbc_rom_menu(sel);
        run_gbc_emulator(sel);
    }
}

int main(void) {
    /* Pivot stack into 4 KB 1-cycle on-chip BRAM (0x00000FF0) to eliminate DDR3 stack stalls */
    __asm__ volatile (
        "li sp, 0x00000FF0\n"
        "j gbc_main\n"
    );
    __builtin_unreachable();
}
