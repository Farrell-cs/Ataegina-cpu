#include "gfx.h"

/* Compact 5x7 ASCII bitmap font (columns 0..4, LSB = top row, 7 bits high)
 * Covers printable ASCII 0x20 (' ') through 0x5F ('_') - lowercase auto-mapped to upper. */
static const uint8_t FONT5X7[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, /* 0x20 ' ' */
    {0x00, 0x00, 0x5F, 0x00, 0x00}, /* 0x21 '!' */
    {0x00, 0x07, 0x00, 0x07, 0x00}, /* 0x22 '"' */
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* 0x23 '#' */
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* 0x24 '$' */
    {0x23, 0x13, 0x08, 0x64, 0x62}, /* 0x25 '%' */
    {0x36, 0x49, 0x55, 0x22, 0x50}, /* 0x26 '&' */
    {0x00, 0x05, 0x03, 0x00, 0x00}, /* 0x27 ''' */
    {0x00, 0x1C, 0x22, 0x41, 0x00}, /* 0x28 '(' */
    {0x00, 0x41, 0x22, 0x1C, 0x00}, /* 0x29 ')' */
    {0x14, 0x08, 0x3E, 0x08, 0x14}, /* 0x2A '*' */
    {0x08, 0x08, 0x3E, 0x08, 0x08}, /* 0x2B '+' */
    {0x00, 0x50, 0x30, 0x00, 0x00}, /* 0x2C ',' */
    {0x08, 0x08, 0x08, 0x08, 0x08}, /* 0x2D '-' */
    {0x00, 0x60, 0x60, 0x00, 0x00}, /* 0x2E '.' */
    {0x20, 0x10, 0x08, 0x04, 0x02}, /* 0x2F '/' */
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* 0x30 '0' */
    {0x00, 0x42, 0x7F, 0x40, 0x00}, /* 0x31 '1' */
    {0x42, 0x61, 0x51, 0x49, 0x46}, /* 0x32 '2' */
    {0x21, 0x41, 0x45, 0x4B, 0x31}, /* 0x33 '3' */
    {0x18, 0x14, 0x12, 0x7F, 0x10}, /* 0x34 '4' */
    {0x27, 0x45, 0x45, 0x45, 0x39}, /* 0x35 '5' */
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* 0x36 '6' */
    {0x01, 0x71, 0x09, 0x05, 0x03}, /* 0x37 '7' */
    {0x36, 0x49, 0x49, 0x49, 0x36}, /* 0x38 '8' */
    {0x06, 0x49, 0x49, 0x29, 0x1E}, /* 0x39 '9' */
    {0x00, 0x36, 0x36, 0x00, 0x00}, /* 0x3A ':' */
    {0x00, 0x56, 0x36, 0x00, 0x00}, /* 0x3B ';' */
    {0x08, 0x14, 0x22, 0x41, 0x00}, /* 0x3C '<' */
    {0x14, 0x14, 0x14, 0x14, 0x14}, /* 0x3D '=' */
    {0x00, 0x41, 0x22, 0x14, 0x08}, /* 0x3E '>' */
    {0x02, 0x01, 0x51, 0x09, 0x06}, /* 0x3F '?' */
    {0x32, 0x49, 0x79, 0x41, 0x3E}, /* 0x40 '@' */
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* 0x41 'A' */
    {0x7F, 0x49, 0x49, 0x49, 0x36}, /* 0x42 'B' */
    {0x3E, 0x41, 0x41, 0x41, 0x22}, /* 0x43 'C' */
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* 0x44 'D' */
    {0x7F, 0x49, 0x49, 0x49, 0x41}, /* 0x45 'E' */
    {0x7F, 0x09, 0x09, 0x09, 0x01}, /* 0x46 'F' */
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* 0x47 'G' */
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* 0x48 'H' */
    {0x00, 0x41, 0x7F, 0x41, 0x00}, /* 0x49 'I' */
    {0x20, 0x40, 0x41, 0x3F, 0x01}, /* 0x4A 'J' */
    {0x7F, 0x08, 0x14, 0x22, 0x41}, /* 0x4B 'K' */
    {0x7F, 0x40, 0x40, 0x40, 0x40}, /* 0x4C 'L' */
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* 0x4D 'M' */
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* 0x4E 'N' */
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* 0x4F 'O' */
    {0x7F, 0x09, 0x09, 0x09, 0x06}, /* 0x50 'P' */
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* 0x51 'Q' */
    {0x7F, 0x09, 0x19, 0x29, 0x46}, /* 0x52 'R' */
    {0x46, 0x49, 0x49, 0x49, 0x31}, /* 0x53 'S' */
    {0x01, 0x01, 0x7F, 0x01, 0x01}, /* 0x54 'T' */
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* 0x55 'U' */
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* 0x56 'V' */
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* 0x57 'W' */
    {0x63, 0x14, 0x08, 0x14, 0x63}, /* 0x58 'X' */
    {0x07, 0x08, 0x70, 0x08, 0x07}, /* 0x59 'Y' */
    {0x61, 0x51, 0x49, 0x45, 0x43}, /* 0x5A 'Z' */
    {0x00, 0x7F, 0x41, 0x41, 0x00}, /* 0x5B '[' */
    {0x02, 0x04, 0x08, 0x10, 0x20}, /* 0x5C '\' */
    {0x00, 0x41, 0x41, 0x7F, 0x00}, /* 0x5D ']' */
    {0x04, 0x02, 0x01, 0x02, 0x04}, /* 0x5E '^' */
    {0x40, 0x40, 0x40, 0x40, 0x40}, /* 0x5F '_' */
};

