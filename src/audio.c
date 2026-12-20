#include "audio.h"

#include <psp2/audioout.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define AUDIO_SAMPLES_PER_BUF 512
#define AUDIO_SAMPLE_RATE     48000
#define AUDIO_MAX_VOICES      4

typedef struct {
    int16_t *pcm;
    uint32_t frames;
} WavBuffer;

typedef struct {
    const int16_t *pcm;
    uint32_t       frames;
    uint32_t       pos;
    bool           active;
    bool           free_on_end;
} Voice;

static const char *kSoundPaths[XMB_SND_COUNT] = {
    [XMB_SND_CURSOR]          = "app0:/assets/sounds/snd_cursor.wav",
    [XMB_SND_DECIDE]          = "app0:/assets/sounds/snd_decide.wav",
    [XMB_SND_CANCEL]          = "app0:/assets/sounds/snd_cancel.wav",
    [XMB_SND_CATEGORY_DECIDE] = "app0:/assets/sounds/snd_category_decide.wav",
    [XMB_SND_OPTION]          = "app0:/assets/sounds/snd_option.wav",
    [XMB_SND_SYSTEM_OK]       = "app0:/assets/sounds/snd_system_ok.wav",
    [XMB_SND_SYSTEM_NG]       = "app0:/assets/sounds/snd_system_ng.wav",
    [XMB_SND_ERROR]           = "app0:/assets/sounds/snd_error.wav",
    [XMB_SND_COLDBOOT]        = "app0:/assets/sounds/coldboot.wav",
};

static WavBuffer     g_sounds[XMB_SND_COUNT];
static Voice         g_voices[AUDIO_MAX_VOICES];
static SceUID        g_mutex   = -1;
static SceUID        g_thread  = -1;
static int           g_port    = -1;
static volatile bool g_running = false;
static volatile bool g_enabled = true;

