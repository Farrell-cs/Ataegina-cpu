#include "gbc_ui.h"

#define COL_SHELL_YELLOW  RGB332(7, 6, 0)
#define COL_SHELL_GOLD    RGB332(6, 4, 0)
#define COL_SHELL_DARK    RGB332(4, 3, 0)
#define COL_SHELL_HI      RGB332(7, 7, 1)

#define COL_BEZEL_BLACK   RGB332(0, 0, 0)
#define COL_BEZEL_RIM     RGB332(2, 2, 1)
#define COL_BEZEL_INNER   RGB332(1, 1, 1)

#define COL_WHITE         RGB332(7, 7, 3)
#define COL_SILVER        RGB332(5, 5, 2)
#define COL_GRAY          RGB332(3, 3, 2)
#define COL_BLACK         RGB332(0, 0, 0)

#define COL_RED           RGB332(7, 0, 0)
#define COL_RED_HI        RGB332(7, 3, 1)
#define COL_LED_BRIGHT    RGB332(7, 2, 2)
#define COL_LED_DIM       RGB332(4, 0, 1)

#define BEZEL_X 24
#define BEZEL_Y 3
#define BEZEL_W 272
#define BEZEL_H 169

#define POKEBALL_CX 51
#define POKEBALL_CY 36
#define POKEBALL_R  11

static const uint8_t FONT5X7[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x5F, 0x00, 0x00},
    {0x00, 0x07, 0x00, 0x07, 0x00},
    {0x14, 0x7F, 0x14, 0x7F, 0x14},
    {0x24, 0x2A, 0x7F, 0x2A, 0x12},
    {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x55, 0x22, 0x50},
    {0x00, 0x05, 0x03, 0x00, 0x00},
    {0x00, 0x1C, 0x22, 0x41, 0x00},
    {0x00, 0x41, 0x22, 0x1C, 0x00},
    {0x14, 0x08, 0x3E, 0x08, 0x14},
    {0x08, 0x08, 0x3E, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00},
    {0x08, 0x08, 0x08, 0x08, 0x08},
    {0x00, 0x60, 0x60, 0x00, 0x00},
    {0x20, 0x10, 0x08, 0x04, 0x02},
    {0x3E, 0x51, 0x49, 0x45, 0x3E},
    {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46},
    {0x21, 0x41, 0x45, 0x4B, 0x31},
    {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3C, 0x4A, 0x49, 0x49, 0x30},
    {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36},
    {0x06, 0x49, 0x49, 0x29, 0x1E},
    {0x00, 0x36, 0x36, 0x00, 0x00},
    {0x00, 0x56, 0x36, 0x00, 0x00},
    {0x08, 0x14, 0x22, 0x41, 0x00},
    {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08},
    {0x02, 0x01, 0x51, 0x09, 0x06},
    {0x32, 0x49, 0x79, 0x41, 0x3E},
    {0x7E, 0x11, 0x11, 0x11, 0x7E},
    {0x7F, 0x49, 0x49, 0x49, 0x36},
    {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C},
    {0x7F, 0x49, 0x49, 0x49, 0x41},
    {0x7F, 0x09, 0x09, 0x09, 0x01},
    {0x3E, 0x41, 0x49, 0x49, 0x7A},
    {0x7F, 0x08, 0x08, 0x08, 0x7F},
    {0x00, 0x41, 0x7F, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01},
    {0x7F, 0x08, 0x14, 0x22, 0x41},
    {0x7F, 0x40, 0x40, 0x40, 0x40},
    {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    {0x7F, 0x04, 0x08, 0x10, 0x7F},
    {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06},
    {0x3E, 0x41, 0x51, 0x21, 0x5E},
    {0x7F, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31},
    {0x01, 0x01, 0x7F, 0x01, 0x01},
    {0x3F, 0x40, 0x40, 0x40, 0x3F},
    {0x1F, 0x20, 0x40, 0x20, 0x1F},
    {0x3F, 0x40, 0x38, 0x40, 0x3F},
    {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x07, 0x08, 0x70, 0x08, 0x07},
    {0x61, 0x51, 0x49, 0x45, 0x43},
    {0x00, 0x7F, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20},
    {0x00, 0x41, 0x41, 0x7F, 0x00},
    {0x04, 0x02, 0x01, 0x02, 0x04},
    {0x40, 0x40, 0x40, 0x40, 0x40},
};

