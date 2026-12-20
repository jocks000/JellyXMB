#include "assets.h"

#include <psp2/io/fcntl.h>
#include <stdlib.h>
#include <string.h>

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

static const char *kIconPaths[ICON_COUNT] = {
    [ICON_CAT_NETWORK]       = "app0:/assets/icons/xmb/cat_network.png",
    [ICON_CAT_MOVIES]        = "app0:/assets/icons/xmb/cat_movies.png",
    [ICON_CAT_TVSHOWS]       = "app0:/assets/icons/xmb/cat_tvshows.png",
    [ICON_CAT_MUSIC]         = "app0:/assets/icons/xmb/cat_music.png",
    [ICON_CAT_RESUME]        = "app0:/assets/icons/xmb/icon_play_circle.png",
    [ICON_CAT_SETTINGS]      = "app0:/assets/icons/xmb/cat_settings.png",
    [ICON_FOLDER]            = "app0:/assets/icons/xmb/icon_folder.png",
    [ICON_REFRESH]           = "app0:/assets/icons/xmb/icon_refresh.png",
    [ICON_AUTH]              = "app0:/assets/icons/xmb/icon_auth.png",
    [ICON_WRENCH]            = "app0:/assets/icons/xmb/icon_wrench.png",
    [ICON_SOUND_SETTINGS]    = "app0:/assets/icons/xmb/icon_sound_settings.png",
    [ICON_VIDEO_SETTINGS]    = "app0:/assets/icons/xmb/icon_video_settings.png",
    [ICON_POWER]             = "app0:/assets/icons/xmb/icon_power.png",
    [ICON_JELLYFIN_LOGO]     = "app0:/assets/icons/ui/jellyfin_logo.png",
    [ICON_PARTICLE_SPARK]    = "app0:/assets/icons/ui/particle_spark.png",
    [ICON_BTN_CROSS]         = "app0:/assets/icons/ui/btn_cross.png",
    [ICON_BTN_CIRCLE]        = "app0:/assets/icons/ui/btn_circle.png",
    [ICON_BTN_TRIANGLE]      = "app0:/assets/icons/ui/btn_triangle.png",
    [ICON_PLAYER_PLAY]       = "app0:/assets/icons/player/play_focus.png",
    [ICON_PLAYER_PAUSE]      = "app0:/assets/icons/player/pause_focus.png",
};

unsigned char *assets_decode_image_rgba(const void *data, size_t size, int *out_w, int *out_h) {
    if (!data || size < 16 || !out_w || !out_h) return NULL;
    int w = 0, h = 0, ch = 0;
    unsigned char *rgba = stbi_load_from_memory((const stbi_uc *)data, (int)size, &w, &h, &ch, 4);
    if (!rgba || w <= 0 || h <= 0) {
        if (rgba) stbi_image_free(rgba);
        return NULL;
    }
    *out_w = w;
    *out_h = h;
    return rgba;
}

void assets_free_rgba(unsigned char *rgba) {
    if (rgba) stbi_image_free(rgba);
}

vita2d_texture *assets_texture_from_rgba(const unsigned char *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return NULL;
    vita2d_texture *tex = vita2d_create_empty_texture((unsigned int)w, (unsigned int)h);
    if (!tex) return NULL;
    unsigned char *dst = (unsigned char *)vita2d_texture_get_datap(tex);
    unsigned int stride = vita2d_texture_get_stride(tex);
    unsigned int row_bytes = (unsigned int)w * 4;
    for (int y = 0; y < h; y++) {
        memcpy(dst + (size_t)y * stride, rgba + (size_t)y * row_bytes, row_bytes);
    }
    vita2d_texture_set_filters(tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    return tex;
}

vita2d_texture *assets_load_image_mem(const void *data, size_t size) {
    int w = 0, h = 0;
    unsigned char *rgba = assets_decode_image_rgba(data, size, &w, &h);
    if (!rgba) return NULL;
    vita2d_texture *tex = assets_texture_from_rgba(rgba, w, h);
    assets_free_rgba(rgba);
    return tex;
}

vita2d_texture *assets_load_image_file(const char *path) {
    if (!path || !path[0]) return NULL;
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return NULL;

    SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (sz <= 16 || sz > 8 * 1024 * 1024) {
        sceIoClose(fd);
        return NULL;
    }

    unsigned char *buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) {
        sceIoClose(fd);
        return NULL;
    }
    SceSSize rd = sceIoRead(fd, buf, (SceSize)sz);
    sceIoClose(fd);
    if (rd <= 16) {
        free(buf);
        return NULL;
    }

    vita2d_texture *tex = assets_load_image_mem(buf, (size_t)rd);
    free(buf);
    return tex;
}

bool assets_load(JellyXMBAssets *assets) {
    memset(assets, 0, sizeof(*assets));

    for (int i = 0; i < ICON_COUNT; i++) {
        if (kIconPaths[i]) {
            assets->icons[i] = assets_load_image_file(kIconPaths[i]);
        }
    }

    assets->font_regular = vita2d_load_font_file("app0:/assets/fonts/xmb_regular.ttf");
    assets->font_bold    = vita2d_load_font_file("app0:/assets/fonts/xmb_bold.ttf");
    assets->font_light   = vita2d_load_font_file("app0:/assets/fonts/xmb_light.ttf");

    return (assets->font_regular != NULL);
}

void assets_unload(JellyXMBAssets *assets) {
    vita2d_wait_rendering_done();
    for (int i = 0; i < ICON_COUNT; i++) {
        if (assets->icons[i]) {
            vita2d_free_texture(assets->icons[i]);
            assets->icons[i] = NULL;
        }
    }
    if (assets->font_regular) { vita2d_free_font(assets->font_regular); assets->font_regular = NULL; }
    if (assets->font_bold)    { vita2d_free_font(assets->font_bold);    assets->font_bold = NULL; }
    if (assets->font_light)   { vita2d_free_font(assets->font_light);   assets->font_light = NULL; }
}