static uint8_t dim_color(uint8_t c) {
    uint8_t r = (uint8_t)((c >> 5) & 7);
    uint8_t g = (uint8_t)((c >> 2) & 7);
    uint8_t b = (uint8_t)(c & 3);
    return RGB332(r >> 1, g >> 1, b >> 1);
}

void gfx_clear(uint8_t color) {
    volatile uint8_t *p = VRAM;
    volatile uint8_t *end = VRAM + (SCREEN_W * SCREEN_H);
    while (p < end) {
        p[0] = color; p[1] = color; p[2] = color; p[3] = color;
        p[4] = color; p[5] = color; p[6] = color; p[7] = color;
        p += 8;
    }
}

void gfx_put_pixel(int x, int y, uint8_t color) {
    if ((unsigned)x < SCREEN_W && (unsigned)y < SCREEN_H) {
        VRAM[y * SCREEN_W + x] = color;
    }
}

void gfx_hline(int x, int y, int w, uint8_t color) {
    if (y < 0 || y >= SCREEN_H || w <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int x1 = x + w;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    volatile uint8_t *row = VRAM + y * SCREEN_W;
    for (int i = x0; i < x1; i++) {
        row[i] = color;
    }
}

void gfx_vline(int x, int y, int h, uint8_t color) {
    if (x < 0 || x >= SCREEN_W || h <= 0) return;
    int y0 = (y < 0) ? 0 : y;
    int y1 = y + h;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    for (int j = y0; j < y1; j++) {
        VRAM[j * SCREEN_W + x] = color;
    }
}

void gfx_fill_rect(int x, int y, int w, int h, uint8_t color) {
    if (w <= 0 || h <= 0) return;
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    for (int j = y0; j < y1; j++) {
        volatile uint8_t *p = VRAM + j * SCREEN_W + x0;
        volatile uint8_t *end = VRAM + j * SCREEN_W + x1;
        while (p + 8 <= end) {
            p[0] = color; p[1] = color; p[2] = color; p[3] = color;
            p[4] = color; p[5] = color; p[6] = color; p[7] = color;
            p += 8;
        }
        while (p < end) {
            *p++ = color;
        }
    }
}

void gfx_draw_rect_outline(int x, int y, int w, int h, int thickness, uint8_t color) {
    for (int t = 0; t < thickness; t++) {
        gfx_hline(x + t, y + t, w - 2 * t, color);
        gfx_hline(x + t, y + h - 1 - t, w - 2 * t, color);
        gfx_vline(x + t, y + t, h - 2 * t, color);
        gfx_vline(x + w - 1 - t, y + t, h - 2 * t, color);
    }
}

void gfx_fill_rounded_rect(int x, int y, int w, int h, uint8_t color) {
    if (w < 6 || h < 6) {
        gfx_fill_rect(x, y, w, h, color);
        return;
    }
    gfx_hline(x + 2, y, w - 4, color);
    gfx_hline(x + 1, y + 1, w - 2, color);
    gfx_fill_rect(x, y + 2, w, h - 4, color);
    gfx_hline(x + 1, y + h - 2, w - 2, color);
    gfx_hline(x + 2, y + h - 1, w - 4, color);
}

void gfx_draw_rounded_outline(int x, int y, int w, int h, int thickness, uint8_t color) {
    for (int t = 0; t < thickness; t++) {
        int rx = x + t;
        int ry = y + t;
        int rw = w - 2 * t;
        int rh = h - 2 * t;
        if (rw <= 4 || rh <= 4) break;
        gfx_hline(rx + 2, ry, rw - 4, color);
        gfx_hline(rx + 2, ry + rh - 1, rw - 4, color);
        gfx_vline(rx, ry + 2, rh - 4, color);
        gfx_vline(rx + rw - 1, ry + 2, rh - 4, color);
        /* Corner pixels */
        gfx_put_pixel(rx + 1, ry + 1, color);
        gfx_put_pixel(rx + rw - 2, ry + 1, color);
        gfx_put_pixel(rx + 1, ry + rh - 2, color);
        gfx_put_pixel(rx + rw - 2, ry + rh - 2, color);
    }
}

void gfx_draw_char(int x, int y, char c, uint8_t fg, int scale) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c < 0x20 || c > 0x5F) c = '?';
    const uint8_t *glyph = FONT5X7[c - 0x20];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1U << row)) {
                if (scale == 1) {
                    gfx_put_pixel(x + col, y + row, fg);
                } else {
                    gfx_fill_rect(x + col * scale, y + row * scale, scale, scale, fg);
                }
            }
        }
    }
}

