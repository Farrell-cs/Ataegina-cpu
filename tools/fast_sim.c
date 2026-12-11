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
#define DDR3_SIZE (256U * 1024U * 1024U) /* 0x10000000 - 0x1FFFFFFF (256 MB) */

#define VRAM_BASE 0x80000000U
#define VRAM_W    320
#define VRAM_H    180
#define VRAM_SIZE 65536U

#define MMIO_BUTTONS    0x80010000U
#define MMIO_TIMER_MS   0x80010004U

#define MMIO_AUDIO_CTRL 0x80020000U
#define MMIO_AUDIO_STAT 0x80020004U
#define MMIO_AUDIO_DATA 0x80020008U
#define MMIO_AUDIO_FLSH 0x8002000CU

/* Shared keyboard mailbox (matches firmware/common/keyboard.h) */
#define KBD_STATE_ADDR 0x10FF0000U
#define KBD_EXT_ADDR   0x10FF0008U
#define KBD_MAGIC      0x4B42U

/* 73.728 MHz / 60 Hz = 1,228,800 instructions/frame (exact 800 * 1536 @ 48 kHz) */
#define CYCLES_PER_FRAME_74MHZ 1228800U
#define CYCLES_PER_SLICE       307200U
#define CYCLES_PER_MS          73728U
#define CYCLES_PER_AUDIO_SAMP  1536U

#define PCM_FIFO_CAP  1024U
#define HOST_RING_CAP 16384U
#define WAV_BUFS      12
#define WAV_FRAMES    240

static uint8_t  g_imem_dmem[8192];
static uint8_t *g_ddr = NULL;
static uint8_t  g_vram[VRAM_SIZE];
static uint32_t g_regs[32];
static uint32_t g_pc = 0x10000000U;
static uint32_t g_buttons = 0U;
static uint32_t g_timer_ms = 0U;
static uint32_t g_ms_cyc_acc = 0U;
static uint32_t g_bgra[VRAM_W * VRAM_H];

static uint32_t g_audio_ctrl = 0U;
static uint32_t g_pcm_fifo[PCM_FIFO_CAP];
static uint32_t g_pcm_wr = 0U;
static uint32_t g_pcm_rd = 0U;
static uint32_t g_pcm_cnt = 0U;
static uint32_t g_aud_clk_div = 0U;

static uint32_t g_host_ring[HOST_RING_CAP];
static uint32_t g_host_wr = 0U;
static uint32_t g_host_rd = 0U;
static uint32_t g_host_cnt = 0U;
static uint64_t g_fifo_underflows = 0ULL;
static uint64_t g_audio_samples_total = 0ULL;
static int      g_wav_primed = 0;

static HWAVEOUT g_waveout = NULL;
static WAVEHDR  g_whdr[WAV_BUFS];
static uint32_t g_wbuf[WAV_BUFS][WAV_FRAMES];
static int      g_wbuf_inited = 0;

static uint32_t audio_stat_word(void) {
    uint32_t st = (g_pcm_cnt & 0x7FFU) << 16;
    if (g_pcm_cnt >= PCM_FIFO_CAP) st |= (1U << 0);
    if (g_pcm_cnt == 0U)           st |= (1U << 1);
    if (g_pcm_cnt < (PCM_FIFO_CAP / 2U)) st |= (1U << 2);
    return st;
}

static void audio_fifo_flush(void) {
    g_pcm_wr = 0U;
    g_pcm_rd = 0U;
    g_pcm_cnt = 0U;
    g_host_wr = 0U;
    g_host_rd = 0U;
    g_host_cnt = 0U;
    g_wav_primed = 0;
}

static void audio_fifo_push(uint32_t packed) {
    if (g_pcm_cnt < PCM_FIFO_CAP) {
        g_pcm_fifo[g_pcm_wr] = packed;
        g_pcm_wr = (g_pcm_wr + 1U) & (PCM_FIFO_CAP - 1U);
        g_pcm_cnt++;
    }
}

