#ifndef ATAEGINA_GBC_UI_H
#define ATAEGINA_GBC_UI_H

#include <stdint.h>

#define VRAM       ((volatile uint8_t *)0x80000000U)
#define SCREEN_W   320
#define SCREEN_H   180

/* 160x144 Game Boy Color LCD viewport centered in 320x180 */
#define GBC_LCD_W  160
#define GBC_LCD_H  144
#define GBC_LCD_X  80
#define GBC_LCD_Y  10

/* RGB332 helper: r in 0..7, g in 0..7, b in 0..3 */
#define RGB332(r, g, b) ((uint8_t)((((r) & 7U) << 5) | (((g) & 7U) << 2) | ((b) & 3U)))

/* Draw the full Pokemon Pikachu Yellow Edition Game Boy Color bezel */
void gbc_ui_draw_bezel(int led_on);

/* Update only the glowing POWER LED dot on the Pokeball indicator */
void gbc_ui_set_power_led(int led_bright);

/* Draw a crisp error / no-cartridge prompt inside the 160x144 LCD viewport */
void gbc_ui_draw_no_cart(void);

/* Draw a brief controls overlay or message inside the 160x144 LCD viewport */
void gbc_ui_draw_error(const char *line1, const char *line2);

/* Draw small 5x7 text inside the LCD or bezel */
void gbc_ui_draw_text(int x, int y, const char *str, uint8_t fg, int scale);
void gbc_ui_draw_text_centered(int cx, int y, const char *str, uint8_t fg, int scale);

#endif /* ATAEGINA_GBC_UI_H */
