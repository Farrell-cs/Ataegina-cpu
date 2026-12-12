/*
 * Ataegina Music Playlist Packer (FLAC / WAV + Embedded/Sidecar Cover -> music_pack.bin)
 *
 * Reads .flac (with VORBIS_COMMENT metadata & embedded PICTURE cover art) and .wav
 * files from a directory, resamples audio to 48,014 Hz stereo, encodes into seekable
 * 1024-frame Stereo IMA ADPCM blocks, and quantizes album covers to 96x96 RGB332.
 *
 * Build with MSYS2 UCRT64 GCC (zero external dependencies):
 *   gcc -O2 tools/pack_music.c -lm -o tools/pack_music.exe
 *
 * Usage:
 *   tools/pack_music.exe [songs_dir] [output.bin]
 */

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define DR_FLAC_IMPLEMENTATION
#include "vendor/dr_flac.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#include "vendor/stb_image.h"

#include "../firmware/music/music_format.h"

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

static int str_ends_ci(const char *s, const char *suf) {
    size_t ls = strlen(s), lf = strlen(suf);
    if (ls < lf) return 0;
    for (size_t i = 0; i < lf; i++) {
        if (tolower((unsigned char)s[ls - lf + i]) != tolower((unsigned char)suf[i])) return 0;
    }
    return 1;
}

static int str_starts_ci(const char *s, size_t n, const char *prefix) {
    size_t lp = strlen(prefix);
    if (n < lp) return 0;
    for (size_t i = 0; i < lp; i++) {
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)prefix[i])) return 0;
    }
    return 1;
}

