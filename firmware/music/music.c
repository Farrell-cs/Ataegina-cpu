#include <stdint.h>
#include "gfx.h"
#include "keyboard.h"
#include "audio_pcm.h"
#include "music_format.h"

/* Spotify-inspired Dark Palette (RGB332) */
#define SP_BG          RGB332(0, 0, 0)
#define SP_SURFACE     RGB332(1, 1, 1)
#define SP_CARD        RGB332(2, 2, 1)
#define SP_GREEN       RGB332(1, 7, 2)
#define SP_GREEN_DIM   RGB332(0, 4, 1)
#define SP_WHITE       RGB332(7, 7, 3)
#define SP_SILVER      RGB332(5, 5, 2)
#define SP_GRAY        RGB332(3, 3, 2)
#define SP_DARK_GRAY   RGB332(2, 2, 2)
#define SP_AMBER       RGB332(7, 5, 0)

#define COVER_X        14
#define COVER_Y        26
#define INFO_X         124
#define VIS_X          124
#define VIS_Y          84
#define VIS_W          182
#define VIS_H          36
#define VIS_BARS       16
#define PROG_X         46
#define PROG_Y         144
#define PROG_W         228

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

/* Playback & Decoder State */
static const uint8_t         *g_pack_base = (const uint8_t *)MUSIC_PACK_ADDR;
static const MusicPackHeader *g_hdr       = (const MusicPackHeader *)MUSIC_PACK_ADDR;
static const MusicTrackEntry *g_tracks    = (const MusicTrackEntry *)(MUSIC_PACK_ADDR + sizeof(MusicPackHeader));

static uint32_t g_track_idx   = 0U;
static uint32_t g_frame_pos   = 0U;
static int      g_paused      = 0;

static uint32_t g_blk_idx     = 0U;
static uint32_t g_blk_pos     = 0U;
static int32_t  g_pred_l      = 0;
static int32_t  g_pred_r      = 0;
static int32_t  g_index_l     = 0;
static int32_t  g_index_r     = 0;

/* Live Visualizer State */
static uint32_t g_energy_l    = 0U;
static uint32_t g_energy_r    = 0U;
static uint32_t g_energy_hi   = 0U;
static uint32_t g_energy_cnt  = 0U;
static int32_t  g_prev_l      = 0;
static uint8_t  g_vis_levels[VIS_BARS];
static uint8_t  g_vis_peaks[VIS_BARS];

/* Live Bitcrush FX modes (0 = Hi-Fi, 1..3 = retro bitcrush) */
typedef struct {
    const char *label;
    uint16_t    bit_mask;
    uint8_t     hold_samples;
} CrushMode;

static const CrushMode CRUSH_MODES[4] = {
    { "FX:HIFI", 0xFFFFU, 1U },
    { "FX:8B16", 0xFF00U, 3U },
    { "FX:6B12", 0xFC00U, 4U },
    { "FX:4B8K", 0xF000U, 6U },
};
static uint32_t g_crush_mode = 0U;
static uint32_t g_crush_cnt  = 0U;
static int16_t  g_crush_l    = 0;
static int16_t  g_crush_r    = 0;

static int str_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void format_time(uint32_t secs, char out[6]) {
    uint32_t m = (secs / 60U) % 100U;
    uint32_t s = secs % 60U;
    out[0] = (char)('0' + (m / 10U));
    out[1] = (char)('0' + (m % 10U));
    out[2] = ':';
    out[3] = (char)('0' + (s / 10U));
    out[4] = (char)('0' + (s % 10U));
    out[5] = '\0';
}

static void draw_text_clipped(int x, int y, const char *s, int max_chars, uint8_t col, int scale) {
    char buf[48];
    int i = 0;
    if (max_chars > 47) max_chars = 47;
    while (s[i] && i < max_chars) {
        buf[i] = s[i];
        i++;
    }
    if (s[i] && max_chars >= 3) {
        buf[max_chars - 3] = '.';
        buf[max_chars - 2] = '.';
        buf[max_chars - 1] = '.';
    }
    buf[i] = '\0';
    gfx_draw_text(x, y, buf, col, scale);
}

