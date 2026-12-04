#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "config.h"
#include "doomfeatures.h"
#include "doomtype.h"
#include "deh_str.h"
#include "i_sound.h"
#include "m_misc.h"
#include "w_wad.h"
#include "audio_pcm.h"

#define WAD_BASE          ((const uint8_t *)0x11000000U)
#define NUM_DOOM_CHANNELS 8
#define OUT_SAMPLE_RATE   48014U

int   use_libsamplerate   = 0;
float libsamplerate_scale = 0.65f;

typedef struct {
    int            active;
    const uint8_t *pcm;
    uint32_t       len;
    uint32_t       pos_fp;
    uint32_t       step_fp;
    int32_t        left_vol;
    int32_t        right_vol;
} RiscvSfxChan;

static RiscvSfxChan g_chans[NUM_DOOM_CHANNELS];
static int          g_snd_init       = 0;
static boolean      g_use_sfx_prefix = true;

void I_InitTimidityConfig(void) {
}

void I_RiscvPumpAudio(void) {
    if (!g_snd_init || !audio_pcm_half_empty()) {
        return;
    }

    uint32_t guard = 512U;
    while (guard > 0U && audio_pcm_half_empty()) {
        guard--;
        int32_t l_acc = 0;
        int32_t r_acc = 0;

        for (int c = 0; c < NUM_DOOM_CHANNELS; c++) {
            RiscvSfxChan *ch = &g_chans[c];
            if (!ch->active) {
                continue;
            }
            uint32_t idx = ch->pos_fp >> 16;
            if (idx >= ch->len) {
                ch->active = 0;
                continue;
            }
            int32_t s = (int32_t)ch->pcm[idx] - 128;
            l_acc += s * ch->left_vol;
            r_acc += s * ch->right_vol;
            ch->pos_fp += ch->step_fp;
        }

        if (l_acc > 32767)       l_acc = 32767;
        else if (l_acc < -32768) l_acc = -32768;
        if (r_acc > 32767)       r_acc = 32767;
        else if (r_acc < -32768) r_acc = -32768;

        audio_pcm_push_sample((int16_t)l_acc, (int16_t)r_acc);
    }
}

static boolean I_RiscvInitSound(boolean use_sfx_prefix) {
    g_use_sfx_prefix = use_sfx_prefix;
    for (int i = 0; i < NUM_DOOM_CHANNELS; i++) {
        g_chans[i].active = 0;
    }
    audio_pcm_init();
    g_snd_init = 1;
    I_RiscvPumpAudio();
    return true;
}

static void I_RiscvShutdownSound(void) {
    for (int i = 0; i < NUM_DOOM_CHANNELS; i++) {
        g_chans[i].active = 0;
    }
    g_snd_init = 0;
    audio_pcm_disable();
}

static int I_RiscvGetSfxLumpNum(sfxinfo_t *sfx) {
    char namebuf[9];
    if (!sfx) {
        return -1;
    }
    if (sfx->link != NULL) {
        sfx = sfx->link;
    }
    if (g_use_sfx_prefix) {
        M_snprintf(namebuf, sizeof(namebuf), "ds%s", DEH_String(sfx->name));
    } else {
        M_StringCopy(namebuf, DEH_String(sfx->name), sizeof(namebuf));
    }
    return W_CheckNumForName(namebuf);
}

static void I_RiscvUpdateSoundParams(int handle, int vol, int sep) {
    if (!g_snd_init || handle < 0 || handle >= NUM_DOOM_CHANNELS) {
        return;
    }
    if (sep < 0)   sep = 0;
    if (sep > 254) sep = 254;
    if (vol < 0)   vol = 0;
    if (vol > 127) vol = 127;

    g_chans[handle].left_vol  = ((254 - sep) * vol) / 127;
    g_chans[handle].right_vol = (sep * vol) / 127;
}

