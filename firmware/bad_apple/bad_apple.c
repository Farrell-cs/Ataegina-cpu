#include <stdint.h>
#include "keyboard.h"
#include "audio_pcm.h"

#define VRAM       ((volatile uint8_t *)0x80000000)
#define BUTTONS    (*(volatile uint32_t *)0x80010000)
#define TIMER_MS   (*(volatile uint32_t *)0x80010004)
#ifndef VIDEO_BASE_ADDR
#define VIDEO_BASE_ADDR 0x11000000U
#endif
#define VIDEO_BASE ((const uint8_t *)VIDEO_BASE_ADDR)

#define SCREEN_W         320
#define SCREEN_H         180
#define NUM_PIXELS       (SCREEN_W * SCREEN_H)
#define BAPP_MAGIC       0x42415050U
#define BAPP_AUDIO_MAGIC 0x31414142U /* "BAA1" */
#define BAPP_FMT_ADPCM      1U
#define BAPP_FMT_U8PCM      2U
#define BAPP_FMT_S16_STEREO 3U
#define OUT_SAMPLE_RATE     48014U

typedef struct {
    uint32_t magic;
    uint32_t num_frames;
    uint32_t frame_ms;
    uint32_t audio_offset;
} BappHeader;

typedef struct {
    uint32_t audio_magic;
    uint32_t sample_rate;
    uint32_t num_samples;
    uint32_t format;
} BappAudioHeader;