static inline int32_t ima_step(uint8_t nib, int32_t *pred, int32_t *index) {
    int32_t step = (int32_t)IMA_STEP_TABLE[*index];
    int32_t diffq = step >> 3;
    if (nib & 4U) diffq += step;
    if (nib & 2U) diffq += step >> 1;
    if (nib & 1U) diffq += step >> 2;

    if (nib & 8U) *pred -= diffq;
    else          *pred += diffq;

    if (*pred > 32767)       *pred = 32767;
    else if (*pred < -32768) *pred = -32768;

    *index += IMA_INDEX_TABLE[nib & 0x0FU];
    if (*index < 0)       *index = 0;
    else if (*index > 88) *index = 88;
    return *pred;
}

static void seek_to_frame(uint32_t target_frame) {
    const MusicTrackEntry *tr = &g_tracks[g_track_idx];
    if (target_frame >= tr->num_frames) {
        target_frame = 0U;
    }
    uint32_t blk = target_frame / MUSIC_ADPCM_BLOCK_FRAMES;
    if (blk >= tr->num_blocks) blk = 0U;

    const uint8_t *blk_ptr = g_pack_base + tr->audio_offset + blk * MUSIC_ADPCM_BLOCK_BYTES;
    g_blk_idx   = blk;
    g_blk_pos   = 0U;
    g_frame_pos = blk * MUSIC_ADPCM_BLOCK_FRAMES;

    g_pred_l  = (int16_t)((uint16_t)blk_ptr[0] | ((uint16_t)blk_ptr[1] << 8));
    g_index_l = (int32_t)blk_ptr[2];
    if (g_index_l > 88) g_index_l = 88;

    g_pred_r  = (int16_t)((uint16_t)blk_ptr[4] | ((uint16_t)blk_ptr[5] << 8));
    g_index_r = (int32_t)blk_ptr[6];
    if (g_index_r > 88) g_index_r = 88;

    audio_pcm_flush();
}

static void start_track(uint32_t idx) {
    if (g_hdr->num_tracks == 0U) return;
    g_track_idx = idx % g_hdr->num_tracks;
    seek_to_frame(0U);
    g_energy_l = g_energy_r = g_energy_hi = g_energy_cnt = 0U;
}

static void pump_audio(void) {
    const MusicTrackEntry *tr = &g_tracks[g_track_idx];
    uint32_t guard = 1024U;
    while (guard > 0U && audio_pcm_occupancy() < 980U) {
        guard--;
        if (g_paused) {
            audio_pcm_push_sample(0, 0);
            continue;
        }
        if (g_frame_pos >= tr->num_frames) {
            start_track(g_track_idx + 1U);
            tr = &g_tracks[g_track_idx];
        }
        if (g_blk_pos == 0U) {
            const uint8_t *blk_ptr = g_pack_base + tr->audio_offset + g_blk_idx * MUSIC_ADPCM_BLOCK_BYTES;
            g_pred_l  = (int16_t)((uint16_t)blk_ptr[0] | ((uint16_t)blk_ptr[1] << 8));
            g_index_l = (int32_t)blk_ptr[2];
            if (g_index_l > 88) g_index_l = 88;
            g_pred_r  = (int16_t)((uint16_t)blk_ptr[4] | ((uint16_t)blk_ptr[5] << 8));
            g_index_r = (int32_t)blk_ptr[6];
            if (g_index_r > 88) g_index_r = 88;
        } else {
            const uint8_t *blk_ptr = g_pack_base + tr->audio_offset + g_blk_idx * MUSIC_ADPCM_BLOCK_BYTES;
            uint8_t packed = blk_ptr[8U + (g_blk_pos - 1U)];
            (void)ima_step(packed & 0x0FU, &g_pred_l, &g_index_l);
            (void)ima_step((packed >> 4) & 0x0FU, &g_pred_r, &g_index_r);
        }

        int16_t sl = (int16_t)g_pred_l;
        int16_t sr = (int16_t)g_pred_r;
        if (g_crush_mode != 0U) {
            const CrushMode *cm = &CRUSH_MODES[g_crush_mode];
            if (g_crush_cnt == 0U) {
                g_crush_l = (int16_t)((uint16_t)sl & cm->bit_mask);
                g_crush_r = (int16_t)((uint16_t)sr & cm->bit_mask);
            }
            if (++g_crush_cnt >= cm->hold_samples) {
                g_crush_cnt = 0U;
            }
            sl = g_crush_l;
            sr = g_crush_r;
        }
        audio_pcm_push_sample(sl, sr);

        int32_t al = (sl < 0) ? -sl : sl;
        int32_t ar = (sr < 0) ? -sr : sr;
        int32_t dl = sl - g_prev_l;
        if (dl < 0) dl = -dl;
        g_prev_l = sl;
        g_energy_l  += (uint32_t)al;
        g_energy_r  += (uint32_t)ar;
        g_energy_hi += (uint32_t)dl;
        g_energy_cnt++;

        g_frame_pos++;
        g_blk_pos++;
        if (g_blk_pos >= MUSIC_ADPCM_BLOCK_FRAMES) {
            g_blk_pos = 0U;
            g_blk_idx++;
        }
    }
}

