#ifndef JELLYXMB_PLAYER_H
#define JELLYXMB_PLAYER_H

#include "assets.h"
#include "config.h"
#include "jellyfin.h"
#include <stdbool.h>

bool player_play_movie(const JellyXMBAssets *assets, const JellyXMBConfig *cfg, const JellyfinItem *item, bool is_direct_play);

#endif
