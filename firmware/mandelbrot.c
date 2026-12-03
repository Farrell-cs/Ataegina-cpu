#include <stdint.h>
#include "common/keyboard.h"

#define VRAM     ((volatile uint8_t*)0x80000000)
#define BUTTONS  (*(volatile uint32_t*)0x80010000)

#define SCREEN_W 320
#define SCREEN_H 180
#define MAX_ITER 200

typedef int32_t fix16_t;

#define FRAC_BITS       16
#define ONE             ((fix16_t)(1 << FRAC_BITS))
#define BAILOUT         ((fix16_t)(4 << FRAC_BITS))
#define FLOAT_TO_FIX(x) ((fix16_t)((x) * (double)ONE))

static inline fix16_t fix_mul(fix16_t a, fix16_t b) {
    return (fix16_t)(((int64_t)a * (int64_t)b) >> FRAC_BITS);
}

static uint8_t iter_to_rgb332(int iter) {
    if (iter >= MAX_ITER) {
        return 0x00; // Black inside the set
    }
    uint8_t r = (uint8_t)((iter * 7) / MAX_ITER);
    uint8_t g = (uint8_t)(((iter * 2) & 0x07));
    uint8_t b = (uint8_t)(3 - ((iter * 3) / MAX_ITER));
    return (uint8_t)((r << 5) | (g << 2) | (b & 0x03));
}

static void render_mandelbrot(fix16_t x_min, fix16_t x_max, fix16_t y_min, fix16_t y_max) {
    fix16_t dx = (x_max - x_min) / SCREEN_W;
    fix16_t dy = (y_max - y_min) / SCREEN_H;

    fix16_t ci = y_min;
    for (int py = 0; py < SCREEN_H; py++) {
        int row_offset = py * SCREEN_W;
        fix16_t cr = x_min;

        for (int px = 0; px < SCREEN_W; px++) {
            fix16_t zr = 0;
            fix16_t zi = 0;
            int iter = 0;

            while (iter < MAX_ITER) {
                fix16_t zr2 = fix_mul(zr, zr);
                fix16_t zi2 = fix_mul(zi, zi);

                if ((zr2 + zi2) > BAILOUT) {
                    break;
                }

                fix16_t zr_new = zr2 - zi2 + cr;
                fix16_t zi_new = (fix_mul(zr, zi) << 1) + ci;

                zr = zr_new;
                zi = zi_new;
                iter++;
            }

            VRAM[row_offset + px] = iter_to_rgb332(iter);
            cr += dx;
        }
        ci += dy;
    }
}

int main(void) {
    fix16_t cx = FLOAT_TO_FIX(-0.6);
    fix16_t cy = FLOAT_TO_FIX( 0.0);
    fix16_t half_w = FLOAT_TO_FIX(1.6);
    fix16_t half_h = FLOAT_TO_FIX(1.1);

    render_mandelbrot(cx - half_w, cx + half_w, cy - half_h, cy + half_h);

    while (1) {
        uint32_t b = BUTTONS;
        uint32_t k = kbd_read();
        int dirty = 0;

        if (k & KBD_HOME) {
            kbd_return_home();
        }
        if ((b & 0x4U) || (k & KBD_RESET)) {
            cx = FLOAT_TO_FIX(-0.6);
            cy = FLOAT_TO_FIX( 0.0);
            half_w = FLOAT_TO_FIX(1.6);
            half_h = FLOAT_TO_FIX(1.1);
            dirty = 1;
        } else {
            fix16_t pan_x = half_w >> 2;
            fix16_t pan_y = half_h >> 2;
            if (k & KBD_LEFT)  { cx -= pan_x; dirty = 1; }
            if (k & KBD_RIGHT) { cx += pan_x; dirty = 1; }
            if (k & KBD_UP)    { cy -= pan_y; dirty = 1; }
            if (k & KBD_DOWN)  { cy += pan_y; dirty = 1; }
            if ((b & 0x1U) || (k & (KBD_USE | KBD_ENTER | KBD_YES))) {
                /* Zoom in (0.75x) */
                if (half_w > 64) {
                    half_w = (half_w * 3) >> 2;
                    half_h = (half_h * 3) >> 2;
                    dirty = 1;
                }
            }
            if ((b & 0x2U) || (k & (KBD_STRAFE_L | KBD_NO))) {
                /* Zoom out (1.33x) */
                if (half_w < FLOAT_TO_FIX(3.0)) {
                    half_w = (half_w * 4) / 3;
                    half_h = (half_h * 4) / 3;
                    dirty = 1;
                }
            }
        }

        if (dirty) {
            render_mandelbrot(cx - half_w, cx + half_w, cy - half_h, cy + half_h);
        }
    }
    return 0;
}
