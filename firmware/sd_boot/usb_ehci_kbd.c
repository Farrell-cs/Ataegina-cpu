#include "usb_ehci_kbd.h"
#include "xil_cache.h"
#include "sleep.h"
#include <string.h>

/* Zynq-7000 USB0 (ChipIdea EHCI OTG Controller) */
#define USB0_BASE        0xE0002000U
#define USB_REG(off)     (*(volatile uint32_t *)(USB0_BASE + (off)))

#define USB_USBCMD       USB_REG(0x140U)
#define USB_USBSTS       USB_REG(0x144U)
#define USB_USBINTR      USB_REG(0x148U)
#define USB_ASYNCLIST    USB_REG(0x158U)
#define USB_ULPIVIEW     USB_REG(0x170U)
#define USB_PORTSC1      USB_REG(0x184U)
#define USB_USBMODE      USB_REG(0x1A8U)

/* Zynq GPIO Bank 1 (MIO 32..53) for Zybo Z7-10 USB3320 PHY Reset on MIO 46 (bit 14) */
#define GPIO_MASK_DATA_1_LSW (*(volatile uint32_t *)0xE000A008U)
#define GPIO_DIRM_1          (*(volatile uint32_t *)0xE000A244U)
#define GPIO_OEN_1           (*(volatile uint32_t *)0xE000A248U)

/* USBCMD bits */
#define USBCMD_RS        (1U << 0)
#define USBCMD_RST       (1U << 1)
#define USBCMD_ASE       (1U << 5)

/* USBSTS bits */
#define USBSTS_HCH       (1U << 12)
#define USBSTS_AS        (1U << 15)

/* PORTSC1 bits */
#define PORTSC_CCS       (1U << 0)
#define PORTSC_CSC       (1U << 1)
#define PORTSC_PE        (1U << 2)
#define PORTSC_PEC       (1U << 3)
#define PORTSC_PR        (1U << 8)
#define PORTSC_PP        (1U << 12)
#define PORTSC_PSPD_MASK (3U << 26)
#define PORTSC_PSPD_FS   (0U << 26)
#define PORTSC_PSPD_LS   (1U << 26)
#define PORTSC_PSPD_HS   (2U << 26)

/* Key bitmasks (must match firmware/common/keyboard.h) */
#define KBD_UP       (1U << 0)
#define KBD_DOWN     (1U << 1)
#define KBD_LEFT     (1U << 2)
#define KBD_RIGHT    (1U << 3)
#define KBD_STRAFE_L (1U << 4)
#define KBD_STRAFE_R (1U << 5)
#define KBD_FIRE     (1U << 6)
#define KBD_USE      (1U << 7)
#define KBD_ENTER    (1U << 8)
#define KBD_ESC      (1U << 9)
#define KBD_RUN      (1U << 10)
#define KBD_RESET    (1U << 11)
#define KBD_HOME     (1U << 12)
#define KBD_TAB      (1U << 13)
#define KBD_YES      (1U << 14)
#define KBD_NO       (1U << 15)

/* EHCI Queue Element Transfer Descriptor (32-byte aligned) */
typedef struct __attribute__((aligned(32))) {
    volatile uint32_t next_qtd;
    volatile uint32_t alt_next_qtd;
    volatile uint32_t token;
    volatile uint32_t buf[5];
} EhciQtd;

/* EHCI Queue Head (64-byte aligned for cache line cleanliness) */
typedef struct __attribute__((aligned(64))) {
    volatile uint32_t horiz_link;
    volatile uint32_t ep_char;
    volatile uint32_t ep_cap;
    volatile uint32_t cur_qtd;
    volatile uint32_t next_qtd;
    volatile uint32_t alt_next_qtd;
    volatile uint32_t token;
    volatile uint32_t buf[5];
    uint32_t pad[4];
} EhciQh;

typedef struct __attribute__((packed)) {
    uint8_t  bmRequestType;
    uint8_t  bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
} UsbSetupPkt;

static EhciQh  g_qh_head __attribute__((aligned(64)));
static EhciQh  g_qh_work __attribute__((aligned(64)));
static EhciQtd g_qtd[3]  __attribute__((aligned(32)));
static uint8_t g_setup_buf[64] __attribute__((aligned(64)));
static uint8_t g_data_buf[256] __attribute__((aligned(64)));