static void copy_trunc(char *dst, size_t dst_sz, const char *src, size_t src_len) {
    if (dst_sz == 0) return;
    size_t n = (src_len < dst_sz - 1) ? src_len : (dst_sz - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void sanitize_title_from_filename(const char *fname, char *title, size_t tsz, char *artist, size_t asz) {
    const char *base = strrchr(fname, '/');
    const char *bs   = strrchr(fname, '\\');
    if (bs && (!base || bs > base)) base = bs;
    base = base ? (base + 1) : fname;

    char tmp[128];
    copy_trunc(tmp, sizeof(tmp), base, strlen(base));
    char *dot = strrchr(tmp, '.');
    if (dot) *dot = '\0';

    char *sep = strstr(tmp, " - ");
    if (sep) {
        *sep = '\0';
        copy_trunc(artist, asz, tmp, strlen(tmp));
        copy_trunc(title, tsz, sep + 3, strlen(sep + 3));
    } else {
        copy_trunc(title, tsz, tmp, strlen(tmp));
        copy_trunc(artist, asz, "UNKNOWN ARTIST", 14);
    }
}

typedef struct {
    char     title[48];
    char     artist[48];
    char     album[48];
    uint8_t *pic_bytes;
    uint32_t pic_size;
} FlacMetaCtx;

static void flac_meta_cb(void *pUserData, drflac_metadata *pMeta) {
    FlacMetaCtx *ctx = (FlacMetaCtx *)pUserData;
    if (pMeta->type == DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) {
        drflac_vorbis_comment_iterator it;
        drflac_init_vorbis_comment_iterator(&it, pMeta->data.vorbis_comment.commentCount, pMeta->data.vorbis_comment.pComments);
        drflac_uint32 len = 0;
        const char *c;
        while ((c = drflac_next_vorbis_comment(&it, &len)) != NULL) {
            if (str_starts_ci(c, len, "TITLE=")) {
                copy_trunc(ctx->title, sizeof(ctx->title), c + 6, len - 6);
            } else if (str_starts_ci(c, len, "ARTIST=")) {
                copy_trunc(ctx->artist, sizeof(ctx->artist), c + 7, len - 7);
            } else if (str_starts_ci(c, len, "ALBUM=")) {
                copy_trunc(ctx->album, sizeof(ctx->album), c + 6, len - 6);
            }
        }
    } else if (pMeta->type == DRFLAC_METADATA_BLOCK_TYPE_PICTURE) {
        if (!ctx->pic_bytes && pMeta->data.picture.pPictureData && pMeta->data.picture.pictureDataSize > 0) {
            ctx->pic_size = pMeta->data.picture.pictureDataSize;
            ctx->pic_bytes = (uint8_t *)malloc(ctx->pic_size);
            if (ctx->pic_bytes) {
                memcpy(ctx->pic_bytes, pMeta->data.picture.pPictureData, ctx->pic_size);
            }
        }
    }
}

static uint8_t clamp_u8(int v) {
    return (v < 0) ? 0 : (v > 255 ? 255 : (uint8_t)v);
}

static uint8_t quantize_rgb332_bayer(int r, int g, int b, int x, int y) {
    static const int BAYER2[2][2] = { { -2, 2 }, { 1, -1 } };
    int d = BAYER2[y & 1][x & 1];
    int qr = (clamp_u8(r + d * 6) * 7 + 127) / 255;
    int qg = (clamp_u8(g + d * 6) * 7 + 127) / 255;
    int qb = (clamp_u8(b + d * 12) * 3 + 127) / 255;
    if (qr > 7) qr = 7;
    if (qg > 7) qg = 7;
    if (qb > 3) qb = 3;
    return (uint8_t)((qr << 5) | (qg << 2) | qb);
}

static void generate_fallback_cover(uint8_t out_rgb332[MUSIC_COVER_BYTES], const char *seed, uint8_t *out_accent) {
    uint32_t h = 2166136261U;
    for (const char *p = seed; *p; p++) {
        h ^= (uint8_t)*p;
        h *= 16777619U;
    }
    int r0 = 80 + (int)(h & 0x7F);
    int g0 = 90 + (int)((h >> 8) & 0x7F);
    int b0 = 80 + (int)((h >> 16) & 0x7F);
    for (int y = 0; y < (int)MUSIC_COVER_H; y++) {
        for (int x = 0; x < (int)MUSIC_COVER_W; x++) {
            int dx = x - (int)MUSIC_COVER_W / 2;
            int dy = y - (int)MUSIC_COVER_H / 2;
            int d2 = dx * dx + dy * dy;
            int r = (r0 * (96 - y) + 20 * y) / 96;
            int g = (g0 * (96 - x) + 30 * x) / 96;
            int b = b0;
            if (d2 <= 1156 && d2 >= 144) {
                /* Vinyl disc grooves */
                int groove = ((d2 / 24) & 1) ? 24 : 38;
                r = groove; g = groove; b = groove + 6;
            } else if (d2 < 144 && d2 > 16) {
                r = r0; g = g0; b = b0;
            } else if (d2 <= 16) {
                r = 18; g = 18; b = 22;
            }
            out_rgb332[y * MUSIC_COVER_W + x] = quantize_rgb332_bayer(r, g, b, x, y);
        }
    }
    *out_accent = quantize_rgb332_bayer(r0, g0, b0, 0, 0);
}

static void convert_cover_to_rgb332(const uint8_t *img_bytes, uint32_t img_len,
                                  uint8_t out_rgb332[MUSIC_COVER_BYTES],
                                  uint8_t *out_accent, const char *seed) {
    int w = 0, h = 0, comp = 0;
    uint8_t *rgb = NULL;
    if (img_bytes && img_len > 0) {
        rgb = stbi_load_from_memory(img_bytes, (int)img_len, &w, &h, &comp, 3);
    }
    if (!rgb || w <= 0 || h <= 0) {
        if (rgb) stbi_image_free(rgb);
        generate_fallback_cover(out_rgb332, seed, out_accent);
        return;
    }

    uint64_t sum_r = 0, sum_g = 0, sum_b = 0, vib_cnt = 0;
    for (int dy = 0; dy < (int)MUSIC_COVER_H; dy++) {
        int sy0 = (dy * h) / (int)MUSIC_COVER_H;
        int sy1 = ((dy + 1) * h) / (int)MUSIC_COVER_H;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int dx = 0; dx < (int)MUSIC_COVER_W; dx++) {
            int sx0 = (dx * w) / (int)MUSIC_COVER_W;
            int sx1 = ((dx + 1) * w) / (int)MUSIC_COVER_W;
            if (sx1 <= sx0) sx1 = sx0 + 1;

            int sr = 0, sg = 0, sb = 0, cnt = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const uint8_t *row = rgb + (sy * w) * 3;
                for (int sx = sx0; sx < sx1; sx++) {
                    sr += row[sx * 3 + 0];
                    sg += row[sx * 3 + 1];
                    sb += row[sx * 3 + 2];
                    cnt++;
                }
            }
            int ar = sr / cnt, ag = sg / cnt, ab = sb / cnt;
            out_rgb332[dy * MUSIC_COVER_W + dx] = quantize_rgb332_bayer(ar, ag, ab, dx, dy);

            int maxc = ar > ag ? (ar > ab ? ar : ab) : (ag > ab ? ag : ab);
            int minc = ar < ag ? (ar < ab ? ar : ab) : (ag < ab ? ag : ab);
            if (maxc > 70 && (maxc - minc) > 25) {
                sum_r += (uint64_t)ar;
                sum_g += (uint64_t)ag;
                sum_b += (uint64_t)ab;
                vib_cnt++;
            }
        }
    }
    stbi_image_free(rgb);

    if (vib_cnt > 0) {
        *out_accent = quantize_rgb332_bayer((int)(sum_r / vib_cnt), (int)(sum_g / vib_cnt), (int)(sum_b / vib_cnt), 0, 0);
    } else {
        *out_accent = ((1U << 5) | (7U << 2) | 2U); /* Spotify green fallback */
    }
}