static int I_RiscvStartSound(sfxinfo_t *sfxinfo, int channel, int vol, int sep) {
    if (!g_snd_init || channel < 0 || channel >= NUM_DOOM_CHANNELS || !sfxinfo) {
        return -1;
    }
    int lump = sfxinfo->lumpnum;
    if (lump < 0 || (unsigned int)lump >= numlumps) {
        return -1;
    }

    const uint8_t *raw = WAD_BASE + (uint32_t)lumpinfo[lump].position;
    uint32_t lump_len  = (uint32_t)lumpinfo[lump].size;
    if (lump_len <= 8U) {
        return -1;
    }

    uint16_t fmt  = (uint16_t)raw[0] | ((uint16_t)raw[1] << 8);
    uint16_t rate = (uint16_t)raw[2] | ((uint16_t)raw[3] << 8);
    uint32_t cnt  = (uint32_t)raw[4] | ((uint32_t)raw[5] << 8) |
                    ((uint32_t)raw[6] << 16) | ((uint32_t)raw[7] << 24);
    if (fmt != 3U) {
        return -1;
    }
    if (rate == 0U) {
        rate = 11025U;
    }
    uint32_t avail = lump_len - 8U;
    if (cnt > avail) {
        cnt = avail;
    }
    const uint8_t *pcm = raw + 8U;
    if (cnt > 32U) {
        pcm += 16U;
        cnt -= 32U;
    }
    if (cnt == 0U) {
        return -1;
    }

    RiscvSfxChan *ch = &g_chans[channel];
    ch->pcm     = pcm;
    ch->len     = cnt;
    ch->pos_fp  = 0U;
    ch->step_fp = ((uint32_t)rate << 16) / OUT_SAMPLE_RATE;
    if (ch->step_fp == 0U) {
        ch->step_fp = 1U;
    }
    I_RiscvUpdateSoundParams(channel, vol, sep);
    ch->active  = 1;

    return channel;
}

static void I_RiscvStopSound(int channel) {
    if (channel >= 0 && channel < NUM_DOOM_CHANNELS) {
        g_chans[channel].active = 0;
    }
}

static boolean I_RiscvSoundIsPlaying(int channel) {
    if (!g_snd_init || channel < 0 || channel >= NUM_DOOM_CHANNELS) {
        return false;
    }
    RiscvSfxChan *ch = &g_chans[channel];
    return (ch->active && (ch->pos_fp >> 16) < ch->len) ? true : false;
}

static void I_RiscvCacheSounds(sfxinfo_t *sounds, int num_sounds) {
    (void)sounds;
    (void)num_sounds;
}

static snddevice_t sound_riscv_devices[] = {
    SNDDEVICE_SB,
    SNDDEVICE_PAS,
    SNDDEVICE_GUS,
    SNDDEVICE_WAVEBLASTER,
    SNDDEVICE_SOUNDCANVAS,
    SNDDEVICE_AWE32,
};

sound_module_t DG_sound_module = {
    sound_riscv_devices,
    sizeof(sound_riscv_devices) / sizeof(sound_riscv_devices[0]),
    I_RiscvInitSound,
    I_RiscvShutdownSound,
    I_RiscvGetSfxLumpNum,
    I_RiscvPumpAudio,
    I_RiscvUpdateSoundParams,
    I_RiscvStartSound,
    I_RiscvStopSound,
    I_RiscvSoundIsPlaying,
    I_RiscvCacheSounds,
};

/* Minimal non-NULL music module stubs (music handled cleanly as silent) */
static boolean I_MusInit(void)                         { return true; }
static void    I_MusShutdown(void)                     {}
static void    I_MusSetVolume(int vol)                 { (void)vol; }
static void    I_MusPause(void)                        {}
static void    I_MusResume(void)                       {}
static void   *I_MusRegister(void *data, int len)      { (void)data; (void)len; return (void *)1; }
static void    I_MusUnregister(void *handle)           { (void)handle; }
static void    I_MusPlay(void *handle, boolean loop)   { (void)handle; (void)loop; }
static void    I_MusStop(void)                         {}
static boolean I_MusIsPlaying(void)                    { return false; }
static void    I_MusPoll(void)                         {}

static snddevice_t music_riscv_devices[] = {
    SNDDEVICE_SB,
    SNDDEVICE_ADLIB,
};

music_module_t DG_music_module = {
    music_riscv_devices,
    sizeof(music_riscv_devices) / sizeof(music_riscv_devices[0]),
    I_MusInit,
    I_MusShutdown,
    I_MusSetVolume,
    I_MusPause,
    I_MusResume,
    I_MusRegister,
    I_MusUnregister,
    I_MusPlay,
    I_MusStop,
    I_MusIsPlaying,
    I_MusPoll,
};