static int      g_connected = 0;
static int      g_enumerated = 0;
static uint32_t g_eps = 0;       /* EHCI EPS field: 0=FS, 1=LS, 2=HS */
static uint8_t  g_dev_addr = 0;
static uint8_t  g_ep0_mps = 8;
static uint8_t  g_kbd_ep = 1;
static uint8_t  g_kbd_mps = 8;
static uint8_t  g_kbd_iface = 0;
static uint8_t  g_kbd_dt = 0;
static uint16_t g_last_base = 0;
static uint8_t  g_last_ext = 0;
static int      g_prev_f12 = 0;

static inline void dcache_flush(void *p, uint32_t len) {
    Xil_DCacheFlushRange((UINTPTR)p, len);
}

static inline void dcache_inval(void *p, uint32_t len) {
    Xil_DCacheInvalidateRange((UINTPTR)p, len);
}

static void qtd_fill(EhciQtd *q, uint32_t next, uint32_t pid, uint32_t dt, void *buf, uint32_t len) {
    memset(q, 0, sizeof(*q));
    q->next_qtd     = next;
    q->alt_next_qtd = 1U;
    q->token        = (dt << 31) | (len << 16) | (3U << 10) | (pid << 8) | 0x80U; /* Active=1, Cerr=3 */
    if (buf && len > 0) {
        uint32_t a = (uint32_t)(UINTPTR)buf;
        q->buf[0] = a;
        q->buf[1] = (a & ~0xFFFU) + 0x1000U;
    }
    dcache_flush(q, sizeof(*q));
}

static int ehci_run_qh(uint8_t addr, uint8_t ep, uint16_t mps, int is_ctrl, EhciQtd *first_qtd, int timeout_us) {
    memset(&g_qh_work, 0, sizeof(g_qh_work));
    g_qh_work.horiz_link = ((uint32_t)(UINTPTR)&g_qh_head) | 2U; /* Typ=QH */
    uint32_t c_bit = (is_ctrl && g_eps != 2U) ? (1U << 27) : 0U;
    g_qh_work.ep_char = c_bit
                      | ((uint32_t)mps << 16)
                      | (1U << 14)                 /* DTC = 1 (use qTD toggle) */
                      | (g_eps << 12)
                      | ((uint32_t)(ep & 0xFU) << 8)
                      | ((uint32_t)(addr & 0x7FU));
    g_qh_work.ep_cap = (1U << 30); /* Mult = 1 */
    g_qh_work.next_qtd = (uint32_t)(UINTPTR)first_qtd;
    g_qh_work.alt_next_qtd = 1U;
    dcache_flush(&g_qh_work, sizeof(g_qh_work));

    /* Link into async schedule */
    g_qh_head.horiz_link = ((uint32_t)(UINTPTR)&g_qh_work) | 2U;
    dcache_flush(&g_qh_head, sizeof(g_qh_head));

    int ok = 0;
    for (int t = 0; t < timeout_us; t += 10) {
        dcache_inval(&g_qh_work, sizeof(g_qh_work));
        dcache_inval(first_qtd, sizeof(EhciQtd) * 3U);
        uint32_t tok = g_qh_work.token;
        if ((tok & 0x40U) != 0U) {
            /* Halted / error */
            ok = -1;
            break;
        }
        if ((g_qh_work.next_qtd & 1U) && !(tok & 0x80U)) {
            ok = 1;
            break;
        }
        usleep(10);
    }

    /* Unlink work QH */
    g_qh_head.horiz_link = ((uint32_t)(UINTPTR)&g_qh_head) | 2U;
    dcache_flush(&g_qh_head, sizeof(g_qh_head));
    usleep(50);

    return ok;
}