static uint8_t *load_sidecar_cover(const char *song_path, uint32_t *out_len) {
    static const char *EXTS[3] = { ".jpg", ".png", ".bmp" };
    char buf[MAX_PATH];
    snprintf(buf, sizeof(buf), "%s", song_path);
    char *dot = strrchr(buf, '.');
    if (!dot) return NULL;
    for (int i = 0; i < 3; i++) {
        strcpy(dot, EXTS[i]);
        FILE *f = fopen(buf, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (sz > 0) {
                uint8_t *data = (uint8_t *)malloc((size_t)sz);
                if (data && fread(data, 1, (size_t)sz, f) == (size_t)sz) {
                    fclose(f);
                    *out_len = (uint32_t)sz;
                    return data;
                }
                free(data);
            }
            fclose(f);
        }
    }
    return NULL;
}

static int16_t *resample_to_48k_stereo(const int16_t *in_pcm, uint32_t in_frames, uint32_t in_ch,
                                       uint32_t in_rate, uint32_t *out_frames) {
    if (in_frames == 0 || in_rate == 0) return NULL;
    uint64_t n_out64 = ((uint64_t)in_frames * (uint64_t)MUSIC_OUT_RATE + (in_rate / 2U)) / (uint64_t)in_rate;
    if (n_out64 == 0) n_out64 = 1;
    uint32_t n_out = (uint32_t)n_out64;

    int16_t *out = (int16_t *)malloc((size_t)n_out * 2U * sizeof(int16_t));
    if (!out) return NULL;

    for (uint32_t i = 0; i < n_out; i++) {
        double pos = ((double)i * (double)in_rate) / (double)MUSIC_OUT_RATE;
        uint32_t idx = (uint32_t)pos;
        double frac = pos - (double)idx;
        if (idx >= in_frames) idx = in_frames - 1U;
        uint32_t idx2 = (idx + 1U < in_frames) ? (idx + 1U) : idx;

        int32_t l0 = in_pcm[idx * in_ch];
        int32_t l1 = in_pcm[idx2 * in_ch];
        int32_t r0 = (in_ch >= 2U) ? in_pcm[idx * in_ch + 1U] : l0;
        int32_t r1 = (in_ch >= 2U) ? in_pcm[idx2 * in_ch + 1U] : l1;

        out[i * 2U + 0U] = (int16_t)((double)l0 + ((double)(l1 - l0) * frac));
        out[i * 2U + 1U] = (int16_t)((double)r0 + ((double)(r1 - r0) * frac));
    }

    *out_frames = n_out;
    return out;
}

static uint8_t ima_encode_sample(int16_t sample, int32_t *pred, int32_t *index) {
    int32_t step = (int32_t)IMA_STEP_TABLE[*index];
    int32_t diff = (int32_t)sample - *pred;
    uint8_t nib = 0U;
    if (diff < 0) {
        nib = 8U;
        diff = -diff;
    }
    int32_t diffq = step >> 3;
    if (diff >= step) { nib |= 4U; diff -= step; diffq += step; }
    step >>= 1;
    if (diff >= step) { nib |= 2U; diff -= step; diffq += step; }
    step >>= 1;
    if (diff >= step) { nib |= 1U; diffq += step; }

    if (nib & 8U) *pred -= diffq;
    else          *pred += diffq;

    if (*pred > 32767)       *pred = 32767;
    else if (*pred < -32768) *pred = -32768;

    *index += IMA_INDEX_TABLE[nib];
    if (*index < 0)       *index = 0;
    else if (*index > 88) *index = 88;
    return nib;
}

