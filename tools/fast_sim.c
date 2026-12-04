/*
 * Ataegina-CPU Fast Native RV32IM SoC Simulator (60 FPS, ~73.75 MHz Pacing)
 *
 * Executes the actual compiled RISC-V binaries from firmware/gui/dist/
 * (Home OS GUI, Pong, Raycaster, Mandelbrot, Bad Apple, GBC, DOOM) at full
 * real-time speed on Windows using Win32 GDI — no GHDL or FPGA required.
 *
 * Build with MSYS2 UCRT64 GCC:
 *   gcc -O3 tools/fast_sim.c -lgdi32 -luser32 -lwinmm -o tools/fast_sim.exe
 *
 * Usage:
 *   tools/fast_sim.exe
 *   tools/fast_sim.exe --gbc "path/to/game.gbc"
 *   tools/fast_sim.exe --turbo
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#define DDR3_BASE 0x10000000U
#define DDR3_SIZE (64U * 1024U * 1024U) /* 0x10000000 - 0x13FFFFFF */

#define VRAM_BASE 0x80000000U
#define VRAM_W    320
#define VRAM_H    180
#define VRAM_SIZE 65536U

#define MMIO_BUTTONS  0x80010000U
#define MMIO_TIMER_MS 0x80010004U

/* Shared keyboard mailbox (matches firmware/common/keyboard.h) */
#define KBD_STATE_ADDR 0x10FF0000U
#define KBD_EXT_ADDR   0x10FF0008U
#define KBD_MAGIC      0x4B42U

/* 73.75 MHz / 60 Hz ~= 1.23M instructions per 16.7ms frame */
#define CYCLES_PER_FRAME_74MHZ 1230000U

static uint8_t  g_imem_dmem[8192];
static uint8_t *g_ddr = NULL;
static uint8_t  g_vram[VRAM_SIZE];
static uint32_t g_regs[32];
static uint32_t g_pc = 0x10000000U;
static uint32_t g_buttons = 0U;
static uint32_t g_timer_ms = 0U;
static uint32_t g_start_ms = 0U;
static uint32_t g_bgra[VRAM_W * VRAM_H];

static int load_bin(const char *path, uint32_t addr) {
    if (addr < DDR3_BASE || addr >= DDR3_BASE + DDR3_SIZE) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t off = addr - DDR3_BASE;
    size_t n = fread(g_ddr + off, 1, DDR3_SIZE - off, f);
    fclose(f);
    printf("[fast_sim] Loaded %9zu bytes: %s -> 0x%08X\n", n, path, addr);
    return 1;
}

static int load_first_matching(const char *pattern, const char *dir_prefix, uint32_t addr) {
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    char full[MAX_PATH];
    snprintf(full, sizeof(full), "%s/%s", dir_prefix, fd.cFileName);
    FindClose(h);
    return load_bin(full, addr);
}

static inline uint32_t mem_read32_fast(uint32_t addr) {
    if (addr >= DDR3_BASE && addr + 4U <= DDR3_BASE + DDR3_SIZE) {
        uint32_t off = addr - DDR3_BASE;
        return *(const uint32_t *)(g_ddr + off);
    }
    if (addr < 8192U) {
        return *(const uint32_t *)(g_imem_dmem + addr);
    }
    if (addr >= VRAM_BASE && addr < VRAM_BASE + VRAM_SIZE) {
        return *(const uint32_t *)(g_vram + (addr - VRAM_BASE));
    }
    if (addr == MMIO_BUTTONS) return g_buttons;
    if (addr == MMIO_TIMER_MS) return g_timer_ms;
    return 0U;
}

static inline uint32_t mem_read(uint32_t addr, int size, int is_signed) {
    uint32_t v = 0;
    if (addr >= DDR3_BASE && addr < DDR3_BASE + DDR3_SIZE) {
        uint32_t off = addr - DDR3_BASE;
        if (size == 4 && (off & 3U) == 0U) {
            v = *(const uint32_t *)(g_ddr + off);
        } else if (size == 2 && (off & 1U) == 0U && off + 2U <= DDR3_SIZE) {
            v = *(const uint16_t *)(g_ddr + off);
        } else if (size == 1) {
            v = g_ddr[off];
        } else {
            for (int i = 0; i < size && off + (uint32_t)i < DDR3_SIZE; i++) {
                v |= ((uint32_t)g_ddr[off + (uint32_t)i]) << (8 * i);
            }
        }
    } else if (addr < 8192U) {
        for (int i = 0; i < size && addr + (uint32_t)i < 8192U; i++) {
            v |= ((uint32_t)g_imem_dmem[addr + (uint32_t)i]) << (8 * i);
        }
    } else if (addr >= VRAM_BASE && addr < VRAM_BASE + VRAM_SIZE) {
        uint32_t off = addr - VRAM_BASE;
        for (int i = 0; i < size && off + (uint32_t)i < VRAM_SIZE; i++) {
            v |= ((uint32_t)g_vram[off + (uint32_t)i]) << (8 * i);
        }
    } else if (addr == MMIO_BUTTONS) {
        v = g_buttons;
    } else if (addr == MMIO_TIMER_MS) {
        v = g_timer_ms;
    }

    if (is_signed) {
        if (size == 1 && (v & 0x80U))   v |= 0xFFFFFF00U;
        if (size == 2 && (v & 0x8000U)) v |= 0xFFFF0000U;
    }
    return v;
}

