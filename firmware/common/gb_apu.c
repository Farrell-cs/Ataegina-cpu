#include "gb_apu.h"
#include "audio_pcm.h"

/* Integer-only 4-channel Game Boy APU (Pulse1, Pulse2, Wave, Noise)
 * sampled at 48,014 Hz into the hardware PCM_FIFO. */

static const uint8_t DUTY_TABLE[4] = {
    0x01U, /* 12.5% */
    0x81U, /* 25.0% */
    0x87U, /* 50.0% */
    0x7EU, /* 75.0% */
};

static const uint8_t NOISE_DIV_TABLE[8] = { 8U, 16U, 32U, 48U, 64U, 80U, 96U, 112U };

static const uint8_t REG_READ_MASK[0x30] = {
    0x80U, 0x3FU, 0x00U, 0xFFU, 0xBFU, /* FF10..FF14 */
    0xFFU, 0x3FU, 0x00U, 0xFFU, 0xBFU, /* FF15..FF19 */
    0x7FU, 0xFFU, 0x9FU, 0xFFU, 0xBFU, /* FF1A..FF1E */
    0xFFU, 0xFFU, 0x00U, 0x00U, 0xBFU, /* FF1F..FF23 */
    0x00U, 0x00U, 0x70U, 0xFFU, 0xFFU, /* FF24..FF28 */
    0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, /* FF29..FF2D */
    0xFFU, 0xFFU,                      /* FF2E..FF2F */
    0, 0, 0, 0, 0, 0, 0, 0,            /* FF30..FF37 Wave RAM */
    0, 0, 0, 0, 0, 0, 0, 0             /* FF38..FF3F Wave RAM */
};

typedef struct {
    uint8_t  on;
    uint8_t  dac_on;
    uint8_t  duty;
    uint8_t  len_en;
    uint16_t len;
    uint16_t raw_freq;
    uint32_t phase;
    uint32_t inc;

    uint8_t  vol;
    uint8_t  env_init;
    uint8_t  env_dir;
    uint8_t  env_period;
    uint8_t  env_timer;

    /* Ch1 sweep */
    uint8_t  sweep_en;
    uint8_t  sweep_period;
    uint8_t  sweep_dir;
    uint8_t  sweep_shift;
    uint8_t  sweep_timer;
    uint16_t sweep_shadow;
} PulseChan;

typedef struct {
    uint8_t  on;
    uint8_t  dac_on;
    uint8_t  len_en;
    uint16_t len;
    uint16_t raw_freq;
    uint8_t  vol_code;
    uint32_t phase;
    uint32_t inc;
} WaveChan;

typedef struct {
    uint8_t  on;
    uint8_t  dac_on;
    uint8_t  len_en;
    uint16_t len;
    uint8_t  vol;
    uint8_t  env_init;
    uint8_t  env_dir;
    uint8_t  env_period;
    uint8_t  env_timer;
    uint8_t  width7;
    uint16_t lfsr;
    uint32_t acc;
    uint32_t inc;
} NoiseChan;

static uint8_t   g_regs[0x30];
static uint8_t   g_power = 1U;
static uint8_t   g_fs_step = 0U;
static uint32_t  g_fs_acc  = 0U;
static PulseChan g_ch1;
static PulseChan g_ch2;
static WaveChan  g_ch3;
static NoiseChan g_ch4;

static inline uint32_t pulse_calc_inc(uint16_t raw_freq) {
    uint32_t period = (uint32_t)(2048U - (raw_freq & 0x7FFU));
    if (period == 0U) {
        period = 1U;
    }
    /* Synthesized at 24,007 Hz (2x duplicated to 48,014 Hz FIFO) for 2x lower CPU load */
    return (0x57590C2BU / period) << 4;
}

static inline uint32_t wave_calc_inc(uint16_t raw_freq) {
    uint32_t period = (uint32_t)(2048U - (raw_freq & 0x7FFU));
    if (period == 0U) {
        period = 1U;
    }
    return (0x2BAC8615U / period) << 4;
}

