#ifndef JELLYXMB_ASSETS_H
#define JELLYXMB_ASSETS_H

#include <vita2d.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    ICON_CAT_NETWORK = 0,
    ICON_CAT_MOVIES,
    ICON_CAT_TVSHOWS,
    ICON_CAT_MUSIC,
    ICON_CAT_RESUME,
    ICON_CAT_SETTINGS,
    ICON_FOLDER,
    ICON_REFRESH,
    ICON_AUTH,
    ICON_WRENCH,
    ICON_SOUND_SETTINGS,
    ICON_VIDEO_SETTINGS,
    ICON_POWER,
    ICON_JELLYFIN_LOGO,
    ICON_PARTICLE_SPARK,
    ICON_BTN_CROSS,
    ICON_BTN_CIRCLE,
    ICON_BTN_TRIANGLE,
    ICON_PLAYER_PLAY,
    ICON_PLAYER_PAUSE,
    ICON_COUNT
} AssetIconId;

typedef struct {
    vita2d_texture *icons[ICON_COUNT];
    vita2d_font    *font_regular;
    vita2d_font    *font_bold;
    vita2d_font    *font_light;
} JellyXMBAssets;

bool assets_load(JellyXMBAssets *assets);
void assets_unload(JellyXMBAssets *assets);
vita2d_texture *assets_load_image_file(const char *path);
vita2d_texture *assets_load_image_mem(const void *data, size_t size);
unsigned char  *assets_decode_image_rgba(const void *data, size_t size, int *out_w, int *out_h);
void            assets_free_rgba(unsigned char *rgba);
vita2d_texture *assets_texture_from_rgba(const unsigned char *rgba, int w, int h);

#endif