static int str_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

void gfx_draw_text(int x, int y, const char *str, uint8_t fg, int scale) {
    int step = 6 * scale;
    while (*str) {
        gfx_draw_char(x, y, *str++, fg, scale);
        x += step;
    }
}

void gfx_draw_text_centered(int cx, int y, const char *str, uint8_t fg, int scale) {
    int len = str_len(str);
    if (len == 0) return;
    int total_w = (len * 6 - 1) * scale;
    gfx_draw_text(cx - total_w / 2, y, str, fg, scale);
}

/* --- Procedural Switch-Style Card Icons --- */

static uint8_t pick(uint8_t c, int dimmed) {
    return dimmed ? dim_color(c) : c;
}

static void draw_icon_doom(int x, int y, int w, int h, int dimmed) {
    /* Fiery Mars sky gradient */
    int sky_h = (h * 3) / 5;
    for (int j = 0; j < sky_h; j++) {
        uint8_t c;
        if (j < sky_h / 3)      c = RGB332(3, 0, 0);
        else if (j < (sky_h * 2) / 3) c = RGB332(5, 1, 0);
        else                    c = RGB332(7, 3, 0);
        gfx_hline(x, y + j, w, pick(c, dimmed));
    }
    /* Dark Mars ground */
    gfx_fill_rect(x, y + sky_h, w, h - sky_h, pick(RGB332(2, 1, 0), dimmed));

    /* Jagged mountains silhouette */
    for (int i = 0; i < w; i++) {
        int peak = ((i * 7) % 19);
        if (peak > 9) peak = 18 - peak;
        gfx_vline(x + i, y + sky_h - peak, peak, pick(RGB332(1, 0, 0), dimmed));
    }

    /* Bold DOOM emblem */
    int cy = y + h / 2 - 7;
    gfx_draw_text_centered(x + w / 2 + 1, cy + 1, "DOOM", pick(RGB332(2, 0, 0), dimmed), 2);
    gfx_draw_text_centered(x + w / 2,     cy,     "DOOM", pick(RGB332(7, 6, 0), dimmed), 2);
    gfx_draw_text_centered(x + w / 2,     y + h - 12, "1993", pick(RGB332(7, 3, 0), dimmed), 1);
}