static inline uint32_t noise_calc_inc(uint8_t nr43) {
    uint8_t shift = (nr43 >> 4) & 0x0FU;
    if (shift >= 14U) {
        return 0U;
    }
    uint32_t div = (uint32_t)NOISE_DIV_TABLE[nr43 & 0x07U] << shift;
    if (div == 0U) {
        return 0U;
    }
    return (2862544U << 1) / div;
}

static void apu_power_off(void) {
    for (int i = 0; i < 0x20; i++) {
        g_regs[i] = 0U;
    }
    g_power     = 0U;
    g_fs_step   = 0U;
    g_fs_acc    = 0U;
    g_ch1       = (PulseChan){0};
    g_ch2       = (PulseChan){0};
    g_ch3       = (WaveChan){0};
    g_ch4       = (NoiseChan){0};
}

void gb_apu_reset(void) {
    apu_power_off();
    for (int i = 0x20; i < 0x30; i++) {
        g_regs[i] = 0U;
    }
    g_power       = 1U;
    g_regs[0x24]  = 0x77U; /* NR50 */
    g_regs[0x25]  = 0xF3U; /* NR51 */
    g_regs[0x26]  = 0x80U; /* NR52 */
}

uint8_t gb_apu_read(uint16_t addr) {
    if (addr < 0xFF10U || addr > 0xFF3FU) {
        return 0xFFU;
    }
    if (addr == 0xFF26U) {
        return (g_power ? 0x80U : 0x00U) | 0x70U |
               ((g_ch4.on & 1U) << 3) |
               ((g_ch3.on & 1U) << 2) |
               ((g_ch2.on & 1U) << 1) |
               (g_ch1.on & 1U);
    }
    uint16_t idx = addr - 0xFF10U;
    return g_regs[idx] | REG_READ_MASK[idx];
}

static uint16_t calc_sweep_freq(PulseChan *p) {
    uint16_t delta = p->sweep_shadow >> p->sweep_shift;
    uint16_t nf = p->sweep_dir ? (uint16_t)(p->sweep_shadow - delta)
                               : (uint16_t)(p->sweep_shadow + delta);
    if (nf > 2047U) {
        p->on = 0U;
    }
    return nf;
}

