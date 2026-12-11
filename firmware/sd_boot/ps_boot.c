#include <stdint.h>
#include <string.h>
#include "xil_printf.h"
#include "xil_cache.h"
#include "xdevcfg.h"
#include "ff.h"
#include "sleep.h"
#include "usb_ehci_kbd.h"

/* Zynq-7000 PS UART1 (fallback for laptop keyboard_bridge.py) */
#define UART1_BASE      0xE0001000U
#define UART1_SR        (*(volatile uint32_t *)(UART1_BASE + 0x2CU))
#define UART1_FIFO      (*(volatile uint32_t *)(UART1_BASE + 0x30U))
#define UART_SR_RXEMPTY (1U << 1)
#define UART_SR_TXFULL  (1U << 4)

/* Shared DDR3 Keyboard Mailbox */
#define KBD_STATE_PTR   ((volatile uint32_t *)0x10FF0000U)
#define KBD_EXT_PTR     ((volatile uint32_t *)0x10FF0008U)
#define KBD_MAGIC       0x4B42U

#define PKT_SYNC        0xAAU
#define PKT_EXT         0xABU
#define PKT_PING        0x55U

/* Fixed DDR3 Save Regions */
#define GB_SRAM_ADDR    0x16000000U
#define GB_SRAM_SIZE    (16U * 32768U)       /* 512 KB */
#define DOOM_SAV_ADDR   0x16100000U
#define DOOM_SAV_SIZE   (6U * 256U * 1024U)  /* 1.5 MB */

/* Scratch buffer in upper DDR3 for loading bitstream before PCAP DMA */
#define BIT_LOAD_ADDR   0x18000000U
#define BIT_MAX_SIZE    (4U * 1024U * 1024U)

static FATFS g_fatfs;

static inline void dsb_sy(void) {
    __asm__ volatile ("dsb sy" ::: "memory");
}

static void publish_keys(uint16_t base, uint8_t ext) {
    *KBD_EXT_PTR   = (uint32_t)ext;
    *KBD_STATE_PTR = ((uint32_t)KBD_MAGIC << 16) | (uint32_t)base;
    Xil_DCacheFlushRange((UINTPTR)0x10FF0000U, 32U);
    dsb_sy();
}

static int load_file_to_ddr(const char *path, uint32_t dst_addr, uint32_t max_bytes, uint32_t *out_size) {
    FIL fil;
    FRESULT res = f_open(&fil, path, FA_READ);
    if (res != FR_OK) {
        return -1;
    }
    uint32_t fsize = (uint32_t)f_size(&fil);
    if (fsize > max_bytes) {
        fsize = max_bytes;
    }
    UINT br = 0;
    res = f_read(&fil, (void *)(UINTPTR)dst_addr, fsize, &br);
    f_close(&fil);
    if (res != FR_OK) {
        return -1;
    }
    Xil_DCacheFlushRange((UINTPTR)dst_addr, br);
    if (out_size) {
        *out_size = (uint32_t)br;
    }
    xil_printf("  [SD] Loaded %-28s -> 0x%08X (%u bytes)\r\n", path, dst_addr, (unsigned)br);
    return 0;
}

static int save_ddr_to_file(const char *path, uint32_t src_addr, uint32_t size) {
    FIL fil;
    Xil_DCacheInvalidateRange((UINTPTR)src_addr, size);
    FRESULT res = f_open(&fil, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (res != FR_OK) {
        return -1;
    }
    UINT bw = 0;
    res = f_write(&fil, (const void *)(UINTPTR)src_addr, size, &bw);
    f_close(&fil);
    if (res != FR_OK || bw != size) {
        return -1;
    }
    xil_printf("  [SD] Saved  %-28s <- 0x%08X (%u bytes)\r\n", path, src_addr, (unsigned)bw);
    return 0;
}

static int ends_with_gb(const char *name) {
    size_t n = strlen(name);
    if (n < 3) return 0;
    char c1 = name[n - 3];
    char c2 = name[n - 2];
    char c3 = name[n - 1];
    return (c1 == '.') && (c2 == 'g' || c2 == 'G') && (c3 == 'b' || c3 == 'B');
}

static int ends_with_gbc_or_gb(const char *name) {
    size_t n = strlen(name);
    if (n >= 4 && name[n - 4] == '.' &&
        (name[n - 3] == 'g' || name[n - 3] == 'G') &&
        (name[n - 2] == 'b' || name[n - 2] == 'B') &&
        (name[n - 1] == 'c' || name[n - 1] == 'C')) {
        return 1;
    }
    return ends_with_gb(name);
}

static int load_first_gbc_rom(const char *dir_path, uint32_t dst_addr) {
    DIR dir;
    FILINFO fno;
    if (f_opendir(&dir, dir_path) != FR_OK) {
        return -1;
    }
    int ok = -1;
    while (1) {
        if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == 0) {
            break;
        }
        if (fno.fattrib & AM_DIR) continue;
        if (!ends_with_gbc_or_gb(fno.fname)) continue;

        char full[256];
        size_t dl = strlen(dir_path);
        size_t fl = strlen(fno.fname);
        if (dl + 1 + fl + 1 >= sizeof(full)) continue;
        memcpy(full, dir_path, dl);
        full[dl] = '/';
        memcpy(full + dl + 1, fno.fname, fl + 1);

        if (load_file_to_ddr(full, dst_addr, 0x00800000U, NULL) == 0) {
            ok = 0;
            break;
        }
    }
    f_closedir(&dir);
    return ok;
}