/* --- Spotify UI Drawing --- */

static void draw_spotify_badge(int x, int y) {
    /* 12x12 green circle with 3 black sound arcs */
    for (int dy = -5; dy <= 5; dy++) {
        for (int dx = -5; dx <= 5; dx++) {
            if (dx * dx + dy * dy <= 30) {
                gfx_put_pixel(x + 5 + dx, y + 5 + dy, SP_GREEN);
            }
        }
    }
    gfx_hline(x + 3, y + 3, 6, SP_BG);
    gfx_hline(x + 3, y + 5, 5, SP_BG);
    gfx_hline(x + 4, y + 7, 4, SP_BG);
}

static void draw_top_bar_status(void) {
    gfx_fill_rect(128, 3, 186, 12, SP_SURFACE);

    /* Bitcrush FX pill */
    gfx_fill_rounded_rect(144, 4, 58, 11, g_crush_mode ? RGB332(4, 2, 0) : SP_CARD);
    gfx_draw_text_centered(173, 6, CRUSH_MODES[g_crush_mode].label, g_crush_mode ? SP_AMBER : SP_SILVER, 1);

    /* Track index pill (e.g. "01/03") */
    if (g_hdr->magic == MUSIC_PACK_MAGIC && g_hdr->num_tracks > 0U) {
        char idx_buf[8];
        uint32_t cur = g_track_idx + 1U;
        uint32_t tot = g_hdr->num_tracks;
        idx_buf[0] = (char)('0' + (cur / 10U) % 10U);
        idx_buf[1] = (char)('0' + (cur % 10U));
        idx_buf[2] = '/';
        idx_buf[3] = (char)('0' + (tot / 10U) % 10U);
        idx_buf[4] = (char)('0' + (tot % 10U));
        idx_buf[5] = '\0';
        gfx_fill_rounded_rect(208, 4, 40, 11, SP_CARD);
        gfx_draw_text_centered(228, 6, idx_buf, SP_SILVER, 1);
    }

    /* Master volume badge */
    if (audio_pcm_is_muted()) {
        gfx_fill_rounded_rect(254, 4, 58, 11, RGB332(3, 0, 0));
        gfx_draw_text_centered(283, 6, "VOL:MUTE", SP_WHITE, 1);
    } else {
        uint8_t vol = audio_pcm_get_volume();
        uint32_t pct = ((uint32_t)vol * 100U + 127U) / 255U;
        char vbuf[9];
        vbuf[0] = 'V'; vbuf[1] = 'O'; vbuf[2] = 'L'; vbuf[3] = ':';
        if (pct >= 100U) {
            vbuf[4] = '1'; vbuf[5] = '0'; vbuf[6] = '0'; vbuf[7] = '%'; vbuf[8] = '\0';
        } else {
            vbuf[4] = (pct >= 10U) ? (char)('0' + (pct / 10U)) : ' ';
            vbuf[5] = (char)('0' + (pct % 10U));
            vbuf[6] = '%';
            vbuf[7] = '\0';
        }
        gfx_fill_rounded_rect(254, 4, 58, 11, SP_CARD);
        gfx_draw_text_centered(283, 6, vbuf, SP_GREEN, 1);
    }
}