static uint16_t rd_u16_le(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool load_wav_file(const char *path, WavBuffer *out) {
    memset(out, 0, sizeof(*out));
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return false;

    SceOff file_sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (file_sz < 44 || file_sz > 4 * 1024 * 1024) {
        sceIoClose(fd);
        return false;
    }

    uint8_t *raw = (uint8_t *)malloc((size_t)file_sz);
    if (!raw) {
        sceIoClose(fd);
        return false;
    }
    SceSSize rd = sceIoRead(fd, raw, (SceSize)file_sz);
    sceIoClose(fd);
    if (rd < 44 || memcmp(raw, "RIFF", 4) != 0 || memcmp(raw + 8, "WAVE", 4) != 0) {
        free(raw);
        return false;
    }

    uint16_t channels = 2;
    uint16_t bits_per_sample = 16;
    const uint8_t *data_ptr = NULL;
    uint32_t data_len = 0;

    size_t off = 12;
    while (off + 8 <= (size_t)rd) {
        uint32_t chunk_sz = rd_u32_le(raw + off + 4);
        if (off + 8 + chunk_sz > (size_t)rd) break;

        if (memcmp(raw + off, "fmt ", 4) == 0 && chunk_sz >= 16) {
            channels        = rd_u16_le(raw + off + 10);
            bits_per_sample = rd_u16_le(raw + off + 22);
        } else if (memcmp(raw + off, "data", 4) == 0) {
            data_ptr = raw + off + 8;
            data_len = chunk_sz;
            break;
        }
        off += 8 + chunk_sz + (chunk_sz & 1);
    }

    if (!data_ptr || bits_per_sample != 16 || (channels != 1 && channels != 2)) {
        free(raw);
        return false;
    }

    uint32_t frames = data_len / (uint32_t)(channels * 2);
    int16_t *pcm = (int16_t *)malloc((size_t)frames * 2 * sizeof(int16_t));
    if (!pcm) {
        free(raw);
        return false;
    }

    const int16_t *src = (const int16_t *)data_ptr;
    if (channels == 2) {
        memcpy(pcm, src, (size_t)frames * 2 * sizeof(int16_t));
    } else {
        for (uint32_t i = 0; i < frames; i++) {
            pcm[i * 2]     = src[i];
            pcm[i * 2 + 1] = src[i];
        }
    }

    free(raw);
    out->pcm    = pcm;
    out->frames = frames;
    return true;
}

static int audio_thread_func(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    int16_t mix_buf[AUDIO_SAMPLES_PER_BUF * 2];

    while (g_running) {
        bool any_active = false;

        sceKernelLockMutex(g_mutex, 1, NULL);
        for (int v = 0; v < AUDIO_MAX_VOICES; v++) {
            if (!g_voices[v].active) continue;
            if (!any_active) {
                memset(mix_buf, 0, sizeof(mix_buf));
                any_active = true;
            }
            Voice *vc = &g_voices[v];
            uint32_t rem = vc->frames - vc->pos;
            uint32_t n = rem < AUDIO_SAMPLES_PER_BUF ? rem : AUDIO_SAMPLES_PER_BUF;

            const int16_t *src = vc->pcm + vc->pos * 2;
            for (uint32_t i = 0; i < n * 2; i++) {
                int32_t s = (int32_t)mix_buf[i] + (int32_t)src[i];
                if (s > 32767)  s = 32767;
                if (s < -32768) s = -32768;
                mix_buf[i] = (int16_t)s;
            }
            vc->pos += n;
            if (vc->pos >= vc->frames) {
                vc->active = false;
                if (vc->free_on_end) {
                    free((void *)vc->pcm);
                    vc->pcm = NULL;
                    vc->free_on_end = false;
                }
            }
        }
        sceKernelUnlockMutex(g_mutex, 1);

        if (any_active) {
            sceAudioOutOutput(g_port, mix_buf);
        } else {
            sceKernelDelayThread(16000);
        }
    }

    return sceKernelExitDeleteThread(0);
}

bool audio_init(bool enabled) {
    g_enabled = enabled;
    memset(g_sounds, 0, sizeof(g_sounds));
    memset(g_voices, 0, sizeof(g_voices));

    for (int i = 0; i < XMB_SND_COUNT; i++) {
        load_wav_file(kSoundPaths[i], &g_sounds[i]);
    }

    g_port = sceAudioOutOpenPort(
        SCE_AUDIO_OUT_PORT_TYPE_BGM,
        AUDIO_SAMPLES_PER_BUF,
        AUDIO_SAMPLE_RATE,
        SCE_AUDIO_OUT_MODE_STEREO
    );
    if (g_port < 0) return false;

    int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
    sceAudioOutSetVolume(g_port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);

    g_mutex = sceKernelCreateMutex("JellyXMBAudioMutex", 0, 0, NULL);
    g_running = true;
    g_thread = sceKernelCreateThread(
        "JellyXMBAudioThread",
        audio_thread_func,
        0x10000100,
        0x8000,
        0,
        0,
        NULL
    );
    if (g_thread >= 0) sceKernelStartThread(g_thread, 0, NULL);
    return true;
}

void audio_set_enabled(bool enabled) {
    g_enabled = enabled;
}

void audio_play(XmbSoundId id) {
    if (!g_enabled || (unsigned)id >= XMB_SND_COUNT) return;
    if (!g_sounds[id].pcm || g_sounds[id].frames == 0 || g_mutex < 0) return;

    sceKernelLockMutex(g_mutex, 1, NULL);
    int slot = 0;
    for (int i = 0; i < AUDIO_MAX_VOICES; i++) {
        if (!g_voices[i].active) {
            slot = i;
            break;
        }
    }
    if (g_voices[slot].free_on_end && g_voices[slot].pcm) {
        free((void *)g_voices[slot].pcm);
    }
    g_voices[slot].pcm         = g_sounds[id].pcm;
    g_voices[slot].frames      = g_sounds[id].frames;
    g_voices[slot].pos         = 0;
    g_voices[slot].active      = true;
    g_voices[slot].free_on_end = false;
    sceKernelUnlockMutex(g_mutex, 1);
}

void audio_play_oneshot_file(const char *path) {
    if (!g_enabled || !path || g_mutex < 0) return;
    WavBuffer wb;
    if (!load_wav_file(path, &wb)) return;

    sceKernelLockMutex(g_mutex, 1, NULL);
    int slot = 0;
    for (int i = 0; i < AUDIO_MAX_VOICES; i++) {
        if (!g_voices[i].active) {
            slot = i;
            break;
        }
    }
    if (g_voices[slot].free_on_end && g_voices[slot].pcm) {
        free((void *)g_voices[slot].pcm);
    }
    g_voices[slot].pcm         = wb.pcm;
    g_voices[slot].frames      = wb.frames;
    g_voices[slot].pos         = 0;
    g_voices[slot].active      = true;
    g_voices[slot].free_on_end = true;
    sceKernelUnlockMutex(g_mutex, 1);
}

void audio_release_coldboot(void) {
    if (g_mutex < 0 || !g_sounds[XMB_SND_COLDBOOT].pcm) return;
    sceKernelLockMutex(g_mutex, 1, NULL);
    int16_t *cb_pcm = g_sounds[XMB_SND_COLDBOOT].pcm;
    bool playing = false;
    for (int i = 0; i < AUDIO_MAX_VOICES; i++) {
        if (g_voices[i].active && g_voices[i].pcm == cb_pcm) {
            g_voices[i].free_on_end = true;
            playing = true;
        }
    }
    g_sounds[XMB_SND_COLDBOOT].pcm    = NULL;
    g_sounds[XMB_SND_COLDBOOT].frames = 0;
    sceKernelUnlockMutex(g_mutex, 1);
    if (!playing) free(cb_pcm);
}

void audio_shutdown(void) {
    g_running = false;
    if (g_thread >= 0) {
        sceKernelWaitThreadEnd(g_thread, NULL, NULL);
        g_thread = -1;
    }
    if (g_port >= 0) {
        sceAudioOutReleasePort(g_port);
        g_port = -1;
    }
    if (g_mutex >= 0) {
        sceKernelDeleteMutex(g_mutex);
        g_mutex = -1;
    }
    for (int i = 0; i < AUDIO_MAX_VOICES; i++) {
        if (g_voices[i].free_on_end && g_voices[i].pcm) {
            free((void *)g_voices[i].pcm);
            g_voices[i].pcm = NULL;
        }
    }
    for (int i = 0; i < XMB_SND_COUNT; i++) {
        free(g_sounds[i].pcm);
        g_sounds[i].pcm = NULL;
    }
}
