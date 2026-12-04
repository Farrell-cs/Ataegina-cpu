#include "audio_pcm.h"
#include "keyboard.h"

#define AUDIO_VOL_PTR       ((volatile uint32_t *)AUDIO_VOL_ADDR)
#define AUDIO_VOL_INVAL_PTR ((volatile uint32_t *)(AUDIO_VOL_ADDR + 4U))

static uint8_t  g_pcm_vol       = AUDIO_VOL_DEFAULT;
static int      g_pcm_muted     = 0;
static int      g_pcm_enabled   = 0;
static int      g_state_loaded  = 0;
static int      g_mgr_changed   = 0;
static uint32_t g_mgr_prev_chord = 0U;

/* One-shot SFX burst state */
static int      g_sfx_active    = 0;
static uint32_t g_sfx_phase     = 0U;
static uint32_t g_sfx_inc1      = 0U;
static uint32_t g_sfx_inc2      = 0U;
static uint32_t g_sfx_total     = 1U;
static uint32_t g_sfx_half      = 0U;
static uint32_t g_sfx_left      = 0U;
static int32_t  g_sfx_amp       = 0;
static int      g_sfx_noise     = 0;
static uint32_t g_sfx_lfsr      = 0xACE1U;

/* Software Menu BGM state (Track 0 ported from Chiptune_Synth.vhd) */
#define MENU_STEP_SAMPLES 7680U

static const uint32_t MENU_LEAD_ROM[16] = {
    182834U, 230355U, 273942U, 172572U, 153745U, 230355U, 273942U, 230355U,
    244056U, 182834U, 153745U, 122028U, 136973U, 205225U, 172572U, 136973U
};

static const uint32_t MENU_BASS_ROM[16] = {
    45708U, 45708U, 68486U, 68486U, 76873U, 76873U, 57588U, 57588U,
    61012U, 61012U, 45708U, 45708U, 68486U, 68486U, 68486U, 51305U
};

static int      g_menu_bgm_on   = 0;
static uint32_t g_menu_step_idx = 0U;
static uint32_t g_menu_step_cnt = 0U;
static uint32_t g_menu_phase1   = 0U;
static uint32_t g_menu_phase2   = 0U;

static void audio_mgr_sync_hw(void) {
    uint32_t ctrl = g_pcm_enabled ? AUDIO_CTRL_PCM_EN : 0U;
    if (g_pcm_muted || g_pcm_vol == 0U) {
        ctrl |= AUDIO_CTRL_MUTE;
    }
    AUDIO_CTRL_REG = ctrl;
}

static void audio_mgr_save_state(void) {
    *AUDIO_VOL_PTR = ((uint32_t)AUDIO_VOL_MAGIC << 16) |
                     (g_pcm_muted ? AUDIO_VOL_MUTE_BIT : 0U) |
                     (uint32_t)g_pcm_vol;
    audio_mgr_sync_hw();
}

static void audio_mgr_load_state(void) {
    *AUDIO_VOL_INVAL_PTR = 0U;
    uint32_t raw = *AUDIO_VOL_PTR;
    if ((raw >> 16) != AUDIO_VOL_MAGIC) {
        g_pcm_vol   = AUDIO_VOL_DEFAULT;
        g_pcm_muted = 0;
        g_state_loaded = 1;
        audio_mgr_save_state();
        return;
    }
    g_pcm_vol      = (uint8_t)(raw & 0xFFU);
    g_pcm_muted    = ((raw & AUDIO_VOL_MUTE_BIT) != 0U) ? 1 : 0;
    g_state_loaded = 1;
}

void audio_pcm_flush(void) {
    AUDIO_PCM_FLUSH_REG = 1U;
}

uint8_t audio_pcm_get_volume(void) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
        audio_mgr_sync_hw();
    }
    return g_pcm_vol;
}