static void draw_static_chrome(void) {
    gfx_clear(SP_BG);

    /* Top bar */
    gfx_fill_rect(0, 0, SCREEN_W, 18, SP_SURFACE);
    gfx_hline(0, 18, SCREEN_W, SP_CARD);
    draw_spotify_badge(10, 4);
    gfx_draw_text(26, 6, "ATAEGINA MUSIC", SP_WHITE, 1);

    /* Bottom transport deck */
    gfx_hline(0, 136, SCREEN_W, SP_CARD);
    gfx_fill_rect(0, 137, SCREEN_W, SCREEN_H - 137, SP_SURFACE);

    /* Bottom control hint */
    gfx_draw_text_centered(SCREEN_W / 2, 171, "SPC:PLAY  A/D:TRK  TAB:CRUSH  W/S:VOL  BKSP:HOME", SP_GRAY, 1);
}

static void draw_cover_art(const MusicTrackEntry *tr) {
    /* Subtle shadow + accent rim around 96x96 cover */
    gfx_fill_rect(COVER_X + 2, COVER_Y + 2, MUSIC_COVER_W, MUSIC_COVER_H, RGB332(1, 0, 0));
    gfx_draw_rect_outline(COVER_X - 1, COVER_Y - 1, MUSIC_COVER_W + 2, MUSIC_COVER_H + 2, 1,
                          tr->accent_rgb332 ? tr->accent_rgb332 : SP_GREEN);

    const uint8_t *cov = g_pack_base + tr->cover_offset;
    for (int y = 0; y < (int)MUSIC_COVER_H; y++) {
        volatile uint8_t *dst = VRAM + (COVER_Y + y) * SCREEN_W + COVER_X;
        const uint8_t *src = cov + y * MUSIC_COVER_W;
        for (int x = 0; x < (int)MUSIC_COVER_W; x++) {
            dst[x] = src[x];
        }
        if ((y & 7) == 7) {
            pump_audio();
        }
    }
}

static void draw_transport_buttons(void) {
    gfx_fill_rect(96, 151, 128, 18, SP_SURFACE);

    /* Prev |<< button (bar on left, apex pointing left) */
    gfx_fill_rect(111, 155, 2, 9, SP_SILVER);
    for (int i = 0; i < 5; i++) {
        gfx_vline(115 + i, 159 - i, 1 + 2 * i, SP_SILVER);
    }

    /* Center white Play / Pause circle */
    int cx = 160, cy = 159;
    for (int dy = -7; dy <= 7; dy++) {
        for (int dx = -7; dx <= 7; dx++) {
            if (dx * dx + dy * dy <= 52) {
                gfx_put_pixel(cx + dx, cy + dy, SP_WHITE);
            }
        }
    }
    if (g_paused) {
        /* Play triangle */
        for (int i = 0; i < 5; i++) {
            gfx_vline(cx - 2 + i, cy - 4 + i, 9 - 2 * i, SP_BG);
        }
    } else {
        /* Pause bars */
        gfx_fill_rect(cx - 3, cy - 4, 2, 9, SP_BG);
        gfx_fill_rect(cx + 1, cy - 4, 2, 9, SP_BG);
    }

    /* Next >>| button (apex pointing right, bar on right) */
    for (int i = 0; i < 5; i++) {
        gfx_vline(204 - i, 159 - i, 1 + 2 * i, SP_SILVER);
    }
    gfx_fill_rect(207, 155, 2, 9, SP_SILVER);
}