static uint8_t *encode_adpcm_blocks(const int16_t *pcm, uint32_t num_frames, uint32_t *out_blocks, uint32_t *out_bytes) {
    uint32_t n_blocks = (num_frames + MUSIC_ADPCM_BLOCK_FRAMES - 1U) / MUSIC_ADPCM_BLOCK_FRAMES;
    if (n_blocks == 0U) n_blocks = 1U;
    uint32_t total_bytes = n_blocks * MUSIC_ADPCM_BLOCK_BYTES;
    uint8_t *buf = (uint8_t *)calloc(total_bytes, 1);
    if (!buf) return NULL;

    int32_t idx_l = 0, idx_r = 0;
    for (uint32_t b = 0; b < n_blocks; b++) {
        uint8_t *blk = buf + b * MUSIC_ADPCM_BLOCK_BYTES;
        uint32_t f0 = b * MUSIC_ADPCM_BLOCK_FRAMES;
        int16_t s0_l = (f0 < num_frames) ? pcm[f0 * 2U + 0U] : 0;
        int16_t s0_r = (f0 < num_frames) ? pcm[f0 * 2U + 1U] : 0;

        int32_t pred_l = s0_l;
        int32_t pred_r = s0_r;

        blk[0] = (uint8_t)(s0_l & 0xFF);
        blk[1] = (uint8_t)((s0_l >> 8) & 0xFF);
        blk[2] = (uint8_t)idx_l;
        blk[3] = 0U;

        blk[4] = (uint8_t)(s0_r & 0xFF);
        blk[5] = (uint8_t)((s0_r >> 8) & 0xFF);
        blk[6] = (uint8_t)idx_r;
        blk[7] = 0U;

        for (uint32_t k = 1; k < MUSIC_ADPCM_BLOCK_FRAMES; k++) {
            uint32_t fi = f0 + k;
            int16_t sl = (fi < num_frames) ? pcm[fi * 2U + 0U] : 0;
            int16_t sr = (fi < num_frames) ? pcm[fi * 2U + 1U] : 0;
            uint8_t nl = ima_encode_sample(sl, &pred_l, &idx_l);
            uint8_t nr = ima_encode_sample(sr, &pred_r, &idx_r);
            blk[8U + (k - 1U)] = (uint8_t)((nl & 0x0FU) | ((nr & 0x0FU) << 4));
        }
    }

    *out_blocks = n_blocks;
    *out_bytes = total_bytes;
    return buf;
}

typedef struct {
    MusicTrackEntry meta;
    uint8_t         cover[MUSIC_COVER_BYTES];
    uint8_t        *audio;
} PackedTrack;

static int cmp_str_ptr(const void *a, const void *b) {
    return _stricmp(*(const char *const *)a, *(const char *const *)b);
}

