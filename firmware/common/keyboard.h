#ifndef ATAEGINA_KEYBOARD_H
#define ATAEGINA_KEYBOARD_H

#include <stdint.h>

/*
 * Shared DDR3 Keyboard Mailbox (Zynq ARM PS UART1 -> RISC-V CPU)
 *
 * Memory layout in unused DDR3 gap (0x10A00000 - 0x10FFFFFF):
 *   0x10FF0000 (word 0): Written ONLY by ARM PS (or SDL2 simulator):
 *                        [31:16] = KBD_MAGIC (0x4B42 = "KB")
 *                        [15:0]  = live 16-bit held-key bitmask
 *   0x10FF0004 (word 1): Written ONLY by RISC-V CPU before reading word 0.
 *                        Because AXI4_Master is write-through with cache-line
 *                        invalidation on stores, writing to word 1 of the same
 *                        16-byte cache line forces a fresh DDR3 read of word 0
 *                        without needing any bitstream changes.
 */
#define KBD_STATE_ADDR      0x10FF0000U
#define KBD_INVALIDATE_ADDR 0x10FF0004U
#define KBD_EXT_ADDR        0x10FF0008U
#define KBD_MAGIC           0x4B42U
#define KBD_HOME_ENTRY      0x10000000U

/* 16-bit live key state bitmask */
#define KBD_UP       (1U << 0)   /* W / Up Arrow */
#define KBD_DOWN     (1U << 1)   /* S / Down Arrow */
#define KBD_LEFT     (1U << 2)   /* A / Left Arrow */
#define KBD_RIGHT    (1U << 3)   /* D / Right Arrow */
#define KBD_STRAFE_L (1U << 4)   /* Q */
#define KBD_STRAFE_R (1U << 5)   /* E */
#define KBD_FIRE     (1U << 6)   /* Ctrl / F / J */
#define KBD_USE      (1U << 7)   /* Space */
#define KBD_ENTER    (1U << 8)   /* Enter */
#define KBD_ESC      (1U << 9)   /* Esc */
#define KBD_RUN      (1U << 10)  /* Shift */
#define KBD_RESET    (1U << 11)  /* R */
#define KBD_HOME     (1U << 12)  /* Backspace (return to Ataegina OS Home) */
#define KBD_TAB      (1U << 13)  /* Tab (DOOM automap) */
#define KBD_YES      (1U << 14)  /* Y (DOOM confirm / Mandelbrot zoom in) */
#define KBD_NO       (1U << 15)  /* N (DOOM cancel / Mandelbrot zoom out) */

/* Extended keys (stored in word 2 at 0x10FF0008, returned in bits [22:16]) */
#define KBD_1        (1U << 16)  /* 1 (DOOM Fist / Chainsaw) */
#define KBD_2        (1U << 17)  /* 2 (DOOM Pistol) */
#define KBD_3        (1U << 18)  /* 3 (DOOM Shotgun) */
#define KBD_4        (1U << 19)  /* 4 (DOOM Chaingun) */
#define KBD_5        (1U << 20)  /* 5 (DOOM Rocket Launcher) */
#define KBD_6        (1U << 21)  /* 6 (DOOM Plasma Rifle) */
#define KBD_7        (1U << 22)  /* 7 (DOOM BFG 9000) */

static inline uint32_t kbd_read_raw(void) {
#ifdef USE_DDR_KEYBOARD
    *(volatile uint32_t *)KBD_INVALIDATE_ADDR = 0U;
    return *(volatile uint32_t *)KBD_STATE_ADDR;
#else
    return 0U;
#endif
}

static inline int kbd_is_connected(void) {
#ifdef USE_DDR_KEYBOARD
    return (kbd_read_raw() >> 16) == KBD_MAGIC;
#else
    return 0;
#endif
}

#ifdef USE_DDR_KEYBOARD
extern uint32_t audio_mgr_filter_keys(uint32_t keys);
#endif

static inline uint32_t kbd_read(void) {
#ifdef USE_DDR_KEYBOARD
    uint32_t raw = kbd_read_raw();
    if ((raw >> 16) != KBD_MAGIC) {
        return 0U;
    }
    uint32_t ext = (*(volatile uint32_t *)KBD_EXT_ADDR) & 0xFFU;
    return audio_mgr_filter_keys((ext << 16) | (raw & 0xFFFFU));
#else
    return 0U;
#endif
}

static inline void kbd_return_home(void) {
#ifdef USE_DDR_KEYBOARD
    void (*home)(void) = (void (*)(void))KBD_HOME_ENTRY;
    home();
#endif
}

#endif /* ATAEGINA_KEYBOARD_H */