void audio_pcm_set_volume(uint8_t vol) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
    }
    g_pcm_vol     = vol;
    g_mgr_changed = 1;
    audio_mgr_save_state();
}

uint8_t audio_pcm_volume_up(uint8_t step) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
    }
    uint32_t next = (uint32_t)g_pcm_vol + (uint32_t)step;
    if (next > 255U) {
        next = 255U;
    }
    g_pcm_vol = (uint8_t)next;
    if (g_pcm_vol > 0U) {
        g_pcm_muted = 0;
    }
    g_mgr_changed = 1;
    audio_mgr_save_state();
    return g_pcm_vol;
}

uint8_t audio_pcm_volume_down(uint8_t step) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
    }
    uint32_t cur = (uint32_t)g_pcm_vol;
    g_pcm_vol     = (uint8_t)((cur > (uint32_t)step) ? (cur - (uint32_t)step) : 0U);
    g_mgr_changed = 1;
    audio_mgr_save_state();
    return g_pcm_vol;
}

int audio_pcm_is_muted(void) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
        audio_mgr_sync_hw();
    }
    return g_pcm_muted || (g_pcm_vol == 0U);
}

void audio_pcm_set_muted(int muted) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
    }
    g_pcm_muted   = muted ? 1 : 0;
    g_mgr_changed = 1;
    audio_mgr_save_state();
}

int audio_pcm_toggle_mute(void) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
    }
    g_pcm_muted   = !g_pcm_muted;
    g_mgr_changed = 1;
    audio_mgr_save_state();
    return g_pcm_muted;
}

void audio_pcm_init(void) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
    }
    g_pcm_enabled = 1;
    g_menu_bgm_on = 0;
    g_sfx_active  = 0;
    g_sfx_left    = 0U;
    audio_pcm_flush();
    audio_mgr_sync_hw();
}

void audio_pcm_disable(void) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
    }
    g_pcm_enabled = 0;
    g_menu_bgm_on = 0;
    g_sfx_active  = 0;
    g_sfx_left    = 0U;
    audio_mgr_sync_hw();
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
    int16_t l = 0;
    int16_t r = 0;
    if (!g_pcm_muted && g_pcm_vol != 0U) {
        l = (int16_t)(((int32_t)left * (int32_t)g_pcm_vol) >> 8);
        r = (int16_t)(((int32_t)right * (int32_t)g_pcm_vol) >> 8);
    }
    uint32_t packed = ((uint32_t)(uint16_t)r << 16) | (uint32_t)(uint16_t)l;
    AUDIO_PCM_DATA_REG = packed;
}

uint32_t audio_mgr_filter_keys(uint32_t keys) {
    if (!g_state_loaded) {
        audio_mgr_load_state();
        audio_mgr_sync_hw();
    }
    uint32_t chord_keys = keys & (KBD_5 | KBD_6 | KBD_7);
    if (keys & KBD_RUN) {
        uint32_t rising = chord_keys & ~g_mgr_prev_chord;
        if (rising & KBD_5) {
            (void)audio_pcm_toggle_mute();
        }
        if (rising & KBD_6) {
            (void)audio_pcm_volume_down(16U);
        }
        if (rising & KBD_7) {
            (void)audio_pcm_volume_up(16U);
        }
        g_mgr_prev_chord = chord_keys;
        return keys & ~(KBD_5 | KBD_6 | KBD_7);
    }
    g_mgr_prev_chord = 0U;
    return keys;
}