static void draw_progress_bar(uint32_t cur_sec, uint32_t tot_sec, uint32_t cur_frame, uint32_t tot_frames) {
    char t_cur[6], t_tot[6];
    format_time(cur_sec, t_cur);
    format_time(tot_sec, t_tot);

    gfx_fill_rect(10, PROG_Y - 1, 34, 9, SP_SURFACE);
    gfx_draw_text(12, PROG_Y - 1, t_cur, SP_SILVER, 1);

    gfx_fill_rect(276, PROG_Y - 1, 36, 9, SP_SURFACE);
    gfx_draw_text(278, PROG_Y - 1, t_tot, SP_SILVER, 1);

    int fill_w = 0;
    if (tot_frames > 0U) {
        uint64_t num = (uint64_t)cur_frame * (uint64_t)PROG_W;
        fill_w = (int)(num / tot_frames);
        if (fill_w > PROG_W) fill_w = PROG_W;
    }

    gfx_fill_rect(PROG_X - 2, PROG_Y, PROG_W + 5, 5, SP_SURFACE);
    gfx_fill_rect(PROG_X, PROG_Y + 1, PROG_W, 3, SP_DARK_GRAY);
    if (fill_w > 0) {
        gfx_fill_rect(PROG_X, PROG_Y + 1, fill_w, 3, SP_GREEN);
    }
    int knob_x = PROG_X + fill_w;
    if (knob_x > PROG_X + PROG_W - 2) knob_x = PROG_X + PROG_W - 2;
    gfx_fill_rect(knob_x - 1, PROG_Y, 4, 5, SP_WHITE);
}

static void draw_track_view(void) {
    const MusicTrackEntry *tr = &g_tracks[g_track_idx];

    /* Clear main content area */
    pump_audio();
    gfx_fill_rect(0, 19, SCREEN_W, 117, SP_BG);
    pump_audio();

    draw_cover_art(tr);

    /* Album badge */
    draw_text_clipped(INFO_X, 26, tr->album[0] ? tr->album : "ATAEGINA MIX", 30, SP_GRAY, 1);

    /* Title (2x if short, 1x if long) */
    int tlen = str_len(tr->title);
    if (tlen <= 15) {
        gfx_draw_text(INFO_X, 38, tr->title, SP_WHITE, 2);
    } else {
        draw_text_clipped(INFO_X, 42, tr->title, 30, SP_WHITE, 1);
    }

    /* Artist */
    uint8_t art_col = tr->accent_rgb332 ? tr->accent_rgb332 : SP_GREEN;
    draw_text_clipped(INFO_X, 58, tr->artist, 30, art_col, 1);

    /* Next track preview */
    if (g_hdr->num_tracks > 1U) {
        uint32_t next_idx = (g_track_idx + 1U) % g_hdr->num_tracks;
        gfx_draw_text(INFO_X, 70, "NEXT:", SP_GRAY, 1);
        draw_text_clipped(INFO_X + 32, 70, g_tracks[next_idx].title, 24, SP_SILVER, 1);
    } else {
        gfx_draw_text(INFO_X, 70, "48KHZ STEREO ADPCM", SP_GRAY, 1);
    }

    /* Visualizer frame baseline */
    gfx_hline(VIS_X, VIS_Y + VIS_H, VIS_W, SP_CARD);

    pump_audio();
    draw_top_bar_status();
    draw_transport_buttons();
    draw_progress_bar(g_frame_pos / MUSIC_OUT_RATE, tr->duration_sec, g_frame_pos, tr->num_frames);
    pump_audio();
}