typedef struct {
    char ch;
    uint8_t rows[9];
} BoldGlyph;

static const BoldGlyph WORDMARK_GLYPHS[] = {
    {'G', {0x3E, 0x63, 0x60, 0x60, 0x6F, 0x63, 0x63, 0x63, 0x3E}},
    {'A', {0x1C, 0x36, 0x63, 0x63, 0x7F, 0x63, 0x63, 0x63, 0x63}},
    {'M', {0x63, 0x77, 0x7F, 0x6B, 0x63, 0x63, 0x63, 0x63, 0x63}},
    {'E', {0x7F, 0x7F, 0x60, 0x60, 0x7C, 0x60, 0x60, 0x7F, 0x7F}},
    {'C', {0x3E, 0x7F, 0x63, 0x60, 0x60, 0x60, 0x63, 0x7F, 0x3E}},
    {'H', {0x63, 0x63, 0x63, 0x63, 0x7F, 0x63, 0x63, 0x63, 0x63}},
    {'U', {0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x3E}},
    {'D', {0x7C, 0x66, 0x63, 0x63, 0x63, 0x63, 0x63, 0x66, 0x7C}},
    {'O', {0x3E, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x3E}},
    {'L', {0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x7F, 0x7F}},
    {'R', {0x7E, 0x7F, 0x63, 0x63, 0x7E, 0x6C, 0x66, 0x63, 0x63}},
};

static inline void put_px(int x, int y, uint8_t col) {
    if ((unsigned)x < SCREEN_W && (unsigned)y < SCREEN_H) {
        VRAM[y * SCREEN_W + x] = col;
    }
}

static void fill_rect(int x, int y, int w, int h, uint8_t col) {
    if (w <= 0 || h <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    for (int j = y0; j < y1; j++) {
        volatile uint8_t *row = VRAM + j * SCREEN_W;
        for (int i = x0; i < x1; i++) {
            row[i] = col;
        }
    }
}

static void hline(int x, int y, int w, uint8_t col) {
    if (y < 0 || y >= SCREEN_H || w <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int x1 = x + w;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    volatile uint8_t *row = VRAM + y * SCREEN_W;
    for (int i = x0; i < x1; i++) {
        row[i] = col;
    }
}

static void vline(int x, int y, int h, uint8_t col) {
    if (x < 0 || x >= SCREEN_W || h <= 0) return;
    int y0 = (y < 0) ? 0 : y;
    int y1 = y + h;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    for (int j = y0; j < y1; j++) {
        VRAM[j * SCREEN_W + x] = col;
    }
}

void gbc_ui_draw_text(int x, int y, const char *str, uint8_t fg, int scale) {
    int step = 6 * scale;
    while (*str) {
        char c = *str++;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c < 0x20 || c > 0x5F) c = '?';
        const uint8_t *glyph = FONT5X7[c - 0x20];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (1U << row)) {
                    if (scale == 1) {
                        put_px(x + col, y + row, fg);
                    } else {
                        fill_rect(x + col * scale, y + row * scale, scale, scale, fg);
                    }
                }
            }
        }
        x += step;
    }
}

void gbc_ui_draw_text_centered(int cx, int y, const char *str, uint8_t fg, int scale) {
    int n = 0;
    while (str[n]) n++;
    if (n == 0) return;
    int w = (n * 6 - 1) * scale;
    gbc_ui_draw_text(cx - w / 2, y, str, fg, scale);
}

static void draw_shell_key_badge(int cx, int y, const char *btn, const char *key) {
    int bx = cx - 9;
    hline(bx + 1,  y,      17, COL_SHELL_GOLD);
    vline(bx,      y + 1,  17, COL_SHELL_GOLD);
    hline(bx + 1,  y + 18, 17, COL_SHELL_HI);
    vline(bx + 18, y + 1,  17, COL_SHELL_HI);

    gbc_ui_draw_text_centered(cx, y + 2,  btn, COL_SHELL_DARK, 1);
    gbc_ui_draw_text_centered(cx, y + 10, key, COL_SHELL_GOLD, 1);
}