static void draw_icon_bad_apple(int x, int y, int w, int h, int dimmed) {
    /* Classic high-contrast split black/white silhouette */
    gfx_fill_rect(x, y, w / 2, h, pick(RGB332(0, 0, 0), dimmed));
    gfx_fill_rect(x + w / 2, y, w - w / 2, h, pick(RGB332(7, 7, 3), dimmed));

    /* Stylized apple silhouette in center (inverted across the split) */
    int cx = x + w / 2;
    int cy = y + h / 2 + 3;
    int r  = (w < h ? w : h) / 4;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r) {
                uint8_t col = (dx < 0) ? RGB332(7, 7, 3) : RGB332(0, 0, 0);
                gfx_put_pixel(cx + dx, cy + dy, pick(col, dimmed));
            }
        }
    }
    /* Apple stem & leaf */
    gfx_fill_rect(cx - 1, cy - r - 6, 2, 6, pick(RGB332(4, 4, 2), dimmed));
    gfx_fill_rect(cx + 1, cy - r - 5, 5, 3, pick(RGB332(0, 0, 0), dimmed));
}

static void draw_icon_raycast(int x, int y, int w, int h, int dimmed) {
    /* Ceiling & floor */
    gfx_fill_rect(x, y, w, h / 2, pick(RGB332(1, 1, 2), dimmed));
    gfx_fill_rect(x, y + h / 2, w, h - h / 2, pick(RGB332(2, 2, 1), dimmed));

    /* 3D perspective corridor walls */
    int max_d = w / 2 - 6;
    for (int i = 0; i < max_d; i++) {
        int wall_h = h - (i * h) / (max_d + 10);
        int wy = y + (h - wall_h) / 2;
        uint8_t left_col  = (i & 4) ? RGB332(6, 1, 0) : RGB332(4, 1, 0);
        uint8_t right_col = (i & 4) ? RGB332(0, 4, 3) : RGB332(0, 3, 2);
        gfx_vline(x + i, wy, wall_h, pick(left_col, dimmed));
        gfx_vline(x + w - 1 - i, wy, wall_h, pick(right_col, dimmed));
    }
    /* Far end wall */
    int fw = w - 2 * max_d;
    int fh = h / 3;
    gfx_fill_rect(x + max_d, y + (h - fh) / 2, fw, fh, pick(RGB332(1, 5, 1), dimmed));
}

static void draw_icon_mandelbrot(int x, int y, int w, int h, int dimmed) {
    /* Mini Mandelbrot preview using power-of-2 Q7 fixed-point (no inner-loop divides) */
    int32_t dx = (358 << 4) / w; /* ~2.8 * 128 = 358, extra 4 bits precision */
    int32_t dy = (384 << 4) / h; /* ~3.0 * 128 = 384 */
    int32_t ci_acc = -192 << 4;
    for (int py = 0; py < h; py++) {
        int32_t ci = ci_acc >> 4;
        int32_t cr_acc = -268 << 4;
        for (int px = 0; px < w; px++) {
            int32_t cr = cr_acc >> 4;
            int32_t zr = 0, zi = 0;
            int iter = 0;
            while (iter < 12) {
                int32_t zr2 = (zr * zr) >> 7;
                int32_t zi2 = (zi * zi) >> 7;
                if (zr2 + zi2 > 512) break;
                zi = ((zr * zi) >> 6) + ci;
                zr = zr2 - zi2 + cr;
                iter++;
            }
            uint8_t col;
            if (iter == 12) {
                col = RGB332(0, 0, 0);
            } else {
                uint8_t r = (uint8_t)((iter * 7) >> 4);
                uint8_t g = (uint8_t)((iter * 3) & 7);
                uint8_t b = (uint8_t)(3 - ((iter * 3) >> 4));
                col = RGB332(r, g, b);
            }
            gfx_put_pixel(x + px, y + py, pick(col, dimmed));
            cr_acc += dx;
        }
        ci_acc += dy;
    }
}

