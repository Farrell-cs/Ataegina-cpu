#ifndef GUI_GFX_H
#define GUI_GFX_H

#include <stdint.h>

#define VRAM      ((volatile uint8_t *)0x80000000)
#define BUTTONS   (*(volatile uint32_t *)0x80010000)
#define TIMER_MS  (*(volatile uint32_t *)0x80010004)

#define SCREEN_W  320
#define SCREEN_H  180

/* RGB332 helper: r in 0..7, g in 0..7, b in 0..3 */
#define RGB332(r, g, b) ((uint8_t)((((r) & 7) << 5) | (((g) & 7) << 2) | ((b) & 3)))

/* Switch Dark-Mode Palette (RGB332) */
#define COL_BG          RGB332(1, 1, 1)   /* Deep charcoal-slate */
#define COL_BAR         RGB332(1, 1, 2)   /* Slightly lighter navy-charcoal */
#define COL_DIVIDER     RGB332(2, 2, 2)   /* Subtle divider */
#define COL_CARD_BG     RGB332(2, 2, 2)   /* Card frame base */
#define COL_CARD_DIM    RGB332(1, 1, 1)   /* Dimmed card border */
#define COL_WHITE       RGB332(7, 7, 3)   /* Pure white */
#define COL_TEXT_SUB    RGB332(5, 5, 2)   /* Muted silver */
#define COL_TEXT_DIM    RGB332(3, 3, 2)   /* Dim gray */
#define COL_CYAN_HI     RGB332(0, 7, 3)   /* Bright Switch cyan */
#define COL_CYAN_LO     RGB332(0, 5, 3)   /* Mid cyan (for pulse) */
#define COL_GREEN       RGB332(1, 7, 1)   /* Ready badge */
#define COL_AMBER       RGB332(7, 5, 0)   /* Empty/warning badge */
#define COL_RED         RGB332(7, 1, 0)   /* Error / accent red */
#define COL_BLACK       RGB332(0, 0, 0)

/* Game IDs for built-in card art */
enum {
    ICON_DOOM = 0,
    ICON_GBC,
    ICON_GAMEBOY,
    ICON_MUSIC,
    ICON_BAD_APPLE,
    ICON_RAYCAST,
    ICON_MANDELBROT,
    ICON_PONG
};

void gfx_clear(uint8_t color);
void gfx_put_pixel(int x, int y, uint8_t color);
void gfx_hline(int x, int y, int w, uint8_t color);
void gfx_vline(int x, int y, int h, uint8_t color);
void gfx_fill_rect(int x, int y, int w, int h, uint8_t color);
void gfx_draw_rect_outline(int x, int y, int w, int h, int thickness, uint8_t color);
void gfx_fill_rounded_rect(int x, int y, int w, int h, uint8_t color);
void gfx_draw_rounded_outline(int x, int y, int w, int h, int thickness, uint8_t color);

void gfx_draw_char(int x, int y, char c, uint8_t fg, int scale);
void gfx_draw_text(int x, int y, const char *str, uint8_t fg, int scale);
void gfx_draw_text_centered(int cx, int y, const char *str, uint8_t fg, int scale);

void gfx_draw_card_icon(int icon_id, int x, int y, int w, int h, int dimmed);

#endif /* GUI_GFX_H */