static void draw_bold_char(int x, int y, char c, uint8_t col, int italic) {
    for (unsigned g = 0; g < sizeof(WORDMARK_GLYPHS) / sizeof(WORDMARK_GLYPHS[0]); g++) {
        if (WORDMARK_GLYPHS[g].ch == c) {
            for (int r = 0; r < 9; r++) {
                int slant = italic ? ((8 - r) / 4) : 0;
                uint8_t bits = WORDMARK_GLYPHS[g].rows[r];
                for (int k = 0; k < 7; k++) {
                    if (bits & (1U << (6 - k))) {
                        put_px(x + k + slant, y + r, col);
                    }
                }
            }
            return;
        }
    }
}

static void draw_gbc_wordmark(int cx, int y) {
    static const char TEXT[] = "GAMECHUD COLOR";
    const uint8_t colors[14] = {
        COL_SILVER, COL_SILVER, COL_SILVER, COL_SILVER,
        COL_SILVER, COL_SILVER, COL_SILVER, COL_SILVER, COL_BLACK,
        RGB332(7, 1, 2),
        RGB332(3, 1, 3),
        RGB332(2, 6, 0),
        RGB332(7, 6, 0),
        RGB332(0, 5, 3),
    };
    const int y_off[14] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, -1, 1, 0};

    int x = cx - 55;
    for (int i = 0; i < 14; i++) {
        if (TEXT[i] != ' ') {
            draw_bold_char(x, y + y_off[i], TEXT[i], colors[i], i < 8);
        }
        x += (i == 8) ? 6 : 8;
    }
}

void gbc_ui_set_power_led(int led_bright) {
    int lx = POKEBALL_CX;
    int ly = POKEBALL_CY;
    uint8_t outer = led_bright ? COL_LED_BRIGHT : COL_LED_DIM;
    uint8_t core  = led_bright ? COL_WHITE      : COL_RED;
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= 1) {
                put_px(lx + dx, ly + dy, core);
            } else if (d2 <= 4) {
                put_px(lx + dx, ly + dy, outer);
            }
        }
    }
}

static void draw_pokeball_power(int led_bright) {
    for (int dy = -POKEBALL_R; dy <= POKEBALL_R; dy++) {
        for (int dx = -POKEBALL_R; dx <= POKEBALL_R; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > POKEBALL_R * POKEBALL_R) continue;
            uint8_t col;
            if (d2 <= 10 || dy == 0) {
                col = COL_BLACK;
            } else if (dy < 0) {
                int h2 = (dx + 3) * (dx + 3) + (dy + 5) * (dy + 5);
                if (h2 <= 1) {
                    col = COL_WHITE;
                } else if (h2 <= 5) {
                    col = COL_RED_HI;
                } else {
                    col = COL_RED;
                }
            } else {
                col = (d2 >= (POKEBALL_R - 2) * (POKEBALL_R - 2)) ? COL_SILVER : COL_WHITE;
            }
            put_px(POKEBALL_CX + dx, POKEBALL_CY + dy, col);
        }
    }
    gbc_ui_set_power_led(led_bright);
    gbc_ui_draw_text_centered(POKEBALL_CX, POKEBALL_CY + POKEBALL_R + 4, "POWER", COL_GRAY, 1);
}