static int usb_ctrl_xfer(uint8_t addr, const UsbSetupPkt *setup, void *data, uint16_t len, int dir_in) {
    memcpy(g_setup_buf, setup, sizeof(*setup));
    dcache_flush(g_setup_buf, 64);

    if (len > 0 && data) {
        if (!dir_in) {
            memcpy(g_data_buf, data, len);
        }
        dcache_flush(g_data_buf, 256);
    }

    if (len > 0) {
        /* SETUP (dt=0) -> DATA (dt=1) -> STATUS (dt=1) */
        qtd_fill(&g_qtd[2], 1U, dir_in ? 0U : 1U, 1U, NULL, 0U);
        qtd_fill(&g_qtd[1], (uint32_t)(UINTPTR)&g_qtd[2], dir_in ? 1U : 0U, 1U, g_data_buf, len);
        qtd_fill(&g_qtd[0], (uint32_t)(UINTPTR)&g_qtd[1], 2U, 0U, g_setup_buf, 8U);
    } else {
        /* SETUP (dt=0) -> STATUS IN (dt=1) */
        qtd_fill(&g_qtd[1], 1U, 1U, 1U, NULL, 0U);
        qtd_fill(&g_qtd[0], (uint32_t)(UINTPTR)&g_qtd[1], 2U, 0U, g_setup_buf, 8U);
    }

    int r = ehci_run_qh(addr, 0, g_ep0_mps, 1, &g_qtd[0], 50000);
    if (r == 1 && len > 0 && dir_in && data) {
        dcache_inval(g_data_buf, 256);
        memcpy(data, g_data_buf, len);
    }
    return (r == 1) ? 0 : -1;
}

static int usb_enumerate_kbd(void) {
    uint8_t dev_desc[18];
    uint8_t cfg_desc[128];

    g_dev_addr = 0;
    g_ep0_mps = 8;
    g_kbd_ep = 1;
    g_kbd_mps = 8;
    g_kbd_iface = 0;
    g_kbd_dt = 0;

    /* 1. GET_DESCRIPTOR (Device, first 8 bytes) */
    UsbSetupPkt s = { 0x80, 6, 0x0100, 0, 8 };
    if (usb_ctrl_xfer(0, &s, dev_desc, 8, 1) != 0) {
        return -1;
    }
    if (dev_desc[7] >= 8 && dev_desc[7] <= 64) {
        g_ep0_mps = dev_desc[7];
    }

    /* 2. SET_ADDRESS (1) */
    s = (UsbSetupPkt){ 0x00, 5, 1, 0, 0 };
    if (usb_ctrl_xfer(0, &s, NULL, 0, 0) != 0) {
        return -1;
    }
    usleep(5000);
    g_dev_addr = 1;

    /* 3. GET_DESCRIPTOR (Configuration header 9 bytes, then full up to 128 bytes) */
    s = (UsbSetupPkt){ 0x80, 6, 0x0200, 0, 9 };
    if (usb_ctrl_xfer(1, &s, cfg_desc, 9, 1) != 0) {
        return -1;
    }
    uint16_t tot = (uint16_t)cfg_desc[2] | ((uint16_t)cfg_desc[3] << 8);
    if (tot > sizeof(cfg_desc)) tot = sizeof(cfg_desc);
    uint8_t cfg_val = cfg_desc[5];

    s = (UsbSetupPkt){ 0x80, 6, 0x0200, 0, tot };
    if (usb_ctrl_xfer(1, &s, cfg_desc, tot, 1) != 0) {
        return -1;
    }

    /* Parse descriptors to find HID Boot Keyboard interface + Interrupt IN endpoint */
    int found_kbd_if = 0;
    uint16_t pos = 0;
    while (pos + 2 <= tot) {
        uint8_t blen = cfg_desc[pos];
        uint8_t btype = cfg_desc[pos + 1];
        if (blen < 2 || pos + blen > tot) break;

        if (btype == 4 && blen >= 9) {
            /* Interface descriptor */
            uint8_t if_num   = cfg_desc[pos + 2];
            uint8_t if_class = cfg_desc[pos + 5];
            uint8_t if_sub   = cfg_desc[pos + 6];
            uint8_t if_proto = cfg_desc[pos + 7];
            if (if_class == 3 && if_sub == 1 && if_proto == 1) {
                g_kbd_iface = if_num;
                found_kbd_if = 1;
            } else {
                found_kbd_if = 0;
            }
        } else if (btype == 5 && blen >= 7 && found_kbd_if) {
            /* Endpoint descriptor: Interrupt IN */
            uint8_t ep_addr = cfg_desc[pos + 2];
            uint8_t ep_attr = cfg_desc[pos + 3];
            uint16_t ep_mps = (uint16_t)cfg_desc[pos + 4] | ((uint16_t)cfg_desc[pos + 5] << 8);
            if ((ep_addr & 0x80U) && ((ep_attr & 0x03U) == 3U)) {
                g_kbd_ep = ep_addr & 0x0FU;
                g_kbd_mps = (ep_mps >= 8 && ep_mps <= 64) ? (uint8_t)ep_mps : 8;
                break;
            }
        }
        pos += blen;
    }

    /* 4. SET_CONFIGURATION */
    s = (UsbSetupPkt){ 0x00, 9, cfg_val, 0, 0 };
    if (usb_ctrl_xfer(1, &s, NULL, 0, 0) != 0) {
        return -1;
    }
    usleep(5000);

    /* 5. SET_PROTOCOL (0 = Boot Protocol) on keyboard interface */
    s = (UsbSetupPkt){ 0x21, 0x0B, 0, g_kbd_iface, 0 };
    (void)usb_ctrl_xfer(1, &s, NULL, 0, 0);

    /* 6. SET_IDLE (0 = indefinite) */
    s = (UsbSetupPkt){ 0x21, 0x0A, 0, g_kbd_iface, 0 };
    (void)usb_ctrl_xfer(1, &s, NULL, 0, 0);

    return 0;
}

