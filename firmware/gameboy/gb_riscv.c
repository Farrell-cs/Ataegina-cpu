#include <stdint.h>
#include <stddef.h>
#include "keyboard.h"
#include "gfx.h"
#include "audio_pcm.h"
#include "gb_apu.h"

#define GB_ROM_BASE    0x14000000U
#define GB_SLOT_STRIDE 0x00200000U /* 2 MB per ROM slot */
#define GB_MAX_SLOTS   16
#define GB_LOGO_MAGIC  0x6666EDCEU /* Nintendo logo first 4 bytes @ +0x104 */

/* Minimal freestanding libc stubs required by peanut_gb.h */
__attribute__((used))
void *memset(void *dst, int c, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n--) {
        *p++ = v;
    }
    return dst;
}

__attribute__((used))
void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void abort(void) {
    while (1) {
        if (kbd_read() & KBD_HOME) {
            audio_pcm_disable();
            kbd_return_home();
        }
    }
}

/* Peanut-GB compile-time configuration */
#define ENABLE_SOUND                1
#define ENABLE_LCD                  1
#define PEANUT_GB_12_COLOUR         0
#define PEANUT_GB_HIGH_LCD_ACCURACY 0
#define PEANUT_GB_USE_INTRINSICS    1
#define PEANUT_GB_IS_LITTLE_ENDIAN  1
#define PEANUT_GB_EXT_RAM           1
#define PEANUT_GB_DIRECT_ROM_READ(a) (active_rom[(a)])

static const uint8_t *active_rom = (const uint8_t *)GB_ROM_BASE;

static inline uint8_t audio_read(const uint16_t addr) {
    return gb_apu_read(addr);
}

static inline void audio_write(const uint16_t addr, const uint8_t val) {
    gb_apu_write(addr, val);
}

#include "peanut_gb.h"

/* 160x144 centered inside 320x180 */
#define GB_OFF_X ((SCREEN_W - LCD_WIDTH) / 2)   /* 80 */
#define GB_OFF_Y ((SCREEN_H - LCD_HEIGHT) / 2)  /* 18 */

typedef struct {
    const uint8_t *rom;
    int            slot_idx;
    char           title[16];
} RomSlot;

static RomSlot roms[GB_MAX_SLOTS];
static int num_roms = 0;

/* Place hot struct gb_s (~650 bytes: cpu_reg, counter, hram_io, oam) in 1-cycle on-chip BRAM!
 * Use 0x00000040 (non-NULL so GCC -O3 doesn't treat &gb as NULL UB).
 * Leaves ~3 KB (0x00000400..0x00000FF0) for the 1-cycle BRAM stack. */
_Static_assert(sizeof(struct gb_s) <= 960, "struct gb_s must fit in BRAM 0x40..0x400");
#define gb (*(struct gb_s *)0x00000040U)
static uint8_t gb_wram_buf[WRAM_SIZE];
static uint8_t gb_vram_buf[VRAM_SIZE];
static int active_slot = 0;

/* Per-slot 32 KB cartridge SRAM in fixed DDR3 (0x16000000..0x1607FFFF, 512 KB total)
 * Persists across returning to Ataegina Home and can be backed up/restored via xsdb. */
#define GB_SRAM_BASE ((uint8_t (*)[32768])0x16000000U)
#define cart_ram     GB_SRAM_BASE

/* Two selectable 4-shade palettes (index 0 = lightest, 3 = darkest) */
static const uint8_t PALETTES[2][4] = {
    /* 0: Classic DMG olive-green */
    { RGB332(6, 7, 1), RGB332(4, 6, 1), RGB332(2, 4, 1), RGB332(0, 2, 0) },
    /* 1: Game Boy Pocket crisp grayscale */
    { RGB332(7, 7, 3), RGB332(5, 5, 2), RGB332(2, 2, 1), RGB332(0, 0, 0) },
};
static int cur_palette = 0;

static uint8_t gb_rom_read(struct gb_s *g, const uint_fast32_t addr) {
    (void)g;
    return active_rom[addr];
}

