#ifndef VITAFIN_PLAYER_H
#define VITAFIN_PLAYER_H

#include "assets.h"
#include "config.h"
#include "jellyfin.h"
#include <stdbool.h>

bool player_play_movie(const VitaFinAssets *assets, const VitaFinConfig *cfg, const JellyfinItem *item, bool is_direct_play);

#endif