static void decode_hid_report(const uint8_t rep[8], uint16_t *base, uint8_t *ext, int *f12) {
    uint16_t m = 0;
    uint8_t  e = 0;
    int      f12_now = 0;

    /* Modifier byte: bit0=LCtrl, bit1=LShift, bit4=RCtrl, bit5=RShift */
    uint8_t mod = rep[0];
    if (mod & 0x11U) m |= KBD_FIRE;
    if (mod & 0x22U) m |= KBD_RUN;

    /* 6-key rollover array (rep[2..7]): USB HID Usage Page 0x07 */
    for (int i = 2; i < 8; i++) {
        uint8_t u = rep[i];
        if (u == 0) continue;
        switch (u) {
            case 0x1A: case 0x52: m |= KBD_UP;       break; /* W / Up */
            case 0x16: case 0x51: m |= KBD_DOWN;     break; /* S / Down */
            case 0x04: case 0x50: m |= KBD_LEFT;     break; /* A / Left */
            case 0x07: case 0x4F: m |= KBD_RIGHT;    break; /* D / Right */
            case 0x14:            m |= KBD_STRAFE_L; break; /* Q */
            case 0x08:            m |= KBD_STRAFE_R; break; /* E */
            case 0x09: case 0x0D: m |= KBD_FIRE;     break; /* F / J */
            case 0x2C:            m |= KBD_USE;      break; /* Space */
            case 0x28: case 0x58: m |= KBD_ENTER;    break; /* Enter / KP Enter */
            case 0x29:            m |= KBD_ESC;      break; /* Escape */
            case 0x15:            m |= KBD_RESET;    break; /* R */
            case 0x2A:            m |= KBD_HOME;     break; /* Backspace */
            case 0x2B:            m |= KBD_TAB;      break; /* Tab */
            case 0x1C:            m |= KBD_YES;      break; /* Y */
            case 0x11:            m |= KBD_NO;       break; /* N */
            case 0x1E: case 0x59: e |= (1U << 0);    break; /* 1 */
            case 0x1F: case 0x5A: e |= (1U << 1);    break; /* 2 */
            case 0x20: case 0x5B: e |= (1U << 2);    break; /* 3 */
            case 0x21: case 0x5C: e |= (1U << 3);    break; /* 4 */
            case 0x22: case 0x5D: e |= (1U << 4);    break; /* 5 */
            case 0x23: case 0x5E: e |= (1U << 5);    break; /* 6 */
            case 0x24: case 0x5F: e |= (1U << 6);    break; /* 7 */
            case 0x45:            f12_now = 1;       break; /* F12 (Save to SD) */
            default: break;
        }
    }

    *base = m;
    *ext  = e;
    *f12  = f12_now;
}

static void ulpi_write(uint8_t reg, uint8_t val) {
    USB_ULPIVIEW = (1U << 30) | (1U << 29) | ((uint32_t)reg << 16) | (uint32_t)val;
    for (int i = 0; i < 1000 && (USB_ULPIVIEW & (1U << 30)); i++) {
        usleep(10);
    }
}

