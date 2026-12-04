#ifndef ATAEGINA_AUDIO_PCM_H
#define ATAEGINA_AUDIO_PCM_H

#include <stdint.h>

/* Audio MMIO Register Map (0x80020000 - 0x8002000C) */
#define AUDIO_CTRL_REG      (*(volatile uint32_t *)0x80020000U)
#define AUDIO_PCM_STAT_REG  (*(volatile uint32_t *)0x80020004U)
#define AUDIO_PCM_DATA_REG  (*(volatile uint32_t *)0x80020008U)
#define AUDIO_PCM_FLUSH_REG (*(volatile uint32_t *)0x8002000CU)

/* AUDIO_CTRL_REG bits */
#define AUDIO_CTRL_TRACK_MASK (0x3U << 0)
#define AUDIO_CTRL_MUTE       (1U << 2)
#define AUDIO_CTRL_OVERRIDE   (1U << 3)
#define AUDIO_CTRL_PCM_EN     (1U << 4)

/* AUDIO_PCM_STAT_REG bits */
#define AUDIO_STAT_FULL       (1U << 0)
#define AUDIO_STAT_EMPTY      (1U << 1)
#define AUDIO_STAT_HALF_EMPTY (1U << 2)
#define AUDIO_STAT_OCC_SHIFT  16U
#define AUDIO_STAT_OCC_MASK   0x7FFU

/* Persisted software PCM volume in unused DDR3 slot (0x10FF0010) */
#define AUDIO_VOL_ADDR        0x10FF0010U
#define AUDIO_VOL_MAGIC       0x564FU /* "VO" */
#define AUDIO_VOL_DEFAULT     64U     /* ~25% (-12 dB) default headphone level */

void     audio_pcm_init(void);
void     audio_pcm_disable(void);
void     audio_pcm_flush(void);
int      audio_pcm_can_write(void);
int      audio_pcm_half_empty(void);
uint32_t audio_pcm_occupancy(void);
uint8_t  audio_pcm_get_volume(void);
void     audio_pcm_set_volume(uint8_t vol);
uint8_t  audio_pcm_volume_up(uint8_t step);
uint8_t  audio_pcm_volume_down(uint8_t step);
void     audio_pcm_push_sample(int16_t left, int16_t right);

/* Non-blocking one-shot SFX burst engine (temporarily enables PCM mode and
 * restores hardware chiptune BGM automatically once the burst drains). */
void     audio_pcm_sfx_trigger(uint32_t freq1_hz, uint32_t freq2_hz,
                               uint32_t dur_ms, int32_t amp, int noise_mode);
void     audio_pcm_sfx_update(void);
int      audio_pcm_sfx_active(void);

#endif /* ATAEGINA_AUDIO_PCM_H */
