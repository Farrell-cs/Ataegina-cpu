#include "audio_pcm.h"

#define AUDIO_VOL_PTR ((volatile uint32_t *)AUDIO_VOL_ADDR)

static uint8_t  g_pcm_vol   = AUDIO_VOL_DEFAULT;

static int      g_sfx_active = 0;
static uint32_t g_sfx_phase  = 0U;
static uint32_t g_sfx_inc1   = 0U;
static uint32_t g_sfx_inc2   = 0U;
static uint32_t g_sfx_total  = 1U;
static uint32_t g_sfx_half   = 0U;
static uint32_t g_sfx_left   = 0U;
static int32_t  g_sfx_amp    = 0;
static int      g_sfx_noise  = 0;
static uint32_t g_sfx_lfsr   = 0xACE1U;

void audio_pcm_flush(void) {
    AUDIO_PCM_FLUSH_REG = 1U;
}

uint8_t audio_pcm_get_volume(void) {
    uint32_t raw = *AUDIO_VOL_PTR;
    if ((raw >> 16) != AUDIO_VOL_MAGIC) {
        g_pcm_vol = AUDIO_VOL_DEFAULT;
        *AUDIO_VOL_PTR = ((uint32_t)AUDIO_VOL_MAGIC << 16) | (uint32_t)g_pcm_vol;
        return g_pcm_vol;
    }
    g_pcm_vol = (uint8_t)(raw & 0xFFU);
    return g_pcm_vol;
}

void audio_pcm_set_volume(uint8_t vol) {
    g_pcm_vol = vol;
    *AUDIO_VOL_PTR = ((uint32_t)AUDIO_VOL_MAGIC << 16) | (uint32_t)vol;
}

uint8_t audio_pcm_volume_up(uint8_t step) {
    uint32_t next = (uint32_t)audio_pcm_get_volume() + (uint32_t)step;
    if (next > 255U) {
        next = 255U;
    }
    audio_pcm_set_volume((uint8_t)next);
    return (uint8_t)next;
}

uint8_t audio_pcm_volume_down(uint8_t step) {
    uint32_t cur = (uint32_t)audio_pcm_get_volume();
    uint32_t next = (cur > (uint32_t)step) ? (cur - (uint32_t)step) : 0U;
    audio_pcm_set_volume((uint8_t)next);
    return (uint8_t)next;
}

void audio_pcm_init(void) {
    (void)audio_pcm_get_volume();
    g_sfx_active = 0;
    g_sfx_left   = 0U;
    audio_pcm_flush();
    AUDIO_CTRL_REG = AUDIO_CTRL_PCM_EN;
}

void audio_pcm_disable(void) {
    g_sfx_active = 0;
    g_sfx_left   = 0U;
    AUDIO_CTRL_REG = 0U;
    audio_pcm_flush();
}

int audio_pcm_can_write(void) {
    return (AUDIO_PCM_STAT_REG & AUDIO_STAT_FULL) == 0U;
}

int audio_pcm_half_empty(void) {
    return (AUDIO_PCM_STAT_REG & AUDIO_STAT_HALF_EMPTY) != 0U;
}

uint32_t audio_pcm_occupancy(void) {
    return (AUDIO_PCM_STAT_REG >> AUDIO_STAT_OCC_SHIFT) & AUDIO_STAT_OCC_MASK;
}

void audio_pcm_push_sample(int16_t left, int16_t right) {
    int16_t l = (int16_t)(((int32_t)left * (int32_t)g_pcm_vol) >> 8);
    int16_t r = (int16_t)(((int32_t)right * (int32_t)g_pcm_vol) >> 8);
    uint32_t packed = ((uint32_t)(uint16_t)r << 16) | (uint32_t)(uint16_t)l;
    AUDIO_PCM_DATA_REG = packed;
}

static int16_t sfx_step_sample(void) {
    if (g_sfx_left == 0U) {
        return 0;
    }
    uint32_t prev_phase = g_sfx_phase;
    uint32_t inc = (g_sfx_left > g_sfx_half) ? g_sfx_inc1 : g_sfx_inc2;
    g_sfx_phase += inc;
    g_sfx_left--;

    int32_t env = (g_sfx_amp * (int32_t)g_sfx_left) / (int32_t)g_sfx_total;
    if (g_sfx_noise) {
        if ((g_sfx_phase ^ prev_phase) & 0x80000000U) {
            uint32_t bit = (g_sfx_lfsr ^ (g_sfx_lfsr >> 2) ^ (g_sfx_lfsr >> 3) ^ (g_sfx_lfsr >> 5)) & 1U;
            g_sfx_lfsr = (g_sfx_lfsr >> 1) | (bit << 15);
        }
        return (g_sfx_lfsr & 1U) ? (int16_t)env : (int16_t)(-env);
    }
    return (g_sfx_phase & 0x80000000U) ? (int16_t)(-env) : (int16_t)env;
}

void audio_pcm_sfx_trigger(uint32_t freq1_hz, uint32_t freq2_hz,
                           uint32_t dur_ms, int32_t amp, int noise_mode) {
    uint32_t samples = dur_ms * 48U;
    if (samples == 0U) {
        return;
    }
    if (!g_sfx_active) {
        audio_pcm_init();
        g_sfx_active = 1;
    }
    g_sfx_phase = 0U;
    g_sfx_inc1  = freq1_hz * 89448U; /* round(2^32 / 48014.3) */
    g_sfx_inc2  = freq2_hz * 89448U;
    g_sfx_total = samples;
    g_sfx_half  = samples >> 1;
    g_sfx_left  = samples;
    g_sfx_amp   = amp;
    g_sfx_noise = noise_mode;
    g_sfx_lfsr  = 0xACE1U;

    audio_pcm_sfx_update();
}

void audio_pcm_sfx_update(void) {
    if (!g_sfx_active) {
        return;
    }
    while (g_sfx_left > 0U && audio_pcm_half_empty()) {
        int16_t s = sfx_step_sample();
        audio_pcm_push_sample(s, s);
    }
    if (g_sfx_left == 0U && audio_pcm_occupancy() == 0U) {
        audio_pcm_disable();
    }
}

int audio_pcm_sfx_active(void) {
    return g_sfx_active;
}