static inline void mem_write(uint32_t addr, int size, uint32_t val) {
    if (addr >= DDR3_BASE && addr < DDR3_BASE + DDR3_SIZE) {
        uint32_t off = addr - DDR3_BASE;
        if (size == 4 && (off & 3U) == 0U) {
            *(uint32_t *)(g_ddr + off) = val;
        } else if (size == 2 && (off & 1U) == 0U && off + 2U <= DDR3_SIZE) {
            *(uint16_t *)(g_ddr + off) = (uint16_t)val;
        } else if (size == 1) {
            g_ddr[off] = (uint8_t)val;
        } else {
            for (int i = 0; i < size && off + (uint32_t)i < DDR3_SIZE; i++) {
                g_ddr[off + (uint32_t)i] = (uint8_t)(val >> (8 * i));
            }
        }
    } else if (addr < 8192U) {
        for (int i = 0; i < size && addr + (uint32_t)i < 8192U; i++) {
            g_imem_dmem[addr + (uint32_t)i] = (uint8_t)(val >> (8 * i));
        }
    } else if (addr >= VRAM_BASE && addr < VRAM_BASE + VRAM_SIZE) {
        uint32_t off = addr - VRAM_BASE;
        for (int i = 0; i < size && off + (uint32_t)i < VRAM_SIZE; i++) {
            g_vram[off + (uint32_t)i] = (uint8_t)(val >> (8 * i));
        }
    }
}

static inline int32_t sign_ext(uint32_t val, int bits) {
    uint32_t m = 1U << (bits - 1);
    return (int32_t)((val ^ m) - m);
}

