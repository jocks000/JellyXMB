#ifndef JELLYXMB_CONFIG_H
#define JELLYXMB_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#define JELLYXMB_DATA_DIR    "ux0:data/JellyXMB"
#define JELLYXMB_CONFIG_PATH "ux0:data/JellyXMB/config.json"

typedef struct {
    char server_url[192];
    char username[64];
    char password[64];
    char access_token[64];
    char user_id[40];
    char device_id[40];
    char language[8];
    int  max_video_bitrate;
    int  theme_mode;
    bool prefer_direct_play;
    bool enable_xmb_sounds;
    bool first_boot_done;
} JellyXMBConfig;

void config_set_defaults(JellyXMBConfig *cfg);
bool config_load(JellyXMBConfig *cfg);
bool config_save(const JellyXMBConfig *cfg);

#endif
