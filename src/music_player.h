#ifndef JELLYXMB_MUSIC_PLAYER_H
#define JELLYXMB_MUSIC_PLAYER_H

#include "assets.h"
#include <vita2d.h>
#include <stdbool.h>

typedef enum {
    PS3_VIS_GAIA = 0,
    PS3_VIS_CANYON,
    PS3_VIS_CLASSIC,
    PS3_VIS_COUNT
} Ps3VisualizerMode;

void music_player_run(
    const JellyXMBAssets *assets,
    const char          *title,
    const char          *subtitle,
    const char          *stream_url,
    vita2d_texture      *cover_art
);

#endif