static uint8_t gb_cart_ram_read(struct gb_s *g, const uint_fast32_t addr) {
    (void)g;
    return cart_ram[active_slot][addr & 0x7FFFU];
}

static void gb_cart_ram_write(struct gb_s *g, const uint_fast32_t addr, const uint8_t val) {
    (void)g;
    cart_ram[active_slot][addr & 0x7FFFU] = val;
}

static void gb_error(struct gb_s *g, const enum gb_error_e err, const uint16_t addr) {
    (void)g;
    (void)err;
    (void)addr;
}

static void lcd_draw_line(struct gb_s *g, const uint8_t *pixels, const uint_fast8_t line) {
    (void)g;
    if ((line & 7U) == 0U) {
        gb_apu_pump(96U);
    }
    const uint8_t *pal = PALETTES[cur_palette];
    volatile uint8_t *dst = VRAM + (GB_OFF_Y + (int)line) * SCREEN_W + GB_OFF_X;
    for (int x = 0; x < LCD_WIDTH; x += 4) {
        dst[x]     = pal[pixels[x] & 3U];
        dst[x + 1] = pal[pixels[x + 1] & 3U];
        dst[x + 2] = pal[pixels[x + 2] & 3U];
        dst[x + 3] = pal[pixels[x + 3] & 3U];
    }
}

static void scan_roms(void) {
    num_roms = 0;
    for (int i = 0; i < GB_MAX_SLOTS; i++) {
        uint32_t base = GB_ROM_BASE + (uint32_t)i * GB_SLOT_STRIDE;
        volatile const uint32_t *logo = (volatile const uint32_t *)(base + 0x104U);
        if (*logo != GB_LOGO_MAGIC) {
            continue;
        }
        RomSlot *s = &roms[num_roms];
        s->rom = (const uint8_t *)base;
        s->slot_idx = i;

        /* Extract internal cartridge title from header 0x134..0x142 */
        int len = 0;
        for (int c = 0; c < 15; c++) {
            uint8_t ch = s->rom[0x134 + c];
            if (ch == 0 || ch < 0x20 || ch > 0x7E) {
                break;
            }
            s->title[len++] = (char)ch;
        }
        /* Trim trailing spaces */
        while (len > 0 && s->title[len - 1] == ' ') {
            len--;
        }
        if (len == 0) {
            s->title[0] = 'G'; s->title[1] = 'B'; s->title[2] = ' ';
            s->title[3] = 'R'; s->title[4] = 'O'; s->title[5] = 'M';
            len = 6;
        }
        s->title[len] = '\0';
        num_roms++;
    }
}

static void draw_menu(int sel, int scroll) {
    gfx_clear(COL_BG);

    /* Top header bar */
    gfx_fill_rect(0, 0, SCREEN_W, 20, COL_BAR);
    gfx_hline(0, 20, SCREEN_W, COL_DIVIDER);
    gfx_draw_text_centered(SCREEN_W / 2, 6, "GAME BOY ROM SELECT", RGB332(4, 7, 1), 1);

    /* Visible list (up to 8 rows) */
    const int max_vis = 8;
    const int list_y = 28;
    const int row_h = 15;

    for (int r = 0; r < max_vis; r++) {
        int idx = scroll + r;
        if (idx >= num_roms) break;
        int y = list_y + r * row_h;
        if (idx == sel) {
            gfx_fill_rounded_rect(28, y, SCREEN_W - 56, 13, RGB332(1, 4, 1));
            gfx_draw_rounded_outline(28, y, SCREEN_W - 56, 13, 1, RGB332(4, 7, 1));
            gfx_draw_text(38, y + 3, ">", RGB332(7, 7, 3), 1);
            gfx_draw_text(50, y + 3, roms[idx].title, COL_WHITE, 1);
        } else {
            gfx_draw_text(50, y + 3, roms[idx].title, COL_TEXT_SUB, 1);
        }
    }

    /* Bottom controls bar */
    gfx_fill_rect(0, 160, SCREEN_W, 20, COL_BAR);
    gfx_hline(0, 160, SCREEN_W, COL_DIVIDER);
    gfx_draw_text_centered(SCREEN_W / 2, 167, "W/S:MOVE  ENTER:PLAY  BKSP:HOME", COL_TEXT_DIM, 1);
}

