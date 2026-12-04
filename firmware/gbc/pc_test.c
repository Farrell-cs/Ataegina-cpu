/*
 * Native Windows 60 FPS Test Runner for Ataegina Game Boy Color (Walnut-CGB + Bezel UI)
 * Build with MSYS2 UCRT64 GCC (zero external libraries required):
 *   gcc -O2 -I../common pc_test.c -lgdi32 -luser32 -lwinmm -o pc_test.exe
 * Usage:
 *   pc_test.exe "path/to/rom.gbc"
 *   pc_test.exe "path/to/rom.gbc" --frames 360 --out preview.bmp
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

static uint8_t g_host_vram[320 * 180];

#include "gbc_ui.h"
#undef VRAM
#define VRAM g_host_vram
#include "gbc_ui.c"

#define ENABLE_SOUND            0
#define ENABLE_LCD              1
#define WALNUT_GB_12_COLOUR     1
#define WALNUT_FULL_GBC_SUPPORT 1
struct gb_s;
#include "walnut_cgb.h"

#define GBC_MAX_ROM_SIZE (8U * 1024U * 1024U)
#define CART_RAM_MAX     (128U * 1024U)

static struct gb_s g_gb;
static uint8_t g_rom[GBC_MAX_ROM_SIZE];
static uint32_t g_rom_mask = 0x7FFFU;
static uint8_t g_cart_ram[CART_RAM_MAX];

static const uint8_t DMG_PALETTE[3][4] = {
    { RGB332(7, 7, 3), RGB332(7, 5, 1), RGB332(5, 2, 0), RGB332(0, 0, 0) },
    { RGB332(7, 7, 3), RGB332(3, 6, 3), RGB332(1, 3, 2), RGB332(0, 0, 0) },
    { RGB332(7, 7, 3), RGB332(5, 6, 1), RGB332(2, 4, 1), RGB332(0, 1, 0) },
};

static uint8_t gb_rom_read_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    return g_rom[addr & g_rom_mask];
}

static uint16_t gb_rom_read16_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    uint32_t a = addr & g_rom_mask;
    return (uint16_t)g_rom[a] | ((uint16_t)g_rom[(a + 1U) & g_rom_mask] << 8);
}

static uint32_t gb_rom_read32_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    uint32_t a = addr & g_rom_mask;
    return (uint32_t)g_rom[a] |
           ((uint32_t)g_rom[(a + 1U) & g_rom_mask] << 8) |
           ((uint32_t)g_rom[(a + 2U) & g_rom_mask] << 16) |
           ((uint32_t)g_rom[(a + 3U) & g_rom_mask] << 24);
}

static uint8_t gb_cart_ram_read_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    return g_cart_ram[addr & (CART_RAM_MAX - 1U)];
}

static void gb_cart_ram_write_cb(struct gb_s *gb, const uint_fast32_t addr, const uint8_t val) {
    (void)gb;
    g_cart_ram[addr & (CART_RAM_MAX - 1U)] = val;
}

static void gb_error_cb(struct gb_s *gb, const enum gb_error_e err, const uint16_t addr) {
    (void)gb;
    fprintf(stderr, "[pc_test] GB error %d at 0x%04X\n", (int)err, (unsigned)addr);
    gbc_ui_draw_error("CPU FAULT", "SEE CONSOLE");
}

static void lcd_draw_line_cb(struct gb_s *gb, const uint8_t *pixels, const uint_fast8_t line) {
    if (line >= GBC_LCD_H) return;
    uint8_t *dst = g_host_vram + (GBC_LCD_Y + line) * SCREEN_W + GBC_LCD_X;
    if (gb->cgb.cgbMode) {
        const uint16_t *pal = gb->cgb.fixPalette;
        for (int x = 0; x < GBC_LCD_W; x++) {
            uint16_t c565 = pal[pixels[x] & 0x3FU];
            dst[x] = (uint8_t)(((c565 >> 8) & 0xE0U) |
                               ((c565 >> 6) & 0x1CU) |
                               ((c565 >> 3) & 0x03U));
        }
    } else {
        for (int x = 0; x < GBC_LCD_W; x++) {
            uint8_t p = pixels[x];
            uint8_t pal_idx = (uint8_t)((p >> 4) & 0x03U);
            if (pal_idx > 2U) pal_idx = 2U;
            dst[x] = DMG_PALETTE[pal_idx][p & 0x03U];
        }
    }
}

/* Expand 320x180 RGB332 VRAM into 320x180 32-bit BGRA (matching Framebuffer_RAM.vhd) */
static uint32_t g_bgra[320 * 180];