static void draw_icon_pong(int x, int y, int w, int h, int dimmed) {
    gfx_fill_rect(x, y, w, h, pick(RGB332(0, 0, 0), dimmed));

    /* Dashed center net */
    for (int j = 4; j < h - 4; j += 6) {
        gfx_fill_rect(x + w / 2 - 1, y + j, 2, 3, pick(RGB332(3, 3, 2), dimmed));
    }
    /* Left green paddle, right red paddle */
    gfx_fill_rect(x + 6, y + h / 2 - 12, 4, 18, pick(RGB332(0, 7, 0), dimmed));
    gfx_fill_rect(x + w - 10, y + h / 2 - 4, 4, 18, pick(RGB332(7, 0, 0), dimmed));
    /* Ball */
    gfx_fill_rect(x + w / 2 + 6, y + h / 2 - 6, 4, 4, pick(RGB332(7, 7, 3), dimmed));
    /* Score pips */
    gfx_fill_rect(x + 14, y + 5, 3, 4, pick(RGB332(7, 7, 3), dimmed));
    gfx_fill_rect(x + 19, y + 5, 3, 4, pick(RGB332(7, 7, 3), dimmed));
    gfx_fill_rect(x + w - 18, y + 5, 3, 4, pick(RGB332(7, 7, 3), dimmed));
}

static void draw_icon_gameboy(int x, int y, int w, int h, int dimmed) {
    /* Classic DMG shell */
    gfx_fill_rect(x, y, w, h, pick(RGB332(1, 1, 2), dimmed));
    int bx = x + w / 5;
    int by = y + 5;
    int bw = (w * 3) / 5;
    int bh = h - 10;
    gfx_fill_rect(bx, by, bw, bh, pick(RGB332(5, 5, 2), dimmed));
    /* Dark screen bezel + olive LCD */
    int sx = bx + 4;
    int sy = by + 4;
    int sw = bw - 8;
    int sh = (bh * 45) / 100;
    gfx_fill_rect(sx, sy, sw, sh, pick(RGB332(2, 2, 2), dimmed));
    gfx_fill_rect(sx + 3, sy + 3, sw - 6, sh - 6, pick(RGB332(4, 6, 1), dimmed));
    /* Red power LED */
    gfx_fill_rect(sx + 1, sy + sh / 2 - 1, 2, 2, pick(RGB332(7, 1, 0), dimmed));
    /* D-pad */
    int dx = bx + 6;
    int dy = sy + sh + 8;
    gfx_fill_rect(dx + 3, dy, 3, 9, pick(RGB332(1, 1, 1), dimmed));
    gfx_fill_rect(dx, dy + 3, 9, 3, pick(RGB332(1, 1, 1), dimmed));
    /* Magenta A/B buttons */
    int ax = bx + bw - 10;
    int ay = dy + 1;
    gfx_fill_rect(ax, ay, 4, 4, pick(RGB332(6, 0, 2), dimmed));
    gfx_fill_rect(ax - 6, ay + 4, 4, 4, pick(RGB332(6, 0, 2), dimmed));
}