static void step_n(uint32_t n) {
    for (uint32_t step = 0; step < n; step++) {
        uint32_t inst = mem_read32_fast(g_pc);
        uint32_t opcode = inst & 0x7FU;
        uint32_t rd     = (inst >> 7) & 0x1FU;
        uint32_t funct3 = (inst >> 12) & 0x07U;
        uint32_t rs1    = (inst >> 15) & 0x1FU;
        uint32_t rs2    = (inst >> 20) & 0x1FU;
        uint32_t funct7 = (inst >> 25) & 0x7FU;
        uint32_t next_pc = g_pc + 4U;

        switch (opcode) {
            case 0x37: /* LUI */
                if (rd) g_regs[rd] = inst & 0xFFFFF000U;
                break;
            case 0x17: /* AUIPC */
                if (rd) g_regs[rd] = g_pc + (inst & 0xFFFFF000U);
                break;
            case 0x6F: { /* JAL */
                uint32_t raw = ((inst >> 31) << 20) |
                               (((inst >> 12) & 0xFFU) << 12) |
                               (((inst >> 20) & 1U) << 11) |
                               (((inst >> 21) & 0x3FFU) << 1);
                if (rd) g_regs[rd] = next_pc;
                next_pc = g_pc + (uint32_t)sign_ext(raw, 21);
                break;
            }
            case 0x67: { /* JALR */
                uint32_t t = (g_regs[rs1] + (uint32_t)sign_ext(inst >> 20, 12)) & ~1U;
                if (rd) g_regs[rd] = next_pc;
                next_pc = t;
                break;
            }
            case 0x63: { /* Branch */
                uint32_t raw = ((inst >> 31) << 12) |
                               (((inst >> 7) & 1U) << 11) |
                               (((inst >> 25) & 0x3FU) << 5) |
                               (((inst >> 8) & 0x0FU) << 1);
                int32_t off = sign_ext(raw, 13);
                uint32_t a = g_regs[rs1], b = g_regs[rs2];
                int take = 0;
                switch (funct3) {
                    case 0: take = (a == b); break;
                    case 1: take = (a != b); break;
                    case 4: take = ((int32_t)a < (int32_t)b); break;
                    case 5: take = ((int32_t)a >= (int32_t)b); break;
                    case 6: take = (a < b); break;
                    case 7: take = (a >= b); break;
                }
                if (take) next_pc = g_pc + (uint32_t)off;
                break;
            }
            case 0x03: { /* Load */
                uint32_t addr = g_regs[rs1] + (uint32_t)sign_ext(inst >> 20, 12);
                uint32_t v = 0;
                switch (funct3) {
                    case 0: v = mem_read(addr, 1, 1); break;
                    case 1: v = mem_read(addr, 2, 1); break;
                    case 2: v = mem_read(addr, 4, 0); break;
                    case 4: v = mem_read(addr, 1, 0); break;
                    case 5: v = mem_read(addr, 2, 0); break;
                }
                if (rd) g_regs[rd] = v;
                break;
            }
            case 0x23: { /* Store */
                uint32_t raw = ((inst >> 25) << 5) | ((inst >> 7) & 0x1FU);
                uint32_t addr = g_regs[rs1] + (uint32_t)sign_ext(raw, 12);
                uint32_t v = g_regs[rs2];
                if (funct3 == 0) mem_write(addr, 1, v);
                else if (funct3 == 1) mem_write(addr, 2, v);
                else if (funct3 == 2) mem_write(addr, 4, v);
                break;
            }
            case 0x13: { /* OP-IMM */
                int32_t imm = sign_ext(inst >> 20, 12);
                uint32_t uimm = (uint32_t)imm;
                uint32_t a = g_regs[rs1];
                uint32_t res = 0;
                uint32_t shamt = (inst >> 20) & 0x1FU;
                switch (funct3) {
                    case 0: res = a + uimm; break;
                    case 1: res = a << shamt; break;
                    case 2: res = ((int32_t)a < imm) ? 1U : 0U; break;
                    case 3: res = (a < uimm) ? 1U : 0U; break;
                    case 4: res = a ^ uimm; break;
                    case 5: res = (funct7 & 0x20U) ? (uint32_t)((int32_t)a >> shamt) : (a >> shamt); break;
                    case 6: res = a | uimm; break;
                    case 7: res = a & uimm; break;
                }
                if (rd) g_regs[rd] = res;
                break;
            }
            case 0x33: { /* OP + M-extension */
                uint32_t a = g_regs[rs1], b = g_regs[rs2];
                uint32_t res = 0;
                if (funct7 == 0x01U) {
                    switch (funct3) {
                        case 0: res = (uint32_t)((int32_t)a * (int32_t)b); break;
                        case 1: res = (uint32_t)(((int64_t)(int32_t)a * (int64_t)(int32_t)b) >> 32); break;
                        case 2: res = (uint32_t)(((int64_t)(int32_t)a * (uint64_t)b) >> 32); break;
                        case 3: res = (uint32_t)(((uint64_t)a * (uint64_t)b) >> 32); break;
                        case 4: {
                            int32_t sa = (int32_t)a, sb = (int32_t)b;
                            if (sb == 0) res = 0xFFFFFFFFU;
                            else if (sa == INT32_MIN && sb == -1) res = (uint32_t)INT32_MIN;
                            else res = (uint32_t)(sa / sb);
                            break;
                        }
                        case 5: res = (b == 0U) ? 0xFFFFFFFFU : (a / b); break;
                        case 6: {
                            int32_t sa = (int32_t)a, sb = (int32_t)b;
                            if (sb == 0) res = a;
                            else if (sa == INT32_MIN && sb == -1) res = 0U;
                            else res = (uint32_t)(sa % sb);
                            break;
                        }
                        case 7: res = (b == 0U) ? a : (a % b); break;
                    }
                } else {
                    uint32_t shamt = b & 0x1FU;
                    switch (funct3) {
                        case 0: res = (funct7 & 0x20U) ? (a - b) : (a + b); break;
                        case 1: res = a << shamt; break;
                        case 2: res = ((int32_t)a < (int32_t)b) ? 1U : 0U; break;
                        case 3: res = (a < b) ? 1U : 0U; break;
                        case 4: res = a ^ b; break;
                        case 5: res = (funct7 & 0x20U) ? (uint32_t)((int32_t)a >> shamt) : (a >> shamt); break;
                        case 6: res = a | b; break;
                        case 7: res = a & b; break;
                    }
                }
                if (rd) g_regs[rd] = res;
                break;
            }
            default:
                break;
        }
        g_regs[0] = 0U;
        g_pc = next_pc;
    }
}