static inline void audio_hw_tick_sample(void) {
    int pcm_en = ((g_audio_ctrl & (1U << 4)) != 0U) && ((g_audio_ctrl & (1U << 2)) == 0U);
    if (!pcm_en) {
        if (g_pcm_cnt > 0U) {
            g_pcm_rd = (g_pcm_rd + 1U) & (PCM_FIFO_CAP - 1U);
            g_pcm_cnt--;
        }
        return;
    }

    uint32_t s = 0U;
    if (g_pcm_cnt > 0U) {
        s = g_pcm_fifo[g_pcm_rd];
        g_pcm_rd = (g_pcm_rd + 1U) & (PCM_FIFO_CAP - 1U);
        g_pcm_cnt--;
    } else {
        g_fifo_underflows++;
    }
    g_audio_samples_total++;

    if (g_host_cnt >= (HOST_RING_CAP / 2U)) {
        /* Cap queued latency in turbo/fast-forward mode */
        g_host_rd = (g_host_rd + 1U) & (HOST_RING_CAP - 1U);
        g_host_cnt--;
    }
    g_host_ring[g_host_wr] = s;
    g_host_wr = (g_host_wr + 1U) & (HOST_RING_CAP - 1U);
    g_host_cnt++;
}

static void audio_waveout_init(void) {
    WAVEFORMATEX wf = {0};
    wf.wFormatTag      = WAVE_FORMAT_PCM;
    wf.nChannels       = 2;
    wf.nSamplesPerSec  = 48000;
    wf.wBitsPerSample  = 16;
    wf.nBlockAlign     = 4;
    wf.nAvgBytesPerSec = 48000 * 4;
    if (waveOutOpen(&g_waveout, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        g_waveout = NULL;
        return;
    }
    for (int i = 0; i < WAV_BUFS; i++) {
        memset(&g_whdr[i], 0, sizeof(WAVEHDR));
        g_whdr[i].lpData = (LPSTR)g_wbuf[i];
        g_whdr[i].dwBufferLength = WAV_FRAMES * 4;
        waveOutPrepareHeader(g_waveout, &g_whdr[i], sizeof(WAVEHDR));
        g_whdr[i].dwFlags |= WHDR_DONE;
    }
    g_wbuf_inited = 1;
}

static void audio_waveout_pump(void) {
    if (!g_waveout || !g_wbuf_inited) {
        g_host_rd = g_host_wr;
        g_host_cnt = 0U;
        return;
    }

    int in_flight = 0;
    for (int i = 0; i < WAV_BUFS; i++) {
        if ((g_whdr[i].dwFlags & WHDR_DONE) == 0U) {
            in_flight++;
        }
    }

    uint32_t min_needed = g_wav_primed ? WAV_FRAMES : (WAV_FRAMES * 2U);
    if (g_host_cnt < min_needed) {
        return;
    }

    for (int i = 0; i < WAV_BUFS && in_flight < 6 && g_host_cnt >= WAV_FRAMES; i++) {
        if (g_whdr[i].dwFlags & WHDR_DONE) {
            for (int f = 0; f < WAV_FRAMES; f++) {
                g_wbuf[i][f] = g_host_ring[g_host_rd];
                g_host_rd = (g_host_rd + 1U) & (HOST_RING_CAP - 1U);
                g_host_cnt--;
            }
            waveOutWrite(g_waveout, &g_whdr[i], sizeof(WAVEHDR));
            g_wav_primed = 1;
            in_flight++;
        }
    }
}

static void audio_waveout_close(void) {
    if (!g_waveout) return;
    waveOutReset(g_waveout);
    for (int i = 0; i < WAV_BUFS; i++) {
        waveOutUnprepareHeader(g_waveout, &g_whdr[i], sizeof(WAVEHDR));
    }
    waveOutClose(g_waveout);
    g_waveout = NULL;
}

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

static int load_mem_hex(const char *path, uint32_t offset, uint32_t max_bytes) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[128];
    uint32_t words = 0U;
    while (fgets(line, sizeof(line), f) && (words * 4U + 4U) <= max_bytes) {
        char *p = line;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p == '\0' || *p == '#' || *p == '/') continue;
        uint32_t w = (uint32_t)strtoul(p, NULL, 16);
        uint32_t pos = offset + words * 4U;
        g_imem_dmem[pos + 0U] = (uint8_t)(w & 0xFFU);
        g_imem_dmem[pos + 1U] = (uint8_t)((w >> 8) & 0xFFU);
        g_imem_dmem[pos + 2U] = (uint8_t)((w >> 16) & 0xFFU);
        g_imem_dmem[pos + 3U] = (uint8_t)((w >> 24) & 0xFFU);
        words++;
    }
    fclose(f);
    printf("[fast_sim] Loaded %9u words: %s -> 0x%08X\n", words, path, offset);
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
    if (addr == MMIO_AUDIO_CTRL) return g_audio_ctrl;
    if (addr == MMIO_AUDIO_STAT) return audio_stat_word();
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
    } else if (addr == MMIO_AUDIO_CTRL) {
        v = g_audio_ctrl;
    } else if (addr == MMIO_AUDIO_STAT) {
        v = audio_stat_word();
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
    } else if (addr == MMIO_AUDIO_CTRL) {
        g_audio_ctrl = val & 0x1FU;
    } else if (addr == MMIO_AUDIO_DATA) {
        audio_fifo_push(val);
    } else if (addr == MMIO_AUDIO_FLSH) {
        if (val & 1U) audio_fifo_flush();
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

        if (++g_aud_clk_div >= CYCLES_PER_AUDIO_SAMP) {
            g_aud_clk_div = 0U;
            audio_hw_tick_sample();
        }
        if (++g_ms_cyc_acc >= CYCLES_PER_MS) {
            g_ms_cyc_acc = 0U;
            g_timer_ms++;
        }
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
    int diag = 0;
    int headless_frames = 0;
    const char *out_bmp = NULL;
    const char *ddr_load_spec = NULL;
    const char *imem_path = NULL;
    const char *dmem_path = NULL;
    int entry_set = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--gbc") == 0 && i + 1 < argc) gbc_override = argv[++i];
        else if (strcmp(argv[i], "--entry") == 0 && i + 1 < argc) { g_pc = (uint32_t)strtoul(argv[++i], NULL, 0); entry_set = 1; }
        else if (strcmp(argv[i], "--turbo") == 0) turbo = 1;
        else if (strcmp(argv[i], "--diag") == 0) diag = 1;
        else if (strcmp(argv[i], "--ddr-load") == 0 && i + 1 < argc) ddr_load_spec = argv[++i];
        else if (strcmp(argv[i], "--imem") == 0 && i + 1 < argc) imem_path = argv[++i];
        else if (strcmp(argv[i], "--dmem") == 0 && i + 1 < argc) dmem_path = argv[++i];
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) headless_frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out_bmp = argv[++i];
    }
    if (imem_path) {
        if (!load_mem_hex(imem_path, 0x0000U, 4096U)) {
            fprintf(stderr, "Error: failed to load IMEM from %s\n", imem_path);
            return 1;
        }
        if (!entry_set) g_pc = 0x00000000U;
    }
    if (dmem_path) {
        load_mem_hex(dmem_path, 0x1000U, 4096U);
    }

    g_ddr = (uint8_t *)VirtualAlloc(NULL, DDR3_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!g_ddr) {
        fprintf(stderr, "Failed to allocate 256 MB simulated DDR3\n");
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
    load_bin("firmware/gui/dist/gameboy.bin",    0x10C00000U);
    load_bin("firmware/gui/dist/music.bin",      0x10E00000U);
    load_bin("firmware/gui/dist/doom.bin",       0x12000000U);
    load_bin("firmware/doom/doom1.wad",          0x11000000U);
    load_bin("firmware/bad_apple/bad_apple.bapp",0x19000000U);
    load_bin("firmware/music/music_pack.bin",    0x1D000000U);

    if (gbc_override) {
        load_bin(gbc_override, 0x13800000U);
    } else if (!load_first_matching("firmware/gbc/*.gbc", "firmware/gbc", 0x13800000U)) {
        load_first_matching("firmware/gbc/*.gb", "firmware/gbc", 0x13800000U);
    }
    load_first_matching("firmware/gameboy/*.gb", "firmware/gameboy", 0x14000000U);

    if (ddr_load_spec && ddr_load_spec[0] != '\0') {
        char *buf = _strdup(ddr_load_spec);
        if (buf) {
            char *tok = strtok(buf, ";");
            while (tok) {
                char *at = strrchr(tok, '@');
                if (at) {
                    *at = '\0';
                    uint32_t addr = (uint32_t)strtoul(at + 1, NULL, 0);
                    load_bin(tok, addr);
                }
                tok = strtok(NULL, ";");
            }
            free(buf);
        }
    }

    if (headless_frames > 0) {
        LARGE_INTEGER freq, t0, t1;
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);
        for (int f = 0; f < headless_frames; f++) {
            *(uint32_t *)(g_ddr + (KBD_STATE_ADDR - DDR3_BASE)) = ((uint32_t)KBD_MAGIC << 16);
            step_n(CYCLES_PER_FRAME_74MHZ);
            g_host_rd = g_host_wr;
            g_host_cnt = 0U;
        }
        QueryPerformanceCounter(&t1);
        if (diag) {
            double sec = (freq.QuadPart > 0) ? ((double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart) : 0.0;
            double fps = (sec > 0.0) ? ((double)headless_frames / sec) : 0.0;
            printf("[fast_sim] Headless %d frames in %.3f s (%.1f max FPS), audio_samples=%llu, fifo_underflows=%llu, fifo_cnt=%u\n",
                   headless_frames, sec, fps,
                   (unsigned long long)g_audio_samples_total,
                   (unsigned long long)g_fifo_underflows,
                   (unsigned)g_pcm_cnt);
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
    audio_waveout_init();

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
    LARGE_INTEGER qpc_freq, next_qpc;
    QueryPerformanceFrequency(&qpc_freq);
    QueryPerformanceCounter(&next_qpc);
    LONGLONG frame_ticks = qpc_freq.QuadPart / 60LL;
    uint32_t frame_num = 0;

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

        uint32_t slice_cyc = turbo ? (CYCLES_PER_SLICE * 2U) : CYCLES_PER_SLICE;
        for (int s = 0; s < 4; s++) {
            step_n(slice_cyc);
            audio_waveout_pump();
        }

        vram_to_bgra();
        RECT cr;
        GetClientRect(hwnd, &cr);
        StretchDIBits(
            hdc, 0, 0, cr.right, cr.bottom,
            0, 0, VRAM_W, VRAM_H,
            g_bgra, &bmi, DIB_RGB_COLORS, SRCCOPY
        );
        audio_waveout_pump();
        frame_num++;

        if (diag && (frame_num % 120U) == 0U) {
            printf("[fast_sim] frame=%u fifo=%u host_ring=%u underflows=%llu\n",
                   frame_num, (unsigned)g_pcm_cnt, (unsigned)g_host_cnt,
                   (unsigned long long)g_fifo_underflows);
            fflush(stdout);
        }

        next_qpc.QuadPart += frame_ticks;
        LARGE_INTEGER now_qpc;
        QueryPerformanceCounter(&now_qpc);
        LONGLONG rem = next_qpc.QuadPart - now_qpc.QuadPart;
        if (rem > 0) {
            DWORD rem_ms = (DWORD)((rem * 1000LL) / qpc_freq.QuadPart);
            if (rem_ms > 2U) {
                Sleep(rem_ms - 1U);
            }
            do {
                QueryPerformanceCounter(&now_qpc);
            } while (now_qpc.QuadPart < next_qpc.QuadPart);
        } else if ((-rem) > (frame_ticks * 4LL)) {
            next_qpc = now_qpc;
        }
    }

    if (diag) {
        printf("[fast_sim] Exit after %u frames: audio_samples=%llu, fifo_underflows=%llu\n",
               frame_num, (unsigned long long)g_audio_samples_total,
               (unsigned long long)g_fifo_underflows);
    }

    audio_waveout_close();
    ReleaseDC(hwnd, hdc);
    timeEndPeriod(1);
    return 0;
}