static void load_gb_roms_from_dir(const char *dir_path) {
    DIR dir;
    FILINFO fno;
    if (f_opendir(&dir, dir_path) != FR_OK) {
        return;
    }
    int slot = 0;
    while (slot < 16) {
        if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == 0) {
            break;
        }
        if (fno.fattrib & AM_DIR) continue;
        if (!ends_with_gb(fno.fname)) continue;

        char full[256];
        size_t dl = strlen(dir_path);
        size_t fl = strlen(fno.fname);
        if (dl + 1 + fl + 1 >= sizeof(full)) continue;
        memcpy(full, dir_path, dl);
        full[dl] = '/';
        memcpy(full + dl + 1, fno.fname, fl + 1);

        uint32_t addr = 0x14000000U + (uint32_t)slot * 0x00200000U;
        if (load_file_to_ddr(full, addr, 0x00200000U, NULL) == 0) {
            slot++;
        }
    }
    f_closedir(&dir);
}

static int program_pl_bitstream(const char *bit_path) {
    uint32_t fsize = 0;
    if (load_file_to_ddr(bit_path, BIT_LOAD_ADDR, BIT_MAX_SIZE, &fsize) != 0) {
        xil_printf("  [PL] Bitstream %s not found on SD!\r\n", bit_path);
        return -1;
    }

    uint8_t *buf = (uint8_t *)(UINTPTR)BIT_LOAD_ADDR;

    /* Find Xilinx 7-series sync word (0xAA 0x99 0x55 0x66) to strip .bit header */
    uint32_t sync_off = 0;
    int found = 0;
    for (uint32_t i = 0; i + 4U <= fsize && i < 1024U; i++) {
        if (buf[i] == 0xAAU && buf[i + 1] == 0x99U && buf[i + 2] == 0x55U && buf[i + 3] == 0x66U) {
            sync_off = i;
            found = 1;
            break;
        }
    }
    if (!found) {
        xil_printf("  [PL] Sync word 0xAA995566 not found in %s!\r\n", bit_path);
        return -1;
    }

    /* Include 48 bytes before sync word (32B 0xFF dummy + bus-width detect + 8B 0xFF).
     * Note: sync_off in .bit files is often NOT 4-byte aligned, so read byte-by-byte
     * and pack big-endian .bit words into 4-byte aligned little-endian PCAP words! */
    uint32_t start_off = (sync_off >= 48U) ? (sync_off - 48U) : sync_off;
    uint32_t raw_bytes = fsize - start_off;
    uint32_t words     = raw_bytes / 4U;
    uint32_t *wptr     = (uint32_t *)(UINTPTR)(BIT_LOAD_ADDR + 0x00800000U); /* 0x18800000, 64B aligned */
    const uint8_t *src = buf + start_off;

    for (uint32_t w = 0; w < words; w++) {
        uint32_t o = w * 4U;
        wptr[w] = ((uint32_t)src[o]     << 24) |
                  ((uint32_t)src[o + 1] << 16) |
                  ((uint32_t)src[o + 2] << 8)  |
                  ((uint32_t)src[o + 3]);
    }
    Xil_DCacheFlushRange((UINTPTR)wptr, words * 4U);

    XDcfg dcfg;
#ifdef SDT
    XDcfg_Config *cfg = XDcfg_LookupConfig(XPAR_XDEVCFG_0_BASEADDR);
#else
    XDcfg_Config *cfg = XDcfg_LookupConfig(XPAR_XDCFG_0_DEVICE_ID);
#endif
    if (!cfg || XDcfg_CfgInitialize(&dcfg, cfg, cfg->BaseAddr) != XST_SUCCESS) {
        xil_printf("  [PL] XDcfg init failed!\r\n");
        return -1;
    }

    /* Enable PCAP and select non-partial (full) configuration */
    XDcfg_EnablePCAP(&dcfg);
    XDcfg_SetControlRegister(&dcfg, XDCFG_CTRL_PCAP_PR_MASK);
    XDcfg_ClearControlRegister(&dcfg, XDCFG_CTRL_PCAP_RATE_EN_MASK);

    /* Assert FPGA resets & isolate PS-PL level shifters before clearing PL */
    *(volatile uint32_t *)0xF8000008U = 0xDF0DU; /* SLCR unlock */
    *(volatile uint32_t *)0xF8000240U = 0x000FU; /* FPGA_RST_CTRL assert */
    *(volatile uint32_t *)0xF8000900U = 0x000AU; /* LVL_SHFTR_EN PS->PL only */

    /* Pulse PCFG_PROG_B low (clear PL) then high and wait for PCFG_INIT */
    XDcfg_IntrClear(&dcfg, 0xFFFFFFFFU);
    XDcfg_SetControlRegister(&dcfg, XDCFG_CTRL_PCFG_PROG_B_MASK);
    XDcfg_ClearControlRegister(&dcfg, XDCFG_CTRL_PCFG_PROG_B_MASK);
    while ((XDcfg_GetStatusRegister(&dcfg) & XDCFG_STATUS_PCFG_INIT_MASK) != 0U) {}
    XDcfg_SetControlRegister(&dcfg, XDCFG_CTRL_PCFG_PROG_B_MASK);
    while ((XDcfg_GetStatusRegister(&dcfg) & XDCFG_STATUS_PCFG_INIT_MASK) == 0U) {}

    /* Configure S_AXI_HP0 for 32-bit mode (exact ps7_post_config writes) BEFORE PL wakes up */
    *(volatile uint32_t *)0xF8008000U |= 0x00000001U; /* AFI0_RDCHAN_CTRL: 32-bit */
    *(volatile uint32_t *)0xF8008014U |= 0x00000001U; /* AFI0_WRCHAN_CTRL: 32-bit */

    /* Enable PS-PL level shifters BEFORE PL starts so first AXI fetch never hangs */
    *(volatile uint32_t *)0xF8000008U = 0xDF0DU; /* SLCR unlock */
    *(volatile uint32_t *)0xF8000900U = 0x000FU; /* LVL_SHFTR_EN */
    *(volatile uint32_t *)0xF8000240U = 0x0000U; /* FPGA_RST_CTRL deassert */

    int st = XDcfg_Transfer(&dcfg, (void *)wptr, words, (void *)XDCFG_DMA_INVALID_ADDRESS, 0, XDCFG_NON_SECURE_PCAP_WRITE);
    if (st != XST_SUCCESS) {
        xil_printf("  [PL] XDcfg_Transfer failed (%d)!\r\n", st);
        return -1;
    }

    while ((XDcfg_IntrGetStatus(&dcfg) & XDCFG_IXR_D_P_DONE_MASK) == 0U) {}
    while ((XDcfg_IntrGetStatus(&dcfg) & XDCFG_IXR_PCFG_DONE_MASK) == 0U) {}

    /* Re-apply ps7_post_config after PL DONE */
    *(volatile uint32_t *)0xF8000008U = 0xDF0DU;
    *(volatile uint32_t *)0xF8000900U = 0x000FU;
    *(volatile uint32_t *)0xF8000240U = 0x0000U;
    *(volatile uint32_t *)0xF8008000U |= 0x00000001U;
    *(volatile uint32_t *)0xF8008014U |= 0x00000001U;
    *(volatile uint32_t *)0xF8000004U = 0x767BU; /* SLCR lock */

    xil_printf("  [PL] Bitstream programmed cleanly (%u words)!\r\n", (unsigned)words);
    return 0;
}

