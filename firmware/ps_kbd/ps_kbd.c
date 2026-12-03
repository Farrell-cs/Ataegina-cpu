#include <stdint.h>

/* Zynq-7000 PS UART1 (Cadence UART wired to Zybo Z7-10 micro-USB MIO 48/49) */
#define UART1_BASE      0xE0001000U
#define UART1_CR        (*(volatile uint32_t *)(UART1_BASE + 0x00U))
#define UART1_MR        (*(volatile uint32_t *)(UART1_BASE + 0x04U))
#define UART1_BAUDGEN   (*(volatile uint32_t *)(UART1_BASE + 0x18U))
#define UART1_SR        (*(volatile uint32_t *)(UART1_BASE + 0x2CU))
#define UART1_FIFO      (*(volatile uint32_t *)(UART1_BASE + 0x30U))
#define UART1_BAUDDIV   (*(volatile uint32_t *)(UART1_BASE + 0x34U))

#define UART_SR_RXEMPTY (1U << 1)
#define UART_SR_TXFULL  (1U << 4)

/* Shared DDR3 Keyboard Mailbox read by RISC-V PL core */
#define KBD_STATE_PTR   ((volatile uint32_t *)0x10FF0000U)
#define KBD_EXT_PTR     ((volatile uint32_t *)0x10FF0008U)
#define KBD_MAGIC       0x4B42U

/* Serial protocol constants */
#define PKT_SYNC        0xAAU
#define PKT_EXT         0xABU
#define PKT_PING        0x55U

static inline void dsb_sy(void) {
    __asm__ volatile ("dsb sy" ::: "memory");
}

static void uart1_putc(uint8_t c) {
    while (UART1_SR & UART_SR_TXFULL) {
        /* wait */
    }
    UART1_FIFO = (uint32_t)c;
}

static void uart1_puts(const char *s) {
    while (*s) {
        uart1_putc((uint8_t)*s++);
    }
}

static void uart1_ensure_init(void) {
    /* ps7_init.tcl already sets 115200 8N1 (CD=124, BDIV=6, MR=0x20).
     * Only program baud dividers if uninitialized, then ensure RX/TX enabled. */
    if (UART1_BAUDGEN == 0U || UART1_BAUDDIV == 0U) {
        UART1_CR      = 0x00000028U; /* Disable TX & RX */
        UART1_MR      = 0x00000020U; /* 8N1, normal mode */
        UART1_BAUDGEN = 0x0000007CU; /* CD = 124 */
        UART1_BAUDDIV = 0x00000006U; /* BDIV = 6 -> 115200 baud @ 100 MHz */
    }

    /* Reset RX/TX paths and enable RX + TX */
    UART1_CR = 0x00000017U;
    while (UART1_CR & 0x00000003U) {
        /* wait for RXRES / TXRES self-clear */
    }

    /* Drain any stale bytes from RX FIFO */
    while ((UART1_SR & UART_SR_RXEMPTY) == 0U) {
        (void)UART1_FIFO;
    }
}

static inline void publish_keys(uint16_t mask) {
    *KBD_STATE_PTR = ((uint32_t)KBD_MAGIC << 16) | (uint32_t)mask;
    dsb_sy();
}

static inline void publish_ext(uint8_t ext) {
    *KBD_EXT_PTR = (uint32_t)ext;
    dsb_sy();
}

int main(void) {
    uart1_ensure_init();
    publish_ext(0U);
    publish_keys(0U);
    uart1_puts("ATAEGINA_KBD_READY\r\n");

    uint8_t state = 0;
    uint8_t lo = 0;
    uint8_t hi = 0;
    uint8_t ext = 0;

    while (1) {
        if (UART1_SR & UART_SR_RXEMPTY) {
            continue;
        }
        uint8_t b = (uint8_t)(UART1_FIFO & 0xFFU);

        switch (state) {
            case 0:
                if (b == PKT_SYNC) {
                    state = 1;
                } else if (b == PKT_EXT) {
                    state = 4;
                } else if (b == PKT_PING) {
                    uart1_putc('K');
                }
                break;

            case 1:
                lo = b;
                state = 2;
                break;

            case 2:
                hi = b;
                state = 3;
                break;

            case 3:
                if (b == (uint8_t)(PKT_SYNC ^ lo ^ hi)) {
                    uint16_t mask = (uint16_t)lo | ((uint16_t)hi << 8);
                    publish_keys(mask);
                    state = 0;
                } else if (b == PKT_SYNC) {
                    state = 1;
                } else if (b == PKT_EXT) {
                    state = 4;
                } else {
                    state = 0;
                }
                break;

            case 4:
                ext = b;
                state = 5;
                break;

            case 5:
                if (b == (uint8_t)(PKT_EXT ^ ext)) {
                    publish_ext(ext);
                    state = 0;
                } else if (b == PKT_SYNC) {
                    state = 1;
                } else if (b == PKT_EXT) {
                    state = 4;
                } else {
                    state = 0;
                }
                break;

            default:
                state = 0;
                break;
        }
    }

    return 0;
}
