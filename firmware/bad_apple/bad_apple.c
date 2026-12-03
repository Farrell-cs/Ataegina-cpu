#include <stdint.h>
#include "keyboard.h"

#define VRAM       ((volatile uint8_t *)0x80000000)
#define BUTTONS    (*(volatile uint32_t *)0x80010000)
#define TIMER_MS   (*(volatile uint32_t *)0x80010004)
#ifndef VIDEO_BASE_ADDR
#define VIDEO_BASE_ADDR 0x11000000U
#endif
#define VIDEO_BASE ((const uint8_t *)VIDEO_BASE_ADDR)

#define SCREEN_W   320
#define SCREEN_H   180
#define NUM_PIXELS (SCREEN_W * SCREEN_H)
#define BAPP_MAGIC 0x42415050U

typedef struct {
    uint32_t magic;
    uint32_t num_frames;
    uint32_t frame_ms;
    uint32_t reserved;
} BappHeader;

static void clear_vram(uint8_t color) {
    volatile uint8_t *p = VRAM;
    volatile uint8_t *end = VRAM + NUM_PIXELS;
    while (p < end) {
        p[0] = color; p[1] = color; p[2] = color; p[3] = color;
        p[4] = color; p[5] = color; p[6] = color; p[7] = color;
        p += 8;
    }
}

int main(void) {
    const BappHeader *hdr = (const BappHeader *)VIDEO_BASE;

    if (hdr->magic != BAPP_MAGIC || hdr->num_frames == 0) {
        /* Red screen if video data isn't loaded at 0x11000000 */
        clear_vram(0xE0);
        while (1) {}
    }

    uint32_t num_frames = hdr->num_frames;
    uint32_t frame_ms   = hdr->frame_ms;

    while (1) {
        const uint8_t *src = VIDEO_BASE + sizeof(BappHeader);
        clear_vram(0x00);

        uint32_t next_frame_time = TIMER_MS;
        uint32_t prev_btn = 0;
        int paused = 0;

        for (uint32_t f = 0; f < num_frames; f++) {
            /* Decode one Delta-RLE frame into 320x180 VRAM */
            volatile uint8_t *dst = VRAM;
            volatile uint8_t *end = VRAM + NUM_PIXELS;

            while (dst < end) {
                uint8_t cmd = *src++;
                if ((cmd & 0x80U) == 0) {
                    /* Skip 1..128 unchanged pixels */
                    dst += (cmd + 1U);
                } else {
                    uint8_t color = (cmd & 0x40U) ? 0xFF : 0x00;
                    uint32_t cnt  = (cmd & 0x3FU) + 1U;
                    while (cnt >= 4U) {
                        dst[0] = color;
                        dst[1] = color;
                        dst[2] = color;
                        dst[3] = color;
                        dst += 4;
                        cnt -= 4U;
                    }
                    while (cnt > 0U) {
                        *dst++ = color;
                        cnt--;
                    }
                }
            }

            /* Pace to target FPS using hardware ms timer */
            next_frame_time += frame_ms;
            while ((int32_t)(TIMER_MS - next_frame_time) < 0) {
                uint32_t b = BUTTONS & 0x7U;
                uint32_t k = kbd_read();
                if (k & KBD_HOME) {
                    kbd_return_home();
                }
                if (k & KBD_USE)   b |= 0x1U;
                if (k & KBD_RESET) b |= 0x2U;
                /* BTN0 / Space: toggle pause */
                if ((b & 0x1U) && !(prev_btn & 0x1U)) {
                    paused = !paused;
                }
                /* BTN1 / R: restart from frame 0 */
                if ((b & 0x2U) && !(prev_btn & 0x2U)) {
                    f = num_frames;
                    break;
                }
                prev_btn = b;
                if (paused) {
                    next_frame_time = TIMER_MS;
                }
            }
        }
    }
    return 0;
}