static void publish_keyboard(void) {
    uint16_t mask = 0U;
    uint8_t ext = 0U;

    if (GetAsyncKeyState('W') & 0x8000 || GetAsyncKeyState(VK_UP) & 0x8000)       mask |= (1U << 0);
    if (GetAsyncKeyState('S') & 0x8000 || GetAsyncKeyState(VK_DOWN) & 0x8000)     mask |= (1U << 1);
    if (GetAsyncKeyState('A') & 0x8000 || GetAsyncKeyState(VK_LEFT) & 0x8000)     mask |= (1U << 2);
    if (GetAsyncKeyState('D') & 0x8000 || GetAsyncKeyState(VK_RIGHT) & 0x8000)    mask |= (1U << 3);
    if (GetAsyncKeyState('Q') & 0x8000)                                           mask |= (1U << 4);
    if (GetAsyncKeyState('E') & 0x8000)                                           mask |= (1U << 5);
    if (GetAsyncKeyState('F') & 0x8000 || GetAsyncKeyState('J') & 0x8000 || GetAsyncKeyState(VK_CONTROL) & 0x8000)
        mask |= (1U << 6);
    if (GetAsyncKeyState(VK_SPACE) & 0x8000)                                      mask |= (1U << 7);
    if (GetAsyncKeyState(VK_RETURN) & 0x8000)                                     mask |= (1U << 8);
    if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)                                     mask |= (1U << 9);
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000)                                      mask |= (1U << 10);
    if (GetAsyncKeyState('R') & 0x8000)                                           mask |= (1U << 11);
    if (GetAsyncKeyState(VK_BACK) & 0x8000)                                       mask |= (1U << 12);
    if (GetAsyncKeyState(VK_TAB) & 0x8000)                                        mask |= (1U << 13);
    if (GetAsyncKeyState('Y') & 0x8000)                                           mask |= (1U << 14);
    if (GetAsyncKeyState('N') & 0x8000)                                           mask |= (1U << 15);

    for (int i = 0; i < 7; i++) {
        if (GetAsyncKeyState('1' + i) & 0x8000) ext |= (uint8_t)(1U << i);
    }

    *(uint32_t *)(g_ddr + (KBD_STATE_ADDR - DDR3_BASE)) = ((uint32_t)KBD_MAGIC << 16) | mask;
    *(uint32_t *)(g_ddr + (KBD_EXT_ADDR - DDR3_BASE))   = (uint32_t)ext;

    /* Also mirror basic nav onto hardware buttons 0..2 */
    g_buttons = 0U;
    if (mask & (1U << 2)) g_buttons |= 0x1U;
    if (mask & (1U << 3)) g_buttons |= 0x2U;
    if (mask & (1U << 8)) g_buttons |= 0x4U;
}

static void vram_to_bgra(void) {
    for (int i = 0; i < VRAM_W * VRAM_H; i++) {
        uint8_t p = g_vram[i];
        uint8_t r3 = (p >> 5) & 7U;
        uint8_t g3 = (p >> 2) & 7U;
        uint8_t b2 = p & 3U;
        uint8_t r8 = (uint8_t)((r3 << 5) | (r3 << 2) | (r3 >> 1));
        uint8_t g8 = (uint8_t)((g3 << 5) | (g3 << 2) | (g3 >> 1));
        uint8_t b8 = (uint8_t)((b2 << 6) | (b2 << 4) | (b2 << 2) | b2);
        g_bgra[i] = ((uint32_t)r8 << 16) | ((uint32_t)g8 << 8) | (uint32_t)b8;
    }
}