void gb_apu_write(uint16_t addr, uint8_t val) {
    if (addr < 0xFF10U || addr > 0xFF3FU) {
        return;
    }
    if (addr >= 0xFF30U) {
        g_regs[addr - 0xFF10U] = val;
        return;
    }
    if (addr == 0xFF26U) {
        if ((val & 0x80U) == 0U) {
            apu_power_off();
        } else if (!g_power) {
            g_power   = 1U;
            g_fs_step = 0U;
            g_fs_acc  = 0U;
        }
        return;
    }
    if (!g_power) {
        return;
    }

    g_regs[addr - 0xFF10U] = val;

    switch (addr) {
        /* Channel 1 (Pulse + Sweep) */
        case 0xFF10U:
            g_ch1.sweep_period = (val >> 4) & 0x07U;
            g_ch1.sweep_dir    = (val >> 3) & 0x01U;
            g_ch1.sweep_shift  = val & 0x07U;
            break;
        case 0xFF11U:
            g_ch1.duty = (val >> 6) & 0x03U;
            g_ch1.len  = (uint16_t)(64U - (val & 0x3FU));
            break;
        case 0xFF12U:
            g_ch1.env_init   = (val >> 4) & 0x0FU;
            g_ch1.env_dir    = (val >> 3) & 0x01U;
            g_ch1.env_period = val & 0x07U;
            g_ch1.dac_on     = (val & 0xF8U) != 0U;
            if (!g_ch1.dac_on) g_ch1.on = 0U;
            break;
        case 0xFF13U:
            g_ch1.raw_freq = (g_ch1.raw_freq & 0x700U) | val;
            g_ch1.inc      = pulse_calc_inc(g_ch1.raw_freq);
            break;
        case 0xFF14U:
            g_ch1.raw_freq = (g_ch1.raw_freq & 0x0FFU) | ((uint16_t)(val & 0x07U) << 8);
            g_ch1.inc      = pulse_calc_inc(g_ch1.raw_freq);
            g_ch1.len_en   = (val >> 6) & 0x01U;
            if (val & 0x80U) {
                if (g_ch1.len == 0U) g_ch1.len = 64U;
                g_ch1.on          = g_ch1.dac_on;
                g_ch1.vol         = g_ch1.env_init;
                g_ch1.env_timer   = g_ch1.env_period;
                g_ch1.sweep_shadow = g_ch1.raw_freq;
                g_ch1.sweep_timer = g_ch1.sweep_period ? g_ch1.sweep_period : 8U;
                g_ch1.sweep_en    = (g_ch1.sweep_period != 0U || g_ch1.sweep_shift != 0U);
                if (g_ch1.sweep_shift != 0U) {
                    (void)calc_sweep_freq(&g_ch1);
                }
            }
            break;

        /* Channel 2 (Pulse) */
        case 0xFF16U:
            g_ch2.duty = (val >> 6) & 0x03U;
            g_ch2.len  = (uint16_t)(64U - (val & 0x3FU));
            break;
        case 0xFF17U:
            g_ch2.env_init   = (val >> 4) & 0x0FU;
            g_ch2.env_dir    = (val >> 3) & 0x01U;
            g_ch2.env_period = val & 0x07U;
            g_ch2.dac_on     = (val & 0xF8U) != 0U;
            if (!g_ch2.dac_on) g_ch2.on = 0U;
            break;
        case 0xFF18U:
            g_ch2.raw_freq = (g_ch2.raw_freq & 0x700U) | val;
            g_ch2.inc      = pulse_calc_inc(g_ch2.raw_freq);
            break;
        case 0xFF19U:
            g_ch2.raw_freq = (g_ch2.raw_freq & 0x0FFU) | ((uint16_t)(val & 0x07U) << 8);
            g_ch2.inc      = pulse_calc_inc(g_ch2.raw_freq);
            g_ch2.len_en   = (val >> 6) & 0x01U;
            if (val & 0x80U) {
                if (g_ch2.len == 0U) g_ch2.len = 64U;
                g_ch2.on        = g_ch2.dac_on;
                g_ch2.vol       = g_ch2.env_init;
                g_ch2.env_timer = g_ch2.env_period;
            }
            break;

        /* Channel 3 (Wave) */
        case 0xFF1AU:
            g_ch3.dac_on = (val >> 7) & 0x01U;
            if (!g_ch3.dac_on) g_ch3.on = 0U;
            break;
        case 0xFF1BU:
            g_ch3.len = (uint16_t)(256U - val);
            break;
        case 0xFF1CU:
            g_ch3.vol_code = (val >> 5) & 0x03U;
            break;
        case 0xFF1DU:
            g_ch3.raw_freq = (g_ch3.raw_freq & 0x700U) | val;
            g_ch3.inc      = wave_calc_inc(g_ch3.raw_freq);
            break;
        case 0xFF1EU:
            g_ch3.raw_freq = (g_ch3.raw_freq & 0x0FFU) | ((uint16_t)(val & 0x07U) << 8);
            g_ch3.inc      = wave_calc_inc(g_ch3.raw_freq);
            g_ch3.len_en   = (val >> 6) & 0x01U;
            if (val & 0x80U) {
                if (g_ch3.len == 0U) g_ch3.len = 256U;
                g_ch3.on    = g_ch3.dac_on;
                g_ch3.phase = 0U;
            }
            break;

        /* Channel 4 (Noise) */
        case 0xFF20U:
            g_ch4.len = (uint16_t)(64U - (val & 0x3FU));
            break;
        case 0xFF21U:
            g_ch4.env_init   = (val >> 4) & 0x0FU;
            g_ch4.env_dir    = (val >> 3) & 0x01U;
            g_ch4.env_period = val & 0x07U;
            g_ch4.dac_on     = (val & 0xF8U) != 0U;
            if (!g_ch4.dac_on) g_ch4.on = 0U;
            break;
        case 0xFF22U:
            g_ch4.width7 = (val >> 3) & 0x01U;
            g_ch4.inc    = noise_calc_inc(val);
            break;
        case 0xFF23U:
            g_ch4.len_en = (val >> 6) & 0x01U;
            if (val & 0x80U) {
                if (g_ch4.len == 0U) g_ch4.len = 64U;
                g_ch4.on        = g_ch4.dac_on;
                g_ch4.vol       = g_ch4.env_init;
                g_ch4.env_timer = g_ch4.env_period;
                g_ch4.lfsr      = 0x7FFFU;
            }
            break;

        default:
            break;
    }

    if (audio_pcm_half_empty()) {
        gb_apu_pump(128U);
    }
}

