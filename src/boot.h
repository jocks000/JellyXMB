#ifndef VITAFIN_BOOT_H
#define VITAFIN_BOOT_H

#include "assets.h"
#include "config.h"
#include "jellyfin.h"
#include <stdbool.h>

void boot_run_sequence(const VitaFinAssets *assets);
void boot_run_gameboot(const VitaFinAssets *assets, const char *title, bool direct_play);
bool boot_run_recovery_setup(VitaFinConfig *cfg, const VitaFinAssets *assets, JellyfinStatus *status, bool is_first_boot);

#endif