static volatile int g_running = 1;

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void)wp; (void)lp;
    if (msg == WM_CLOSE || msg == WM_DESTROY) {
        g_running = 0;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int main(int argc, char **argv) {
    const char *gbc_override = NULL;
    int turbo = 0;
    int headless_frames = 0;
    const char *out_bmp = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--gbc") == 0 && i + 1 < argc) gbc_override = argv[++i];
        else if (strcmp(argv[i], "--entry") == 0 && i + 1 < argc) g_pc = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--turbo") == 0) turbo = 1;
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) headless_frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out_bmp = argv[++i];
    }

    g_ddr = (uint8_t *)calloc(DDR3_SIZE, 1);
    if (!g_ddr) {
        fprintf(stderr, "Failed to allocate 64 MB simulated DDR3\n");
        return 1;
    }

    if (!load_bin("firmware/gui/dist/gui.bin", 0x10000000U)) {
        fprintf(stderr, "Error: firmware/gui/dist/gui.bin not found. Run from repo root.\n");
        return 1;
    }
    load_bin("firmware/gui/dist/pong.bin",       0x10200000U);
    load_bin("firmware/gui/dist/raycast.bin",    0x10400000U);
    load_bin("firmware/gui/dist/mandelbrot.bin", 0x10600000U);
    load_bin("firmware/gui/dist/bad_apple.bin",  0x10800000U);
    load_bin("firmware/gui/dist/gbc.bin",        0x10A00000U);
    load_bin("firmware/gui/dist/doom.bin",       0x12000000U);
    load_bin("firmware/doom/doom1.wad",          0x11000000U);
    load_bin("firmware/bad_apple/bad_apple.bapp",0x13000000U);

    if (gbc_override) {
        load_bin(gbc_override, 0x13800000U);
    } else if (!load_first_matching("firmware/gbc/*.gbc", "firmware/gbc", 0x13800000U)) {
        load_first_matching("firmware/gbc/*.gb", "firmware/gbc", 0x13800000U);
    }

    if (headless_frames > 0) {
        for (int f = 0; f < headless_frames; f++) {
            g_timer_ms = (uint32_t)(f * 17);
            *(uint32_t *)(g_ddr + (KBD_STATE_ADDR - DDR3_BASE)) = ((uint32_t)KBD_MAGIC << 16);
            step_n(CYCLES_PER_FRAME_74MHZ);
        }
        if (out_bmp) {
            FILE *fp = fopen(out_bmp, "wb");
            if (fp) {
                const int W = VRAM_W * 4, H = VRAM_H * 4;
                uint32_t img = (uint32_t)(W * H * 3), fsz = 54 + img, off = 54, dib = 40;
                uint16_t pl = 1, bpp = 24;
                uint8_t hdr[54] = {0};
                hdr[0] = 'B'; hdr[1] = 'M';
                memcpy(hdr + 2, &fsz, 4); memcpy(hdr + 10, &off, 4);
                memcpy(hdr + 14, &dib, 4);
                int32_t w32 = W, h32 = H;
                memcpy(hdr + 18, &w32, 4); memcpy(hdr + 22, &h32, 4);
                memcpy(hdr + 26, &pl, 2); memcpy(hdr + 28, &bpp, 2);
                memcpy(hdr + 34, &img, 4);
                fwrite(hdr, 1, 54, fp);
                uint8_t row[VRAM_W * 4 * 3];
                for (int y = H - 1; y >= 0; y--) {
                    int sy = y / 4;
                    for (int x = 0; x < W; x++) {
                        uint8_t p = g_vram[sy * VRAM_W + (x / 4)];
                        uint8_t r3 = (p >> 5) & 7U, g3 = (p >> 2) & 7U, b2 = p & 3U;
                        row[x * 3 + 0] = (uint8_t)((b2 << 6) | (b2 << 4) | (b2 << 2) | b2);
                        row[x * 3 + 1] = (uint8_t)((g3 << 5) | (g3 << 2) | (g3 >> 1));
                        row[x * 3 + 2] = (uint8_t)((r3 << 5) | (r3 << 2) | (r3 >> 1));
                    }
                    fwrite(row, 1, (size_t)(W * 3), fp);
                }
                fclose(fp);
            }
        }
        return 0;
    }

    timeBeginPeriod(1);
    g_start_ms = timeGetTime();

    WNDCLASSA wc = {0};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "AtaeginaFastSim";
    RegisterClassA(&wc);

    RECT rc = {0, 0, 960, 540};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExA(
        0, wc.lpszClassName,
        "Ataegina OS Fast RV32IM Simulator (A/D:Nav, Enter:Play, Bksp:Home)",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, wc.hInstance, NULL
    );

    BITMAPINFO bmi = {0};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = VRAM_W;
    bmi.bmiHeader.biHeight = -VRAM_H;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdc = GetDC(hwnd);
    DWORD next_ms = timeGetTime();

    while (g_running) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) break;

        if (GetForegroundWindow() == hwnd) {
            publish_keyboard();
        } else {
            *(uint32_t *)(g_ddr + (KBD_STATE_ADDR - DDR3_BASE)) = ((uint32_t)KBD_MAGIC << 16);
            g_buttons = 0U;
        }

        g_timer_ms = timeGetTime() - g_start_ms;
        step_n(turbo ? (CYCLES_PER_FRAME_74MHZ * 2U) : CYCLES_PER_FRAME_74MHZ);

        vram_to_bgra();
        RECT cr;
        GetClientRect(hwnd, &cr);
        StretchDIBits(
            hdc, 0, 0, cr.right, cr.bottom,
            0, 0, VRAM_W, VRAM_H,
            g_bgra, &bmi, DIB_RGB_COLORS, SRCCOPY
        );

        next_ms += 16;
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