static void step_env(uint8_t *vol, uint8_t dir, uint8_t period, uint8_t *timer) {
    if (period == 0U) {
        return;
    }
    if (*timer > 0U) {
        (*timer)--;
    }
    if (*timer == 0U) {
        *timer = period;
        if (dir) {
            if (*vol < 15U) (*vol)++;
        } else {
            if (*vol > 0U) (*vol)--;
        }
    }
}

static void step_frame_sequencer(void) {
    if ((g_fs_step & 1U) == 0U) {
        if (g_ch1.len_en && g_ch1.len > 0U && --g_ch1.len == 0U) g_ch1.on = 0U;
        if (g_ch2.len_en && g_ch2.len > 0U && --g_ch2.len == 0U) g_ch2.on = 0U;
        if (g_ch3.len_en && g_ch3.len > 0U && --g_ch3.len == 0U) g_ch3.on = 0U;
        if (g_ch4.len_en && g_ch4.len > 0U && --g_ch4.len == 0U) g_ch4.on = 0U;
    }

    if (g_fs_step == 2U || g_fs_step == 6U) {
        if (g_ch1.sweep_en && g_ch1.on) {
            if (g_ch1.sweep_timer > 0U) {
                g_ch1.sweep_timer--;
            }
            if (g_ch1.sweep_timer == 0U) {
                g_ch1.sweep_timer = g_ch1.sweep_period ? g_ch1.sweep_period : 8U;
                if (g_ch1.sweep_period != 0U) {
                    uint16_t nf = calc_sweep_freq(&g_ch1);
                    if (nf <= 2047U && g_ch1.sweep_shift != 0U) {
                        g_ch1.sweep_shadow = nf;
                        g_ch1.raw_freq     = nf;
                        g_ch1.inc          = pulse_calc_inc(nf);
                        (void)calc_sweep_freq(&g_ch1);
                    }
                }
            }
        }
    }

    if (g_fs_step == 7U) {
        if (g_ch1.on) step_env(&g_ch1.vol, g_ch1.env_dir, g_ch1.env_period, &g_ch1.env_timer);
        if (g_ch2.on) step_env(&g_ch2.vol, g_ch2.env_dir, g_ch2.env_period, &g_ch2.env_timer);
        if (g_ch4.on) step_env(&g_ch4.vol, g_ch4.env_dir, g_ch4.env_period, &g_ch4.env_timer);
    }

    g_fs_step = (uint8_t)((g_fs_step + 1U) & 7U);
}

static void step_noise_lfsr(void) {
    uint16_t xor_bit = (uint16_t)((g_ch4.lfsr ^ (g_ch4.lfsr >> 1)) & 1U);
    g_ch4.lfsr = (uint16_t)((g_ch4.lfsr >> 1) | (xor_bit << 14));
    if (g_ch4.width7) {
        g_ch4.lfsr = (uint16_t)((g_ch4.lfsr & ~(1U << 6)) | (xor_bit << 6));
    }
}

