#ifndef JELLYXMB_AUDIO_H
#define JELLYXMB_AUDIO_H

#include <stdbool.h>

typedef enum {
    XMB_SND_CURSOR = 0,
    XMB_SND_DECIDE,
    XMB_SND_CANCEL,
    XMB_SND_CATEGORY_DECIDE,
    XMB_SND_OPTION,
    XMB_SND_SYSTEM_OK,
    XMB_SND_SYSTEM_NG,
    XMB_SND_ERROR,
    XMB_SND_COLDBOOT,
    XMB_SND_COUNT
} XmbSoundId;

bool audio_init(bool enabled);
void audio_set_enabled(bool enabled);
void audio_play(XmbSoundId id);
void audio_play_oneshot_file(const char *path);
void audio_release_coldboot(void);
void audio_shutdown(void);

#endif