static void flush_saves_to_sd(void) {
    xil_printf("[SD] F12 pressed: flushing Game Boy & DOOM saves to SD...\r\n");
    f_mkdir("0:/saves");
    save_ddr_to_file("0:/saves/gb_sram.bin", GB_SRAM_ADDR, GB_SRAM_SIZE);
    save_ddr_to_file("0:/saves/doom_saves.bin", DOOM_SAV_ADDR, DOOM_SAV_SIZE);
}

int main(void) {
    xil_printf("\r\n=== Ataegina Console Standalone SD Bootloader ===\r\n");

    /* Clear keyboard mailbox */
    publish_keys(0U, 0U);

    /* 1. Mount microSD card */
    FRESULT res = f_mount(&g_fatfs, "0:/", 1);
    if (res != FR_OK) {
        xil_printf("[ERROR] Failed to mount microSD (FR=%d)\r\n", (int)res);
    } else {
        xil_printf("[SD] Mounted 0:/ cleanly. Loading Ataegina DDR3 suite...\r\n");
        load_file_to_ddr("0:/gui.bin",        0x10000000U, 0x00200000U, NULL);
        load_file_to_ddr("0:/pong.bin",       0x10200000U, 0x00200000U, NULL);
        load_file_to_ddr("0:/raycast.bin",    0x10400000U, 0x00200000U, NULL);
        load_file_to_ddr("0:/mandelbrot.bin", 0x10600000U, 0x00200000U, NULL);
        load_file_to_ddr("0:/bad_apple.bin",  0x10800000U, 0x00200000U, NULL);
        load_file_to_ddr("0:/gbc.bin",        0x10A00000U, 0x00200000U, NULL);
        load_file_to_ddr("0:/gameboy.bin",    0x10C00000U, 0x00200000U, NULL);
        load_file_to_ddr("0:/music.bin",      0x10E00000U, 0x001E0000U, NULL);
        load_file_to_ddr("0:/doom.bin",       0x12000000U, 0x01000000U, NULL);

        load_file_to_ddr("0:/doom1.wad",      0x11000000U, 0x01000000U, NULL);
        if (load_file_to_ddr("0:/bad_apple.bapp", 0x19000000U, 0x04000000U, NULL) != 0) {
            load_file_to_ddr("0:/bad_apple_video.bin", 0x19000000U, 0x04000000U, NULL);
        }
        load_file_to_ddr("0:/music_pack.bin", 0x1D000000U, 0x03000000U, NULL);

        /* Load GBC ROM from 0:/gbc/ (or fallback to first ROM in 0:/gb/) at 0x13800000 */
        if (load_first_gbc_rom("0:/gbc", 0x13800000U) != 0) {
            load_first_gbc_rom("0:/gb", 0x13800000U);
        }

        /* Load up to 16 Game Boy ROMs from 0:/gb at 0x14000000+ */
        load_gb_roms_from_dir("0:/gb");

        /* Restore persisted saves if present */
        load_file_to_ddr("0:/saves/gb_sram.bin",    GB_SRAM_ADDR,  GB_SRAM_SIZE,  NULL);
        load_file_to_ddr("0:/saves/doom_saves.bin", DOOM_SAV_ADDR, DOOM_SAV_SIZE, NULL);

        Xil_DCacheFlush();

        /* 2. Program FPGA bitstream AFTER DDR3 is fully loaded */
        program_pl_bitstream("0:/zybo_top.bit");
    }

    /* 3. Start USB OTG Host Keyboard + UART1 fallback bridge */
    xil_printf("[USB] Starting USB0 EHCI HID Keyboard Host + UART1 bridge...\r\n");
    usb_kbd_init();

    uint8_t  uart_state = 0, uart_lo = 0, uart_hi = 0, uart_ext_tmp = 0;
    uint16_t uart_base = 0;
    uint8_t  uart_ext  = 0;
    uint16_t last_pub_base = 0xFFFFU;
    uint8_t  last_pub_ext  = 0xFFU;

    while (1) {
        /* Poll UART1 (optional laptop keyboard_bridge.py) */
        while ((UART1_SR & UART_SR_RXEMPTY) == 0U) {
            uint8_t b = (uint8_t)(UART1_FIFO & 0xFFU);
            switch (uart_state) {
                case 0:
                    if (b == PKT_SYNC) uart_state = 1;
                    else if (b == PKT_EXT) uart_state = 4;
                    else if (b == PKT_PING) {
                        while (UART1_SR & UART_SR_TXFULL) {}
                        UART1_FIFO = 'K';
                    }
                    break;
                case 1: uart_lo = b; uart_state = 2; break;
                case 2: uart_hi = b; uart_state = 3; break;
                case 3:
                    if (b == (uint8_t)(PKT_SYNC ^ uart_lo ^ uart_hi)) {
                        uart_base = (uint16_t)uart_lo | ((uint16_t)uart_hi << 8);
                        uart_state = 0;
                    } else if (b == PKT_SYNC) uart_state = 1;
                    else if (b == PKT_EXT) uart_state = 4;
                    else uart_state = 0;
                    break;
                case 4: uart_ext_tmp = b; uart_state = 5; break;
                case 5:
                    if (b == (uint8_t)(PKT_EXT ^ uart_ext_tmp)) {
                        uart_ext = uart_ext_tmp;
                        uart_state = 0;
                    } else if (b == PKT_SYNC) uart_state = 1;
                    else if (b == PKT_EXT) uart_state = 4;
                    else uart_state = 0;
                    break;
                default: uart_state = 0; break;
            }
        }

        /* Poll USB0 HID Keyboard */
        uint16_t usb_base = 0;
        uint8_t  usb_ext  = 0;
        int      f12_edge = 0;
        usb_kbd_poll(&usb_base, &usb_ext, &f12_edge);

        if (f12_edge) {
            flush_saves_to_sd();
        }

        uint16_t comb_base = usb_base | uart_base;
        uint8_t  comb_ext  = usb_ext  | uart_ext;
        if (comb_base != last_pub_base || comb_ext != last_pub_ext) {
            publish_keys(comb_base, comb_ext);
            last_pub_base = comb_base;
            last_pub_ext  = comb_ext;
        }
    }

    return 0;
}