static void update_visualizer(uint32_t frame_tick) {
    uint32_t avg_l = 0U, avg_r = 0U, avg_hi = 0U;
    if (!g_paused && g_energy_cnt > 0U) {
        avg_l  = (g_energy_l  / g_energy_cnt) >> 8; /* ~0..127 */
        avg_r  = (g_energy_r  / g_energy_cnt) >> 8;
        avg_hi = (g_energy_hi / g_energy_cnt) >> 8;
    }
    g_energy_l = g_energy_r = g_energy_hi = g_energy_cnt = 0U;

    const MusicTrackEntry *tr = &g_tracks[g_track_idx];
    uint8_t bar_accent = tr->accent_rgb332 ? tr->accent_rgb332 : SP_GREEN;
    int bar_step = VIS_W / VIS_BARS;
    int bar_w = bar_step - 3;

    for (int i = 0; i < VIS_BARS; i++) {
        uint32_t target = 0U;
        if (!g_paused) {
            uint32_t base = (i < 5) ? avg_l : ((i < 11) ? ((avg_l + avg_r) >> 1) : avg_hi);
            /* Deterministic per-band modulation for lively spectrum feel */
            uint32_t mod = ((frame_tick * 5U + (uint32_t)i * 7U) & 7U) + 4U;
            target = (base * mod) >> 4;
            if (target > (uint32_t)(VIS_H - 3)) target = (uint32_t)(VIS_H - 3);
            if (target < 2U && (avg_l + avg_r) > 2U) target = 2U;
        }

        if (target > g_vis_levels[i]) {
            g_vis_levels[i] = (uint8_t)target;
        } else if (g_vis_levels[i] > 2U) {
            g_vis_levels[i] -= 2U;
        } else {
            g_vis_levels[i] = 0U;
        }

        if (g_vis_levels[i] >= g_vis_peaks[i]) {
            g_vis_peaks[i] = g_vis_levels[i];
        } else if ((frame_tick & 1U) == 0U && g_vis_peaks[i] > 0U) {
            g_vis_peaks[i]--;
        }

        int bx = VIS_X + i * bar_step + 1;
        int h  = (int)g_vis_levels[i];
        int clear_h = VIS_H - h;
        if (clear_h > 0) {
            gfx_fill_rect(bx, VIS_Y, bar_w, clear_h, SP_BG);
        }
        if (h > 0) {
            int split = (h * 2) / 3;
            gfx_fill_rect(bx, VIS_Y + VIS_H - split, bar_w, split, SP_GREEN);
            if (h > split) {
                gfx_fill_rect(bx, VIS_Y + VIS_H - h, bar_w, h - split, bar_accent);
            }
        }
        if (g_vis_peaks[i] > 1U) {
            gfx_hline(bx, VIS_Y + VIS_H - (int)g_vis_peaks[i] - 1, bar_w, SP_WHITE);
        }
    }
    pump_audio();
}

static void show_no_music_screen(void) {
    draw_static_chrome();
    draw_top_bar_status();
    gfx_draw_rounded_outline(44, 42, SCREEN_W - 88, 76, 1, SP_GREEN);
    gfx_draw_text_centered(SCREEN_W / 2, 54, "NO MUSIC PACK FOUND", SP_AMBER, 1);
    gfx_draw_text_centered(SCREEN_W / 2, 70, "PUT .FLAC IN FIRMWARE/MUSIC/SONGS/", SP_SILVER, 1);
    gfx_draw_text_centered(SCREEN_W / 2, 82, "RUN BUILD_ALL.PY TO PACK SONGS", SP_SILVER, 1);
    gfx_draw_text_centered(SCREEN_W / 2, 98, "PRESS BACKSPACE FOR HOME", SP_GREEN, 1);

    while (1) {
        uint32_t k = kbd_read();
        if (k & KBD_HOME) {
            audio_pcm_disable();
            kbd_return_home();
        }
    }
}