static int run_rom_menu(int initial_sel) {
    int sel = initial_sel;
    if (sel < 0 || sel >= num_roms) sel = 0;
    int scroll = 0;
    const int max_vis = 8;
    if (sel >= max_vis) scroll = sel - max_vis + 1;

    draw_menu(sel, scroll);

    /* Wait for key release before accepting menu input */
    while (kbd_read() & (KBD_ENTER | KBD_USE | KBD_ESC)) {}

    uint32_t prev_k = 0;
    uint32_t prev_b = BUTTONS & 0x7U;

    while (1) {
        uint32_t k = kbd_read();
        uint32_t b = BUTTONS & 0x7U;
        uint32_t kd = k & ~prev_k;
        uint32_t bd = b & ~prev_b;
        prev_k = k;
        prev_b = b;

        if (kd & KBD_HOME) {
            kbd_return_home();
        }
        if ((kd & KBD_UP) || (bd & 0x1U)) {
            sel = (sel - 1 + num_roms) % num_roms;
            if (sel < scroll) scroll = sel;
            if (sel >= scroll + max_vis) scroll = sel - max_vis + 1;
            draw_menu(sel, scroll);
        } else if ((kd & KBD_DOWN) || (bd & 0x4U)) {
            sel = (sel + 1) % num_roms;
            if (sel < scroll) scroll = sel;
            if (sel >= scroll + max_vis) scroll = sel - max_vis + 1;
            draw_menu(sel, scroll);
        } else if ((kd & (KBD_ENTER | KBD_USE)) || (bd & 0x2U)) {
            return sel;
        }
    }
}

static void draw_bezel(void) {
    uint8_t bg     = RGB332(1, 1, 1);
    uint8_t frame  = RGB332(2, 2, 2);
    uint8_t accent = RGB332(5, 0, 1);
    uint8_t led    = RGB332(7, 1, 0);

    gfx_clear(bg);

    int bx0 = GB_OFF_X - 10;
    int by0 = GB_OFF_Y - 8;
    int bx1 = GB_OFF_X + LCD_WIDTH + 10;
    int by1 = GB_OFF_Y + LCD_HEIGHT + 8;

    for (int y = by0; y < by1; y++) {
        volatile uint8_t *row = VRAM + y * SCREEN_W;
        for (int x = bx0; x < bx1; x++) {
            if (x < GB_OFF_X || x >= GB_OFF_X + LCD_WIDTH ||
                y < GB_OFF_Y || y >= GB_OFF_Y + LCD_HEIGHT) {
                row[x] = frame;
            }
        }
    }

    for (int x = bx0 + 4; x < bx1 - 4; x++) {
        VRAM[(by0 + 2) * SCREEN_W + x] = accent;
    }

    for (int dy = 0; dy < 3; dy++) {
        for (int dx = 0; dx < 3; dx++) {
            VRAM[(GB_OFF_Y + 40 + dy) * SCREEN_W + (bx0 + 3 + dx)] = led;
        }
    }
}