static void draw_icon_gbc(int x, int y, int w, int h, int dimmed) {
    /* Pokemon Pikachu Yellow Edition handheld silhouette */
    gfx_fill_rect(x, y, w, h, pick(RGB332(7, 6, 0), dimmed));

    /* Dark charcoal screen lens */
    int lx = x + 4;
    int ly = y + 3;
    int lw = w - 8;
    int lh = (h * 3) / 5;
    gfx_fill_rounded_rect(lx, ly, lw, lh, pick(RGB332(1, 1, 1), dimmed));

    /* Mini inner color LCD */
    int sx = lx + 9;
    int sy = ly + 4;
    int sw = lw - 18;
    int sh = lh - 12;
    gfx_fill_rect(sx, sy, sw, sh, pick(RGB332(6, 7, 3), dimmed));
    /* Sky/grass mini battle scene inside LCD */
    gfx_fill_rect(sx, sy + sh - 7, sw, 7, pick(RGB332(2, 6, 1), dimmed));
    gfx_fill_rect(sx + 5, sy + sh - 12, 7, 6, pick(RGB332(1, 4, 3), dimmed));
    gfx_fill_rect(sx + sw - 12, sy + 4, 6, 6, pick(RGB332(6, 3, 2), dimmed));

    /* Mini Pokeball power dot on left bezel */
    gfx_fill_rect(lx + 3, ly + 8, 4, 2, pick(RGB332(7, 0, 0), dimmed));
    gfx_fill_rect(lx + 3, ly + 10, 4, 2, pick(RGB332(7, 7, 3), dimmed));

    /* Rainbow COLOR dots below LCD */
    const uint8_t rainbow[5] = {
        RGB332(7, 1, 2), RGB332(4, 1, 3), RGB332(2, 7, 0), RGB332(7, 7, 0), RGB332(0, 5, 3)
    };
    int rx = x + w / 2 - 9;
    for (int i = 0; i < 5; i++) {
        gfx_fill_rect(rx + i * 4, ly + lh - 6, 3, 3, pick(rainbow[i], dimmed));
    }

    /* D-pad + A/B buttons on lower yellow shell */
    int dy = y + lh + 8;
    gfx_fill_rect(x + 11, dy + 4, 10, 3, pick(RGB332(1, 1, 1), dimmed));
    gfx_fill_rect(x + 14, dy + 1, 4, 9, pick(RGB332(1, 1, 1), dimmed));
    gfx_fill_rect(x + w - 16, dy + 2, 5, 5, pick(RGB332(6, 0, 2), dimmed));
    gfx_fill_rect(x + w - 23, dy + 5, 5, 5, pick(RGB332(0, 5, 1), dimmed));
}

static void draw_icon_music(int x, int y, int w, int h, int dimmed) {
    /* Spotify-inspired dark background with green disc & EQ bars */
    gfx_fill_rect(x, y, w, h, pick(RGB332(0, 0, 0), dimmed));

    int cx = x + w / 2;
    int cy = y + h / 2 - 4;
    int r  = (w < h ? w : h) / 3;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) {
                gfx_put_pixel(cx + dx, cy + dy, pick(RGB332(1, 7, 2), dimmed));
            }
        }
    }
    /* Three iconic curved-look dark sound arcs inside green disc */
    gfx_fill_rect(cx - r / 2, cy - 5, r, 2, pick(RGB332(0, 0, 0), dimmed));
    gfx_fill_rect(cx - (r * 2) / 5, cy - 1, (r * 4) / 5, 2, pick(RGB332(0, 0, 0), dimmed));
    gfx_fill_rect(cx - r / 3, cy + 3, (r * 2) / 3, 2, pick(RGB332(0, 0, 0), dimmed));

    /* Mini spectrum bars along bottom */
    const int heights[7] = { 5, 9, 12, 7, 11, 8, 4 };
    int bx0 = x + w / 2 - 17;
    int by0 = y + h - 4;
    for (int i = 0; i < 7; i++) {
        gfx_fill_rect(bx0 + i * 5, by0 - heights[i], 3, heights[i], pick(RGB332(1, 7, 2), dimmed));
    }
}

void gfx_draw_card_icon(int icon_id, int x, int y, int w, int h, int dimmed) {
    switch (icon_id) {
        case ICON_DOOM:       draw_icon_doom(x, y, w, h, dimmed);       break;
        case ICON_GBC:        draw_icon_gbc(x, y, w, h, dimmed);        break;
        case ICON_GAMEBOY:    draw_icon_gameboy(x, y, w, h, dimmed);    break;
        case ICON_MUSIC:      draw_icon_music(x, y, w, h, dimmed);      break;
        case ICON_BAD_APPLE:  draw_icon_bad_apple(x, y, w, h, dimmed);  break;
        case ICON_RAYCAST:    draw_icon_raycast(x, y, w, h, dimmed);    break;
        case ICON_MANDELBROT: draw_icon_mandelbrot(x, y, w, h, dimmed); break;
        case ICON_PONG:       draw_icon_pong(x, y, w, h, dimmed);       break;
        default:              gfx_fill_rect(x, y, w, h, COL_CARD_BG);   break;
    }
}