int main(void) {
    if (g_hdr->magic != MUSIC_PACK_MAGIC || g_hdr->num_tracks == 0U) {
        audio_pcm_disable();
        show_no_music_screen();
        return 0;
    }

    audio_pcm_init();
    for (int i = 0; i < VIS_BARS; i++) {
        g_vis_levels[i] = 0U;
        g_vis_peaks[i]  = 0U;
    }

    g_paused = 0;
    start_track(0U);
    pump_audio();
    draw_static_chrome();
    draw_track_view();

    uint32_t prev_k   = kbd_read();
    uint32_t prev_btn = BUTTONS & 0x7U;
    uint32_t last_ui_ms = TIMER_MS;
    uint32_t last_sec = 0xFFFFFFFFU;
    uint32_t last_drawn_track = g_track_idx;
    uint32_t vis_tick = 0U;

    while (1) {
        if (audio_pcm_occupancy() < 960U) {
            pump_audio();
        }
        if (g_track_idx != last_drawn_track) {
            last_drawn_track = g_track_idx;
            draw_track_view();
            last_sec = 0xFFFFFFFFU;
        }

        uint32_t k = kbd_read();
        uint32_t k_pressed = k & ~prev_k;
        prev_k = k;

        uint32_t btn = BUTTONS & 0x7U;
        uint32_t b_pressed = btn & ~prev_btn;
        prev_btn = btn;

        if (k_pressed & KBD_HOME) {
            audio_pcm_disable();
            kbd_return_home();
        }

        if ((k_pressed & (KBD_USE | KBD_ENTER)) || (b_pressed & 0x4U)) {
            g_paused = !g_paused;
            if (g_paused) {
                audio_pcm_flush();
            }
            draw_transport_buttons();
        }

        if ((k_pressed & KBD_LEFT) || (b_pressed & 0x1U)) {
            /* If >3s into track, restart track; otherwise go to previous track */
            if (g_frame_pos > MUSIC_OUT_RATE * 3U) {
                seek_to_frame(0U);
            } else {
                uint32_t prev_idx = (g_track_idx == 0U) ? (g_hdr->num_tracks - 1U) : (g_track_idx - 1U);
                start_track(prev_idx);
            }
            draw_track_view();
            last_sec = 0xFFFFFFFFU;
        }

        if ((k_pressed & KBD_RIGHT) || (b_pressed & 0x2U)) {
            start_track(g_track_idx + 1U);
            draw_track_view();
            last_sec = 0xFFFFFFFFU;
        }

        if (k_pressed & KBD_STRAFE_L) {
            uint32_t step = MUSIC_OUT_RATE * 5U;
            uint32_t target = (g_frame_pos > step) ? (g_frame_pos - step) : 0U;
            seek_to_frame(target);
            last_sec = 0xFFFFFFFFU;
        }

        if (k_pressed & KBD_STRAFE_R) {
            uint32_t step = MUSIC_OUT_RATE * 5U;
            const MusicTrackEntry *tr = &g_tracks[g_track_idx];
            uint32_t target = g_frame_pos + step;
            if (target >= tr->num_frames) {
                start_track(g_track_idx + 1U);
                draw_track_view();
            } else {
                seek_to_frame(target);
            }
            last_sec = 0xFFFFFFFFU;
        }

        if (k_pressed & KBD_RESET) {
            seek_to_frame(0U);
            last_sec = 0xFFFFFFFFU;
        }

        if (k_pressed & (KBD_TAB | KBD_FIRE)) {
            g_crush_mode = (g_crush_mode + 1U) & 3U;
            g_crush_cnt  = 0U;
            draw_top_bar_status();
        }

        if (k_pressed & KBD_UP) {
            (void)audio_pcm_volume_up(16U);
        } else if (k_pressed & KBD_DOWN) {
            (void)audio_pcm_volume_down(16U);
        }

        if (audio_mgr_consume_changed()) {
            draw_top_bar_status();
        }

        uint32_t now = TIMER_MS;
        if ((uint32_t)(now - last_ui_ms) >= 35U) {
            last_ui_ms = now;
            vis_tick++;
            update_visualizer(vis_tick);

            uint32_t cur_sec = g_frame_pos / MUSIC_OUT_RATE;
            if (cur_sec != last_sec) {
                last_sec = cur_sec;
                const MusicTrackEntry *tr = &g_tracks[g_track_idx];
                draw_progress_bar(cur_sec, tr->duration_sec, g_frame_pos, tr->num_frames);
            }
        }
    }

    return 0;
}