static void run_emulator(int rom_idx) {
    active_rom  = roms[rom_idx].rom;
    active_slot = roms[rom_idx].slot_idx;

    draw_bezel();

    memset(&gb, 0, sizeof(gb));
    memset(gb_wram_buf, 0, sizeof(gb_wram_buf));
    memset(gb_vram_buf, 0, sizeof(gb_vram_buf));
    gb.wram = gb_wram_buf;
    gb.vram = gb_vram_buf;

    enum gb_init_error_e ret = gb_init(&gb, gb_rom_read, gb_cart_ram_read, gb_cart_ram_write, gb_error, NULL);
    if (ret != GB_INIT_NO_ERROR) {
        gfx_fill_rect(GB_OFF_X, GB_OFF_Y, LCD_WIDTH, LCD_HEIGHT, RGB332(3, 0, 0));
        gfx_draw_text_centered(SCREEN_W / 2, SCREEN_H / 2 - 4, "INVALID GB ROM", COL_WHITE, 1);
        while (1) {
            uint32_t k = kbd_read();
            if (k & KBD_HOME) kbd_return_home();
            if ((k & KBD_ESC) && num_roms > 1) return;
        }
    }

    gb_init_lcd(&gb, lcd_draw_line);
    gb.direct.frame_skip = 1; /* 2x faster rendering (30 FPS LCD, 100% CPU speed); toggle with Y */

    audio_pcm_init();
    gb_apu_reset();

    uint32_t prev_k = kbd_read();
    uint32_t last_frame_ms = TIMER_MS;

    while (1) {
        uint32_t k = kbd_read();
        uint32_t btn = BUTTONS & 0x7U;

        if ((k & KBD_HOME) && !(prev_k & KBD_HOME)) {
            audio_pcm_disable();
            kbd_return_home();
        }
        if ((k & KBD_ESC) && !(prev_k & KBD_ESC) && num_roms > 1) {
            audio_pcm_disable();
            return; /* Return to ROM selector */
        }
        if ((k & KBD_TAB) && !(prev_k & KBD_TAB)) {
            cur_palette ^= 1;
        }
        if ((k & KBD_YES) && !(prev_k & KBD_YES)) {
            gb.direct.frame_skip ^= 1;
        }
        if ((k & KBD_RESET) && !(prev_k & KBD_RESET)) {
            gb_reset(&gb);
        }
        prev_k = k;

        /* Peanut-GB joypad_bits: 0 = pressed, 1 = released */
        gb.direct.joypad_bits.up     = !(k & KBD_UP);
        gb.direct.joypad_bits.down   = !(k & KBD_DOWN);
        gb.direct.joypad_bits.left   = !((k & KBD_LEFT)  || (btn & 0x1U));
        gb.direct.joypad_bits.right  = !((k & KBD_RIGHT) || (btn & 0x4U));
        gb.direct.joypad_bits.a      = !((k & KBD_USE)   || (btn & 0x2U));
        gb.direct.joypad_bits.b      = !(k & KBD_FIRE);
        gb.direct.joypad_bits.start  = !(k & KBD_ENTER);
        gb.direct.joypad_bits.select = !(k & KBD_RUN);

        gb_run_frame(&gb);
        gb_apu_pump(896U);

        /* Pace to ~60 FPS (16 ms/frame) if running faster than real time */
        while ((uint32_t)(TIMER_MS - last_frame_ms) < 16U) {
            gb_apu_pump(256U);
        }
        last_frame_ms = TIMER_MS;
    }
}

static void __attribute__((noinline, noreturn, used)) gb_main(void) {
    scan_roms();

    if (num_roms == 0) {
        gfx_clear(COL_BG);
        gfx_draw_text_centered(SCREEN_W / 2, 76, "NO .GB ROMS LOADED", COL_RED, 1);
        gfx_draw_text_centered(SCREEN_W / 2, 92, "LOAD AT 0x14000000", COL_TEXT_SUB, 1);
        gfx_draw_text_centered(SCREEN_W / 2, 164, "BACKSPACE: HOME", COL_TEXT_DIM, 1);
        while (1) {
            if (kbd_read() & KBD_HOME) {
                kbd_return_home();
            }
        }
    }

    int sel = 0;
    while (1) {
        if (num_roms > 1) {
            sel = run_rom_menu(sel);
        }
        run_emulator(sel);
    }
}

int main(void) {
    /* Pivot stack into 4 KB 1-cycle on-chip BRAM (0x00000FF0) to eliminate DDR3 stack stalls */
    __asm__ volatile (
        "li sp, 0x00000FF0\n"
        "j gb_main\n"
    );
    __builtin_unreachable();
}
