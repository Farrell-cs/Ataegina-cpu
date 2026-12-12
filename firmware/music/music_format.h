#ifndef ATAEGINA_MUSIC_FORMAT_H
#define ATAEGINA_MUSIC_FORMAT_H

#include <stdint.h>

#define MUSIC_PACK_MAGIC         0x58494D41U /* "AMIX" little-endian */
#define MUSIC_PACK_VERSION       1U
#define MUSIC_COVER_W            96U
#define MUSIC_COVER_H            96U
#define MUSIC_COVER_BYTES        (MUSIC_COVER_W * MUSIC_COVER_H)
#define MUSIC_OUT_RATE           48014U
#define MUSIC_ADPCM_BLOCK_FRAMES 1024U
#define MUSIC_ADPCM_BLOCK_BYTES  1032U

#ifndef MUSIC_PACK_ADDR
#define MUSIC_PACK_ADDR          0x1D000000U
#endif

typedef struct {
    uint32_t magic;      /* MUSIC_PACK_MAGIC */
    uint32_t version;    /* MUSIC_PACK_VERSION */
    uint32_t num_tracks;
    uint32_t reserved;
} MusicPackHeader;

typedef struct {
    char     title[48];
    char     artist[48];
    char     album[48];
    uint32_t sample_rate;   /* 48014 */
    uint32_t num_frames;    /* exact stereo sample count */
    uint32_t num_blocks;    /* ceil(num_frames / 1024) */
    uint32_t duration_sec;
    uint32_t cover_offset;  /* byte offset from MusicPackHeader to 96x96 RGB332 */
    uint32_t audio_offset;  /* byte offset from MusicPackHeader to ADPCM blocks */
    uint32_t audio_bytes;   /* num_blocks * 1032 */
    uint8_t  accent_rgb332; /* vibrant RGB332 accent from cover art */
    uint8_t  has_cover;
    uint8_t  reserved[2];
} MusicTrackEntry;

#endif /* ATAEGINA_MUSIC_FORMAT_H */