void usb_kbd_init(void) {
    /* Pulse Zybo Z7-10 USB3320 PHY reset (MIO 46 = GPIO Bank 1 bit 14, active-low) */
    GPIO_DIRM_1 |= (1U << 14);
    GPIO_OEN_1  |= (1U << 14);
    GPIO_MASK_DATA_1_LSW = ((~(1U << 14)) << 16) | 0U;          /* MIO 46 = 0 (reset) */
    usleep(10000);
    GPIO_MASK_DATA_1_LSW = ((~(1U << 14)) << 16) | (1U << 14);  /* MIO 46 = 1 (release) */
    usleep(10000);

    /* Stop and reset EHCI controller */
    USB_USBCMD &= ~USBCMD_RS;
    usleep(2000);
    USB_USBCMD |= USBCMD_RST;
    for (int i = 0; i < 1000 && (USB_USBCMD & USBCMD_RST); i++) {
        usleep(100);
    }

    /* Switch ChipIdea OTG controller to Host mode */
    USB_USBMODE = 0x00000003U;
    USB_USBINTR = 0U;

    /* Enable external 5V VBUS on USB3320 ULPI PHY (OTG_CTRL reg 0x0A: DRVVBUS | DRVVBUSEXT = 0x60) */
    ulpi_write(0x0AU, 0x60U);

    /* Set up permanent reclamation head QH */
    memset(&g_qh_head, 0, sizeof(g_qh_head));
    g_qh_head.horiz_link   = ((uint32_t)(UINTPTR)&g_qh_head) | 2U;
    g_qh_head.ep_char      = (1U << 15); /* H = 1 (Head of Reclamation List) */
    g_qh_head.next_qtd     = 1U;
    g_qh_head.alt_next_qtd = 1U;
    g_qh_head.token        = 0x40U;      /* Halted dummy */
    dcache_flush(&g_qh_head, sizeof(g_qh_head));

    USB_ASYNCLIST = (uint32_t)(UINTPTR)&g_qh_head;
    USB_USBCMD = USBCMD_ASE | USBCMD_RS;

    /* Enable port power */
    USB_PORTSC1 |= PORTSC_PP;
    usleep(20000);

    g_connected = 0;
    g_enumerated = 0;
    g_last_base = 0;
    g_last_ext = 0;
    g_prev_f12 = 0;
}

int usb_kbd_poll(uint16_t *out_base_mask, uint8_t *out_ext_mask, int *out_f12_edge) {
    *out_f12_edge = 0;
    uint32_t port = USB_PORTSC1;

    if (!(port & PORTSC_CCS)) {
        if (g_connected) {
            g_connected = 0;
            g_enumerated = 0;
            g_last_base = 0;
            g_last_ext = 0;
            g_prev_f12 = 0;
        }
        *out_base_mask = 0;
        *out_ext_mask  = 0;
        return 0;
    }

    /* Newly plugged in: reset port and enumerate */
    if (!g_connected) {
        g_connected = 1;
        g_enumerated = 0;
        usleep(100000); /* 100 ms debounce */

        /* Clear change bits, assert Port Reset for 50 ms */
        USB_PORTSC1 = (USB_PORTSC1 & ~(PORTSC_CSC | PORTSC_PEC)) | PORTSC_PR;
        usleep(50000);
        USB_PORTSC1 &= ~PORTSC_PR;
        usleep(20000);

        port = USB_PORTSC1;
        if (port & PORTSC_PE) {
            g_eps = (port & PORTSC_PSPD_MASK) >> 26;
            if (usb_enumerate_kbd() == 0) {
                g_enumerated = 1;
            }
        }
    }

    if (!g_enumerated) {
        *out_base_mask = 0;
        *out_ext_mask  = 0;
        return 0;
    }

    /* Poll Interrupt IN endpoint with short timeout (returns quickly on NAK) */
    dcache_inval(g_data_buf, 64);
    qtd_fill(&g_qtd[0], 1U, 1U, g_kbd_dt, g_data_buf, g_kbd_mps);
    int r = ehci_run_qh(g_dev_addr, g_kbd_ep, g_kbd_mps, 0, &g_qtd[0], 3000);
    if (r == 1) {
        g_kbd_dt ^= 1U;
        dcache_inval(g_data_buf, 64);
        int f12_now = 0;
        decode_hid_report(g_data_buf, &g_last_base, &g_last_ext, &f12_now);
        if (f12_now && !g_prev_f12) {
            *out_f12_edge = 1;
        }
        g_prev_f12 = f12_now;
    }

    *out_base_mask = g_last_base;
    *out_ext_mask  = g_last_ext;
    return 1;
}