static void vram_to_bgra(void) {
    for (int i = 0; i < 320 * 180; i++) {
        uint8_t p = g_host_vram[i];
        uint8_t r3 = (p >> 5) & 7U;
        uint8_t g3 = (p >> 2) & 7U;
        uint8_t b2 = p & 3U;
        uint8_t r8 = (uint8_t)((r3 << 5) | (r3 << 2) | (r3 >> 1));
        uint8_t g8 = (uint8_t)((g3 << 5) | (g3 << 2) | (g3 >> 1));
        uint8_t b8 = (uint8_t)((b2 << 6) | (b2 << 4) | (b2 << 2) | b2);
        g_bgra[i] = ((uint32_t)r8 << 16) | ((uint32_t)g8 << 8) | (uint32_t)b8;
    }
}

static void write_bmp_4x(const char *path) {
    const int W = 320 * 4;
    const int H = 180 * 4;
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "Failed to write %s\n", path);
        return;
    }
    uint32_t row_bytes = (uint32_t)(W * 3);
    uint32_t img_size = row_bytes * (uint32_t)H;
    uint32_t file_size = 54 + img_size;
    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    memcpy(hdr + 2, &file_size, 4);
    uint32_t off = 54;
    memcpy(hdr + 10, &off, 4);
    uint32_t dib = 40;
    memcpy(hdr + 14, &dib, 4);
    int32_t w32 = W, h32 = H;
    memcpy(hdr + 18, &w32, 4);
    memcpy(hdr + 22, &h32, 4);
    uint16_t planes = 1, bpp = 24;
    memcpy(hdr + 26, &planes, 2);
    memcpy(hdr + 28, &bpp, 2);
    memcpy(hdr + 34, &img_size, 4);
    fwrite(hdr, 1, 54, f);

    uint8_t rowbuf[320 * 4 * 3];
    for (int y = H - 1; y >= 0; y--) {
        int sy = y / 4;
        for (int x = 0; x < W; x++) {
            int sx = x / 4;
            uint8_t p = g_host_vram[sy * 320 + sx];
            uint8_t r3 = (p >> 5) & 7U;
            uint8_t g3 = (p >> 2) & 7U;
            uint8_t b2 = p & 3U;
            uint8_t r8 = (uint8_t)((r3 << 5) | (r3 << 2) | (r3 >> 1));
            uint8_t g8 = (uint8_t)((g3 << 5) | (g3 << 2) | (g3 >> 1));
            uint8_t b8 = (uint8_t)((b2 << 6) | (b2 << 4) | (b2 << 2) | b2);
            rowbuf[x * 3 + 0] = b8;
            rowbuf[x * 3 + 1] = g8;
            rowbuf[x * 3 + 2] = r8;
        }
        fwrite(rowbuf, 1, row_bytes, f);
    }
    fclose(f);
    printf("[pc_test] Saved screenshot: %s\n", path);
}

static volatile int g_running = 1;
static volatile uint8_t g_key_joy = 0xFFU;
static volatile int g_req_reset = 0;
static volatile int g_req_fskip = 0;