static const int8_t IMA_INDEX_TABLE[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static const uint16_t IMA_STEP_TABLE[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

/* Embedded ADPCM/PCM stream state */
static int            g_has_embedded = 0;
static const uint8_t *g_aud_data     = 0;
static uint32_t       g_aud_fmt      = 0U;
static uint32_t       g_aud_total    = 0U;
static uint32_t       g_aud_idx      = 0U;
static uint32_t       g_aud_sample_pos = 0U;
static uint32_t       g_aud_frac     = 0U;
static uint32_t       g_aud_step_fp  = 0U;
static int32_t        g_adpcm_pred   = 0;
static int32_t        g_adpcm_index  = 0;
static int32_t        g_cur_sample   = 0;
static int32_t        g_next_sample  = 0;

/* Built-in fallback chiptune arrangement of Bad Apple main motif (Eb minor, 48.014 kHz) */
#define BA_NOTE_SAMPLES 5220U /* 16th-note step (~138 BPM) */
#define BA_NUM_STEPS    64U

#define INC_DS2 6957659U
#define INC_FS2 8274096U
#define INC_GS2 9287362U
#define INC_AS2 10424676U
#define INC_B2  11044577U
#define INC_CS3 12397159U
#define INC_DS3 13915317U

#define INC_CS4 24794318U
#define INC_DS4 27830634U
#define INC_F4  31238867U
#define INC_FS4 33096385U
#define INC_GS4 37149449U
#define INC_AS4 41698702U
#define INC_CS5 49588635U
#define INC_DS5 55661268U

static const uint32_t BA_LEAD[BA_NUM_STEPS] = {
    INC_DS4, INC_F4,  INC_FS4, INC_GS4, INC_AS4, 0U,      INC_DS5, INC_CS5,
    INC_AS4, 0U,      INC_DS4, 0U,      INC_AS4, INC_GS4, INC_FS4, INC_F4,
    INC_DS4, INC_F4,  INC_FS4, INC_GS4, INC_AS4, 0U,      INC_GS4, INC_FS4,
    INC_F4,  0U,      INC_DS4, INC_F4,  INC_FS4, INC_F4,  INC_DS4, INC_CS4,
    INC_DS4, INC_F4,  INC_FS4, INC_GS4, INC_AS4, 0U,      INC_DS5, INC_CS5,
    INC_AS4, 0U,      INC_DS4, 0U,      INC_AS4, INC_GS4, INC_FS4, INC_F4,
    INC_FS4, INC_GS4, INC_AS4, 0U,      INC_GS4, INC_FS4, INC_F4,  0U,
    INC_FS4, INC_GS4, INC_AS4, INC_CS5, INC_DS5, 0U,      INC_AS4, 0U
};

static const uint32_t BA_BASS[BA_NUM_STEPS] = {
    INC_DS2, INC_DS3, INC_DS2, INC_DS3, INC_DS2, INC_DS3, INC_DS2, INC_DS3,
    INC_B2,  INC_FS2, INC_B2,  INC_FS2, INC_CS3, INC_GS2, INC_CS3, INC_GS2,
    INC_DS2, INC_DS3, INC_DS2, INC_DS3, INC_DS2, INC_DS3, INC_DS2, INC_DS3,
    INC_AS2, INC_F4 >> 2, INC_AS2, INC_F4 >> 2, INC_DS2, INC_AS2, INC_DS2, INC_CS3,
    INC_DS2, INC_DS3, INC_DS2, INC_DS3, INC_DS2, INC_DS3, INC_DS2, INC_DS3,
    INC_B2,  INC_FS2, INC_B2,  INC_FS2, INC_CS3, INC_GS2, INC_CS3, INC_GS2,
    INC_FS2, INC_CS3, INC_GS2, INC_DS3, INC_AS2, INC_F4 >> 2, INC_AS2, 0U,
    INC_B2,  INC_CS3, INC_DS3, INC_DS2, INC_DS2, 0U,      INC_DS2, 0U
};

static uint32_t g_syn_step_idx = 0U;
static uint32_t g_syn_step_cnt = 0U;
static uint32_t g_syn_phase1   = 0U;
static uint32_t g_syn_phase2   = 0U;

static int32_t decode_sample_at(uint32_t idx) {
    if (idx >= g_aud_total) {
        return 0;
    }
    if (g_aud_fmt == BAPP_FMT_U8PCM) {
        return ((int32_t)g_aud_data[idx] - 128) << 8;
    }
    uint8_t packed = g_aud_data[idx >> 1];
    uint8_t nib = (idx & 1U) ? (uint8_t)(packed >> 4) : (uint8_t)(packed & 0x0FU);
    int32_t step = (int32_t)IMA_STEP_TABLE[g_adpcm_index];
    int32_t diffq = step >> 3;
    if (nib & 4U) diffq += step;
    if (nib & 2U) diffq += step >> 1;
    if (nib & 1U) diffq += step >> 2;

    if (nib & 8U) g_adpcm_pred -= diffq;
    else          g_adpcm_pred += diffq;

    if (g_adpcm_pred > 32767)       g_adpcm_pred = 32767;
    else if (g_adpcm_pred < -32768) g_adpcm_pred = -32768;

    g_adpcm_index += IMA_INDEX_TABLE[nib];
    if (g_adpcm_index < 0)       g_adpcm_index = 0;
    else if (g_adpcm_index > 88) g_adpcm_index = 88;

    return g_adpcm_pred;
}

static void ba_audio_reset(const BappHeader *hdr) {
    g_has_embedded   = 0;
    g_aud_data       = 0;
    g_aud_fmt        = 0U;
    g_aud_total      = 0U;
    g_aud_idx        = 0U;
    g_aud_sample_pos = 0U;
    g_aud_frac       = 0U;
    g_aud_step_fp    = 0U;
    g_adpcm_pred   = 0;
    g_adpcm_index  = 0;
    g_cur_sample   = 0;
    g_next_sample  = 0;

    g_syn_step_idx = 0U;
    g_syn_step_cnt = 0U;
    g_syn_phase1   = 0U;
    g_syn_phase2   = 0U;

    if (hdr && hdr->audio_offset >= sizeof(BappHeader) && hdr->audio_offset < 0x00800000U) {
        const BappAudioHeader *ah = (const BappAudioHeader *)(VIDEO_BASE + hdr->audio_offset);
        if (ah->audio_magic == BAPP_AUDIO_MAGIC &&
            ah->sample_rate > 0U &&
            ah->num_samples > 0U &&
            (ah->format == BAPP_FMT_ADPCM || ah->format == BAPP_FMT_U8PCM || ah->format == BAPP_FMT_S16_STEREO)) {
            g_has_embedded = 1;
            g_aud_data     = VIDEO_BASE + hdr->audio_offset + sizeof(BappAudioHeader);
            g_aud_fmt      = ah->format;
            g_aud_total    = ah->num_samples;
            g_aud_step_fp  = (ah->sample_rate << 16) / OUT_SAMPLE_RATE;
            if (g_aud_step_fp == 0U) {
                g_aud_step_fp = 1U;
            }
            if (ah->format != BAPP_FMT_S16_STEREO) {
                g_cur_sample  = decode_sample_at(0U);
                g_next_sample = decode_sample_at(1U);
                g_aud_idx     = 1U;
            }
        }
    }
}

static void ba_synth_step(int16_t *out_l, int16_t *out_r) {
    uint32_t inc1 = BA_LEAD[g_syn_step_idx];
    uint32_t inc2 = BA_BASS[g_syn_step_idx];

    g_syn_phase1 = inc1 ? (g_syn_phase1 + inc1) : 0U;
    g_syn_phase2 = inc2 ? (g_syn_phase2 + inc2) : 0U;

    int32_t v1 = 0;
    if (inc1 != 0U) {
        int32_t amp1 = (g_syn_step_cnt < (BA_NOTE_SAMPLES >> 1)) ? 5500 : 2800;
        v1 = ((g_syn_phase1 >> 30) == 0U) ? amp1 : -amp1;
    }

    int32_t v2 = 0;
    if (inc2 != 0U) {
        uint32_t top = (g_syn_phase2 >> 24) & 0x7FU;
        int32_t tri = (g_syn_phase2 & 0x80000000U) ? (63 - (int32_t)top) : ((int32_t)top - 64);
        v2 = tri * 40;
    }

    int32_t l = v1 + (v2 - (v2 >> 2));
    int32_t r = (v1 - (v1 >> 2)) + v2;

    if (++g_syn_step_cnt >= BA_NOTE_SAMPLES) {
        g_syn_step_cnt = 0U;
        g_syn_step_idx = (g_syn_step_idx + 1U) % BA_NUM_STEPS;
    }

    *out_l = (int16_t)l;
    *out_r = (int16_t)r;
}

static void ba_audio_pump(int paused) {
    uint32_t guard = 896U;
    while (guard > 0U && audio_pcm_occupancy() < 896U) {
        guard--;
        if (paused) {
            audio_pcm_push_sample(0, 0);
            continue;
        }
        if (g_has_embedded) {
            if (g_aud_fmt == BAPP_FMT_S16_STEREO) {
                if (g_aud_sample_pos < g_aud_total) {
                    const int16_t *pcm = (const int16_t *)g_aud_data;
                    uint32_t off = g_aud_sample_pos << 1;
                    audio_pcm_push_sample(pcm[off], pcm[off + 1U]);
                    g_aud_sample_pos++;
                } else {
                    audio_pcm_push_sample(0, 0);
                }
                continue;
            }
            uint32_t target = g_aud_sample_pos;
            while (g_aud_idx <= target && g_aud_idx <= g_aud_total) {
                g_cur_sample = g_next_sample;
                g_aud_idx++;
                g_next_sample = decode_sample_at(g_aud_idx);
            }
            int32_t s = 0;
            if (target < g_aud_total) {
                int32_t frac = (int32_t)g_aud_frac;
                s = g_cur_sample + (((g_next_sample - g_cur_sample) * frac) >> 16);
                g_aud_frac += g_aud_step_fp;
                g_aud_sample_pos += (g_aud_frac >> 16);
                g_aud_frac &= 0xFFFFU;
            }
            audio_pcm_push_sample((int16_t)s, (int16_t)s);
        } else {
            int16_t l, r;
            ba_synth_step(&l, &r);
            audio_pcm_push_sample(l, r);
        }
    }
}

static void clear_vram(uint8_t color) {
    volatile uint8_t *p = VRAM;
    volatile uint8_t *end = VRAM + NUM_PIXELS;
    while (p < end) {
        p[0] = color; p[1] = color; p[2] = color; p[3] = color;
        p[4] = color; p[5] = color; p[6] = color; p[7] = color;
        p += 8;
    }
}

int main(void) {
    const BappHeader *hdr = (const BappHeader *)VIDEO_BASE;

    if (hdr->magic != BAPP_MAGIC || hdr->num_frames == 0) {
        /* Red screen if video data isn't loaded at 0x13000000 */
        audio_pcm_disable();
        clear_vram(0xE0);
        while (1) {
            if (kbd_read() & KBD_HOME) {
                audio_pcm_disable();
                kbd_return_home();
            }
        }
    }

    uint32_t num_frames = hdr->num_frames;
    uint32_t frame_ms   = hdr->frame_ms;

    audio_pcm_init();

    while (1) {
        const uint8_t *src = VIDEO_BASE + sizeof(BappHeader);
        clear_vram(0x00);
        ba_audio_reset(hdr);
        audio_pcm_flush();

        uint32_t next_frame_time = TIMER_MS;
        uint32_t prev_btn = 0;
        int paused = 0;
        ba_audio_pump(0);

        for (uint32_t f = 0; f < num_frames; f++) {
            /* Decode one Delta-RLE frame into 320x180 VRAM */
            volatile uint8_t *dst = VRAM;
            volatile uint8_t *end = VRAM + NUM_PIXELS;
            uint32_t pix_chk = 0U;

            while (dst < end) {
                if ((++pix_chk & 255U) == 0U && audio_pcm_half_empty()) {
                    ba_audio_pump(paused);
                }
                uint8_t cmd = *src++;
                if ((cmd & 0x80U) == 0) {
                    /* Skip 1..128 unchanged pixels */
                    dst += (cmd + 1U);
                } else {
                    static const uint8_t GRAY4_LUT[4] = { 0x00U, 0x49U, 0xB6U, 0xFFU };
                    uint8_t color = GRAY4_LUT[(cmd >> 5) & 3U];
                    uint32_t cnt  = (cmd & 0x1FU) + 1U;
                    while (cnt >= 4U) {
                        dst[0] = color;
                        dst[1] = color;
                        dst[2] = color;
                        dst[3] = color;
                        dst += 4;
                        cnt -= 4U;
                    }
                    while (cnt > 0U) {
                        *dst++ = color;
                        cnt--;
                    }
                }
            }

            if (audio_pcm_half_empty()) {
                ba_audio_pump(paused);
            }

            /* Pace to target FPS using hardware ms timer */
            next_frame_time += frame_ms;
            while ((int32_t)(TIMER_MS - next_frame_time) < 0) {
                if (audio_pcm_half_empty()) {
                    ba_audio_pump(paused);
                }
                uint32_t b = BUTTONS & 0x7U;
                uint32_t k = kbd_read();
                if (k & KBD_HOME) {
                    audio_pcm_disable();
                    kbd_return_home();
                }
                if (k & KBD_USE)   b |= 0x1U;
                if (k & KBD_RESET) b |= 0x2U;
                /* BTN0 / Space: toggle pause */
                if ((b & 0x1U) && !(prev_btn & 0x1U)) {
                    paused = !paused;
                }
                /* BTN1 / R: restart from frame 0 */
                if ((b & 0x2U) && !(prev_btn & 0x2U)) {
                    f = num_frames;
                    break;
                }
                prev_btn = b;
                if (paused) {
                    next_frame_time = TIMER_MS;
                }
            }
        }
    }
    return 0;
}