int main(int argc, char **argv) {
    const char *songs_dir = (argc > 1) ? argv[1] : "firmware/music/songs";
    const char *out_path  = (argc > 2) ? argv[2] : "firmware/music/music_pack.bin";

    char search_pat[MAX_PATH];
    snprintf(search_pat, sizeof(search_pat), "%s\\*", songs_dir);

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search_pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "[pack_music] Directory not found: %s\n", songs_dir);
        return 1;
    }

    char *paths[64];
    int n_paths = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (str_ends_ci(fd.cFileName, ".flac")) {
            if (n_paths < 64) {
                char *full = (char *)malloc(MAX_PATH);
                snprintf(full, MAX_PATH, "%s/%s", songs_dir, fd.cFileName);
                paths[n_paths++] = full;
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);

    if (n_paths == 0) {
        fprintf(stderr, "[pack_music] No .flac files found in %s\n", songs_dir);
        return 1;
    }
    qsort(paths, (size_t)n_paths, sizeof(char *), cmp_str_ptr);

    PackedTrack *tracks = (PackedTrack *)calloc((size_t)n_paths, sizeof(PackedTrack));
    int n_ok = 0;

    for (int i = 0; i < n_paths; i++) {
        FlacMetaCtx mctx;
        memset(&mctx, 0, sizeof(mctx));
        sanitize_title_from_filename(paths[i], mctx.title, sizeof(mctx.title), mctx.artist, sizeof(mctx.artist));
        copy_trunc(mctx.album, sizeof(mctx.album), "ATAEGINA MIX", 12);

        drflac *flac = drflac_open_file_with_metadata(paths[i], flac_meta_cb, &mctx, NULL);
        if (!flac) {
            fprintf(stderr, "[pack_music] Warning: failed to decode %s\n", paths[i]);
            free(mctx.pic_bytes);
            continue;
        }

        uint64_t total_in = flac->totalPCMFrameCount;
        int16_t *in_pcm = (int16_t *)malloc((size_t)(total_in * flac->channels * sizeof(int16_t)));
        if (!in_pcm) {
            drflac_close(flac);
            free(mctx.pic_bytes);
            continue;
        }
        drflac_uint64 read_frames = drflac_read_pcm_frames_s16(flac, total_in, in_pcm);
        uint32_t in_rate = flac->sampleRate;
        uint32_t in_ch   = flac->channels;
        drflac_close(flac);

        uint32_t out_frames = 0;
        int16_t *pcm48 = resample_to_48k_stereo(in_pcm, (uint32_t)read_frames, in_ch, in_rate, &out_frames);
        free(in_pcm);
        if (!pcm48) {
            free(mctx.pic_bytes);
            continue;
        }

        if (!mctx.pic_bytes) {
            mctx.pic_bytes = load_sidecar_cover(paths[i], &mctx.pic_size);
        }

        PackedTrack *tr = &tracks[n_ok];
        memset(tr, 0, sizeof(*tr));
        memcpy(tr->meta.title, mctx.title, sizeof(tr->meta.title));
        memcpy(tr->meta.artist, mctx.artist, sizeof(tr->meta.artist));
        memcpy(tr->meta.album, mctx.album, sizeof(tr->meta.album));
        tr->meta.sample_rate  = MUSIC_OUT_RATE;
        tr->meta.num_frames   = out_frames;
        tr->meta.duration_sec = (out_frames + MUSIC_OUT_RATE / 2U) / MUSIC_OUT_RATE;
        tr->meta.has_cover    = (mctx.pic_bytes != NULL) ? 1U : 0U;

        convert_cover_to_rgb332(mctx.pic_bytes, mctx.pic_size, tr->cover, &tr->meta.accent_rgb332, mctx.title);
        free(mctx.pic_bytes);

        tr->audio = encode_adpcm_blocks(pcm48, out_frames, &tr->meta.num_blocks, &tr->meta.audio_bytes);
        free(pcm48);
        if (!tr->audio) continue;

        printf("  [%d] %s - %s (%us, %u Hz -> 48kHz ADPCM %.1f KB, cover=%s)\n",
               n_ok + 1, tr->meta.artist, tr->meta.title,
               tr->meta.duration_sec, in_rate, tr->meta.audio_bytes / 1024.0,
               tr->meta.has_cover ? "embedded" : "generated");
        n_ok++;
    }

    for (int i = 0; i < n_paths; i++) free(paths[i]);
    if (n_ok == 0) {
        fprintf(stderr, "[pack_music] No playable tracks encoded.\n");
        free(tracks);
        return 1;
    }

    uint32_t cursor = (uint32_t)(sizeof(MusicPackHeader) + (size_t)n_ok * sizeof(MusicTrackEntry));
    for (int i = 0; i < n_ok; i++) {
        tracks[i].meta.cover_offset = cursor;
        cursor += MUSIC_COVER_BYTES;
        tracks[i].meta.audio_offset = cursor;
        cursor += tracks[i].meta.audio_bytes;
    }

    FILE *out = fopen(out_path, "wb");
    if (!out) {
        fprintf(stderr, "[pack_music] Cannot open output: %s\n", out_path);
        return 1;
    }
    MusicPackHeader hdr;
    hdr.magic = MUSIC_PACK_MAGIC;
    hdr.version = MUSIC_PACK_VERSION;
    hdr.num_tracks = (uint32_t)n_ok;
    hdr.reserved = 0U;
    fwrite(&hdr, sizeof(hdr), 1, out);
    for (int i = 0; i < n_ok; i++) {
        fwrite(&tracks[i].meta, sizeof(MusicTrackEntry), 1, out);
    }
    for (int i = 0; i < n_ok; i++) {
        fwrite(tracks[i].cover, MUSIC_COVER_BYTES, 1, out);
        fwrite(tracks[i].audio, tracks[i].meta.audio_bytes, 1, out);
        free(tracks[i].audio);
    }
    fclose(out);
    free(tracks);

    printf("[pack_music] Wrote %d track(s) -> %s (%.2f MB total)\n", n_ok, out_path, cursor / (1024.0 * 1024.0));
    return 0;
}