void gbc_ui_draw_bezel(int led_on) {
    fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_SHELL_YELLOW);

    vline(0, 0, SCREEN_H, COL_SHELL_HI);
    vline(1, 0, SCREEN_H, COL_SHELL_HI);
    vline(SCREEN_W - 2, 0, SCREEN_H, COL_SHELL_GOLD);
    vline(SCREEN_W - 1, 0, SCREEN_H, COL_SHELL_DARK);
    hline(0, 0, SCREEN_W, COL_SHELL_HI);
    hline(0, SCREEN_H - 1, SCREEN_W, COL_SHELL_GOLD);

    fill_rect(148, 0, 24, 3, COL_BEZEL_INNER);

    fill_rect(BEZEL_X + 4, BEZEL_Y,     BEZEL_W - 8, 1, COL_SHELL_GOLD);
    fill_rect(BEZEL_X + 2, BEZEL_Y + 1, BEZEL_W - 4, 1, COL_BEZEL_RIM);
    fill_rect(BEZEL_X + 1, BEZEL_Y + 2, BEZEL_W - 2, 2, COL_BEZEL_BLACK);
    fill_rect(BEZEL_X,     BEZEL_Y + 4, BEZEL_W,     BEZEL_H - 12, COL_BEZEL_BLACK);

    for (int row = 0; row < 8; row++) {
        int inset = (row * row) / 4;
        hline(BEZEL_X + inset, BEZEL_Y + BEZEL_H - 8 + row, BEZEL_W - 2 * inset, COL_BEZEL_BLACK);
        put_px(BEZEL_X + inset, BEZEL_Y + BEZEL_H - 8 + row, COL_BEZEL_RIM);
        put_px(BEZEL_X + BEZEL_W - inset - 1, BEZEL_Y + BEZEL_H - 8 + row, COL_BEZEL_RIM);
    }

    vline(BEZEL_X, BEZEL_Y + 4, BEZEL_H - 12, COL_BEZEL_RIM);
    vline(BEZEL_X + BEZEL_W - 1, BEZEL_Y + 4, BEZEL_H - 12, COL_BEZEL_RIM);

    fill_rect(134, 174, 52, 4, COL_SHELL_GOLD);
    hline(135, 173, 50, COL_SHELL_GOLD);
    hline(135, 178, 50, COL_SHELL_HI);

    draw_shell_key_badge(12, 20,  "A",  "SPC");
    draw_shell_key_badge(12, 46,  "B",  "F/J");
    draw_shell_key_badge(12, 72,  "ST", "ENT");
    draw_shell_key_badge(12, 98,  "SL", "TAB");

    draw_shell_key_badge(307, 20, "RST", "R");
    draw_shell_key_badge(307, 46, "FSK", "1");
    draw_shell_key_badge(307, 72, "HOM", "BKS");

    draw_pokeball_power(led_on);
    draw_gbc_wordmark(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + GBC_LCD_H + 4);

    fill_rect(GBC_LCD_X - 2, GBC_LCD_Y - 2, GBC_LCD_W + 4, GBC_LCD_H + 4, COL_BEZEL_INNER);
    fill_rect(GBC_LCD_X - 1, GBC_LCD_Y - 1, GBC_LCD_W + 2, GBC_LCD_H + 2, COL_BLACK);
    fill_rect(GBC_LCD_X, GBC_LCD_Y, GBC_LCD_W, GBC_LCD_H, COL_WHITE);
}

void gbc_ui_draw_no_cart(void) {
    fill_rect(GBC_LCD_X, GBC_LCD_Y, GBC_LCD_W, GBC_LCD_H, RGB332(7, 7, 3));

    fill_rect(GBC_LCD_X, GBC_LCD_Y, GBC_LCD_W, 22, RGB332(1, 1, 2));
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 7, "ATAEGINA GBC", RGB332(7, 7, 0), 1);

    int cx = GBC_LCD_X + GBC_LCD_W / 2 - 18;
    int cy = GBC_LCD_Y + 30;
    fill_rect(cx, cy, 36, 34, RGB332(2, 2, 2));
    fill_rect(cx + 2, cy + 2, 32, 4, RGB332(4, 4, 2));
    fill_rect(cx + 4, cy + 10, 28, 18, RGB332(7, 5, 0));
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, cy + 16, ".GBC", RGB332(0, 0, 0), 1);

    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 72, "NO CARTRIDGE", RGB332(7, 0, 0), 1);
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 86, "PLACE .GBC ROM IN", RGB332(1, 1, 1), 1);
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 96, "FIRMWARE/GBC/", RGB332(0, 3, 2), 1);
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 108, "ADDR: 0X13800000", RGB332(2, 2, 2), 1);

    fill_rect(GBC_LCD_X, GBC_LCD_Y + GBC_LCD_H - 16, GBC_LCD_W, 16, RGB332(6, 6, 2));
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + GBC_LCD_H - 11, "BKSP: RETURN HOME", RGB332(1, 1, 1), 1);
}

void gbc_ui_draw_error(const char *line1, const char *line2) {
    fill_rect(GBC_LCD_X, GBC_LCD_Y, GBC_LCD_W, GBC_LCD_H, RGB332(2, 0, 0));
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 46, "GBC ERROR", COL_WHITE, 1);
    if (line1) gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 66, line1, RGB332(7, 7, 0), 1);
    if (line2) gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 80, line2, COL_SILVER, 1);
    gbc_ui_draw_text_centered(GBC_LCD_X + GBC_LCD_W / 2, GBC_LCD_Y + 118, "BKSP: HOME  R: RESET", COL_WHITE, 1);
}