int audio_mgr_consume_changed(void) {
    int c = g_mgr_changed;
    g_mgr_changed = 0;
    return c;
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

static void menu_bgm_step_sample(int16_t *out_l, int16_t *out_r) {
    uint32_t inc1 = MENU_LEAD_ROM[g_menu_step_idx];
    uint32_t inc2 = MENU_BASS_ROM[g_menu_step_idx];

    g_menu_phase1 = inc1 ? ((g_menu_phase1 + inc1) & 0xFFFFFFU) : 0U;
    g_menu_phase2 = inc2 ? ((g_menu_phase2 + inc2) & 0xFFFFFFU) : 0U;

    int32_t v1 = 0;
    if (inc1 != 0U) {
        int32_t amp1 = (g_menu_step_cnt < (MENU_STEP_SAMPLES >> 1)) ? 4096 : 2048;
        v1 = ((g_menu_phase1 >> 22) == 0U) ? amp1 : -amp1;
    }

    int32_t v2 = 0;
    if (inc2 != 0U) {
        int32_t tri_raw;
        uint32_t seg = (g_menu_phase2 >> 16) & 0x7FU;
        if ((g_menu_phase2 & 0x800000U) == 0U) {
            tri_raw = (int32_t)seg - 64;
        } else {
            tri_raw = 63 - (int32_t)seg;
        }
        v2 = tri_raw << 5;
    }

    int32_t l = v1 + (v2 - (v2 >> 2));
    int32_t r = (v1 - (v1 >> 2)) + v2;

    if (++g_menu_step_cnt >= MENU_STEP_SAMPLES) {
        g_menu_step_cnt = 0U;
        g_menu_step_idx = (g_menu_step_idx + 1U) & 0x0FU;
    }

    *out_l = (int16_t)l;
    *out_r = (int16_t)r;
}

void audio_mgr_menu_bgm_start(void) {
    audio_pcm_init();
    g_menu_bgm_on   = 1;
    g_menu_step_idx = 0U;
    g_menu_step_cnt = 0U;
    g_menu_phase1   = 0U;
    g_menu_phase2   = 0U;
    audio_mgr_menu_bgm_update();
}

void audio_mgr_menu_bgm_update(void) {
    if (!g_menu_bgm_on) {
        audio_pcm_sfx_update();
        return;
    }
    while (audio_pcm_occupancy() < 768U) {
        int16_t bgm_l, bgm_r;
        menu_bgm_step_sample(&bgm_l, &bgm_r);

        int32_t mix_l = (int32_t)bgm_l;
        int32_t mix_r = (int32_t)bgm_r;
        if (g_sfx_active && g_sfx_left > 0U) {
            int32_t s = (int32_t)sfx_step_sample();
            mix_l += s;
            mix_r += s;
            if (g_sfx_left == 0U) {
                g_sfx_active = 0;
            }
        }
        if (mix_l > 32767)       mix_l = 32767;
        else if (mix_l < -32768) mix_l = -32768;
        if (mix_r > 32767)       mix_r = 32767;
        else if (mix_r < -32768) mix_r = -32768;

        audio_pcm_push_sample((int16_t)mix_l, (int16_t)mix_r);
    }
}

void audio_pcm_sfx_trigger(uint32_t freq1_hz, uint32_t freq2_hz,
                           uint32_t dur_ms, int32_t amp, int noise_mode) {
    uint32_t samples = dur_ms * 48U;
    if (samples == 0U) {
        return;
    }
    if (!g_menu_bgm_on && !g_sfx_active) {
        audio_pcm_init();
    }
    g_sfx_active = 1;
    g_sfx_phase  = 0U;
    g_sfx_inc1   = freq1_hz * 89448U; /* round(2^32 / 48014.3) */
    g_sfx_inc2   = freq2_hz * 89448U;
    g_sfx_total  = samples;
    g_sfx_half   = samples >> 1;
    g_sfx_left   = samples;
    g_sfx_amp    = amp;
    g_sfx_noise  = noise_mode;
    g_sfx_lfsr   = 0xACE1U;

    if (g_menu_bgm_on) {
        audio_mgr_menu_bgm_update();
    } else {
        audio_pcm_sfx_update();
    }
}

void audio_pcm_sfx_update(void) {
    if (g_menu_bgm_on) {
        audio_mgr_menu_bgm_update();
        return;
    }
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
