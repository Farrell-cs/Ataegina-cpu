#include "audio_pcm.h"

#define AUDIO_VOL_PTR ((volatile uint32_t *)AUDIO_VOL_ADDR)

static uint8_t g_pcm_vol = AUDIO_VOL_DEFAULT;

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
    audio_pcm_flush();
    AUDIO_CTRL_REG = AUDIO_CTRL_PCM_EN;
}

void audio_pcm_disable(void) {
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