static void update_keys_from_win32(void) {
    uint8_t joy = 0xFFU;
    if (GetAsyncKeyState('W') & 0x8000 || GetAsyncKeyState(VK_UP) & 0x8000)    joy &= (uint8_t)~JOYPAD_UP;
    if (GetAsyncKeyState('S') & 0x8000 || GetAsyncKeyState(VK_DOWN) & 0x8000)  joy &= (uint8_t)~JOYPAD_DOWN;
    if (GetAsyncKeyState('A') & 0x8000 || GetAsyncKeyState(VK_LEFT) & 0x8000)  joy &= (uint8_t)~JOYPAD_LEFT;
    if (GetAsyncKeyState('D') & 0x8000 || GetAsyncKeyState(VK_RIGHT) & 0x8000) joy &= (uint8_t)~JOYPAD_RIGHT;
    if (GetAsyncKeyState(VK_SPACE) & 0x8000 || GetAsyncKeyState('Z') & 0x8000 || GetAsyncKeyState('Y') & 0x8000)
        joy &= (uint8_t)~JOYPAD_A;
    if (GetAsyncKeyState('F') & 0x8000 || GetAsyncKeyState('J') & 0x8000 || GetAsyncKeyState('X') & 0x8000 || GetAsyncKeyState(VK_CONTROL) & 0x8000)
        joy &= (uint8_t)~JOYPAD_B;
    if (GetAsyncKeyState(VK_RETURN) & 0x8000)
        joy &= (uint8_t)~JOYPAD_START;
    if (GetAsyncKeyState(VK_TAB) & 0x8000 || GetAsyncKeyState(VK_SHIFT) & 0x8000)
        joy &= (uint8_t)~JOYPAD_SELECT;
    g_key_joy = joy;
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY:
            g_running = 0;
            PostQuitMessage(0);
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                g_running = 0;
                PostQuitMessage(0);
            } else if (wp == 'R' && !(lp & (1 << 30))) {
                g_req_reset = 1;
            } else if (wp == '1' && !(lp & (1 << 30))) {
                g_req_fskip = 1;
            }
            return 0;
        default:
            return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <rom.gbc> [--frames N] [--out file.bmp] [--press-start F]\n", argv[0]);
        return 1;
    }

    const char *rom_path = argv[1];
    int headless_frames = 0;
    const char *out_bmp = NULL;
    int press_start_at = -1;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            headless_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out_bmp = argv[++i];
        } else if (strcmp(argv[i], "--press-start") == 0 && i + 1 < argc) {
            press_start_at = atoi(argv[++i]);
        }
    }

    FILE *f = fopen(rom_path, "rb");
    if (!f) {
        fprintf(stderr, "Could not open ROM: %s\n", rom_path);
        return 1;
    }
    size_t n = fread(g_rom, 1, sizeof(g_rom), f);
    fclose(f);
    if (n < 0x150) {
        fprintf(stderr, "ROM too small (%zu bytes)\n", n);
        return 1;
    }

    uint32_t pow2 = 32768U;
    while (pow2 < n && pow2 < GBC_MAX_ROM_SIZE) pow2 <<= 1;
    g_rom_mask = pow2 - 1U;
    memset(g_cart_ram, 0, sizeof(g_cart_ram));

    gbc_ui_draw_bezel(1);

    enum gb_init_error_e ret = gb_init(
        &g_gb,
        gb_rom_read_cb,
        gb_rom_read16_cb,
        gb_rom_read32_cb,
        gb_cart_ram_read_cb,
        gb_cart_ram_write_cb,
        gb_error_cb,
        NULL
    );
    if (ret != GB_INIT_NO_ERROR) {
        fprintf(stderr, "gb_init failed: %d\n", (int)ret);
        return 1;
    }

    char title[20] = {0};
    gb_get_rom_name(&g_gb, title);
    printf("[pc_test] Loaded '%s' (%zu bytes, cgbMode=%d, mbc=%d)\n",
           title, n, (int)g_gb.cgb.cgbMode, (int)g_gb.mbc);

    gb_init_lcd(&g_gb, lcd_draw_line_cb);

    if (headless_frames > 0) {
        for (int frame = 0; frame < headless_frames; frame++) {
            uint8_t joy = 0xFFU;
            if (press_start_at >= 0 && frame >= press_start_at && frame < press_start_at + 6) {
                joy &= (uint8_t)~JOYPAD_START;
            }
            if (press_start_at >= 0 && frame >= press_start_at + 60 && frame < press_start_at + 66) {
                joy &= (uint8_t)~JOYPAD_A;
            }
            g_gb.direct.joypad = joy;
            gb_run_frame(&g_gb);
        }
        if (out_bmp) {
            write_bmp_4x(out_bmp);
        }
        return 0;
    }

    /* Live Win32 GDI Window (960x540 client = 3x scale of 320x180) */
    timeBeginPeriod(1);
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "AtaeginaGBCWin";
    RegisterClassA(&wc);

    RECT rc = {0, 0, 960, 540};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    char wtitle[128];
    snprintf(wtitle, sizeof(wtitle), "Ataegina GBC Test - %s (WASD/Arrows, Space=A, F=B, Enter=Start, Tab=Select)", title);
    HWND hwnd = CreateWindowExA(
        0, wc.lpszClassName, wtitle,
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, wc.hInstance, NULL
    );

    BITMAPINFO bmi = {0};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = 320;
    bmi.bmiHeader.biHeight = -180; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdc = GetDC(hwnd);
    DWORD next_ms = timeGetTime();
    DWORD last_led_ms = next_ms;
    int led_bright = 1;

    while (g_running) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) break;

        if (GetForegroundWindow() == hwnd) {
            update_keys_from_win32();
        } else {
            g_key_joy = 0xFFU;
        }
        if (g_req_reset) {
            g_req_reset = 0;
            gb_reset(&g_gb);
        }
        if (g_req_fskip) {
            g_req_fskip = 0;
            g_gb.direct.frame_skip = !g_gb.direct.frame_skip;
        }

        g_gb.direct.joypad = g_key_joy;
        gb_run_frame(&g_gb);

        DWORD now = timeGetTime();
        if (now - last_led_ms >= 600) {
            last_led_ms = now;
            led_bright = !led_bright;
            gbc_ui_set_power_led(led_bright);
        }

        vram_to_bgra();
        RECT cr;
        GetClientRect(hwnd, &cr);
        StretchDIBits(
            hdc,
            0, 0, cr.right, cr.bottom,
            0, 0, 320, 180,
            g_bgra, &bmi, DIB_RGB_COLORS, SRCCOPY
        );

        next_ms += 17;
        DWORD cur = timeGetTime();
        if ((int32_t)(next_ms - cur) > 1) {
            Sleep(next_ms - cur);
        } else if ((int32_t)(cur - next_ms) > 60) {
            next_ms = cur;
        }
    }

    ReleaseDC(hwnd, hdc);
    timeEndPeriod(1);
    return 0;
}
