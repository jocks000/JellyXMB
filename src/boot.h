#ifndef JELLYXMB_BOOT_H
#define JELLYXMB_BOOT_H

#include "assets.h"
#include "config.h"
#include "jellyfin.h"
#include <stdbool.h>

void boot_run_sequence(const JellyXMBAssets *assets);
void boot_run_gameboot(const JellyXMBAssets *assets, const char *title, bool direct_play);
bool boot_run_recovery_setup(JellyXMBConfig *cfg, const JellyXMBAssets *assets, JellyfinStatus *status, bool is_first_boot);

#endif