static void render_sample(int16_t *out_l, int16_t *out_r) {
    if (!g_power) {
        *out_l = 0;
        *out_r = 0;
        return;
    }

    g_fs_acc += 1024U; /* 2x step at 24,007 Hz */
    if (g_fs_acc >= 48014U) {
        g_fs_acc -= 48014U;
        step_frame_sequencer();
    }

    int32_t s1 = 0, s2 = 0, s3 = 0, s4 = 0;

    if (g_ch1.on && g_ch1.vol > 0U) {
        g_ch1.phase += g_ch1.inc;
        uint8_t bit = (DUTY_TABLE[g_ch1.duty] >> (g_ch1.phase >> 29)) & 1U;
        s1 = bit ? (int32_t)g_ch1.vol : -(int32_t)g_ch1.vol;
    }

    if (g_ch2.on && g_ch2.vol > 0U) {
        g_ch2.phase += g_ch2.inc;
        uint8_t bit = (DUTY_TABLE[g_ch2.duty] >> (g_ch2.phase >> 29)) & 1U;
        s2 = bit ? (int32_t)g_ch2.vol : -(int32_t)g_ch2.vol;
    }

    if (g_ch3.on && g_ch3.vol_code != 0U) {
        g_ch3.phase += g_ch3.inc;
        uint8_t idx  = (uint8_t)(g_ch3.phase >> 27);
        uint8_t byte = g_regs[0x20U + (idx >> 1)];
        uint8_t nib  = (idx & 1U) ? (byte & 0x0FU) : (byte >> 4);
        int32_t ws   = (int32_t)nib - 8; /* -8..+7 */
        if (g_ch3.vol_code == 2U)      ws >>= 1;
        else if (g_ch3.vol_code == 3U) ws >>= 2;
        s3 = ws * 2;
    }

    if (g_ch4.on && g_ch4.vol > 0U) {
        g_ch4.acc += g_ch4.inc;
        uint32_t ticks = g_ch4.acc >> 16;
        g_ch4.acc &= 0xFFFFU;
        if (ticks > 4U) ticks = 4U;
        while (ticks-- > 0U) {
            step_noise_lfsr();
        }
        s4 = ((g_ch4.lfsr & 1U) == 0U) ? (int32_t)g_ch4.vol : -(int32_t)g_ch4.vol;
    }

    uint8_t nr50 = g_regs[0x24];
    uint8_t nr51 = g_regs[0x25];
    int32_t l_mix = 0;
    int32_t r_mix = 0;

    if (nr51 & 0x10U) l_mix += s1;
    if (nr51 & 0x20U) l_mix += s2;
    if (nr51 & 0x40U) l_mix += s3;
    if (nr51 & 0x80U) l_mix += s4;

    if (nr51 & 0x01U) r_mix += s1;
    if (nr51 & 0x02U) r_mix += s2;
    if (nr51 & 0x04U) r_mix += s3;
    if (nr51 & 0x08U) r_mix += s4;

    int32_t l_vol = (int32_t)(((nr50 >> 4) & 0x07U) + 1U);
    int32_t r_vol = (int32_t)((nr50 & 0x07U) + 1U);

    *out_l = (int16_t)(l_mix * l_vol * 64);
    *out_r = (int16_t)(r_mix * r_vol * 64);
}

void gb_apu_pump(uint32_t max_samples) {
    while (max_samples > 0U && audio_pcm_occupancy() < 896U) {
        int16_t l, r;
        render_sample(&l, &r);
        audio_pcm_push_sample(l, r);
        if (max_samples > 1U) {
            audio_pcm_push_sample(l, r);
            max_samples -= 2U;
        } else {
            max_samples = 0U;
        }
    }
}
