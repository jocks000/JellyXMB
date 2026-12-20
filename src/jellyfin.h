#ifndef JELLYXMB_JELLYFIN_H
#define JELLYXMB_JELLYFIN_H

#include "config.h"
#include <vita2d.h>
#include <stdbool.h>
#include <stdint.h>

#define JF_MAX_VIEWS 12
#define JF_MAX_ITEMS 64

typedef enum {
    JF_ITEM_UNKNOWN = 0,
    JF_ITEM_MOVIE,
    JF_ITEM_SERIES,
    JF_ITEM_SEASON,
    JF_ITEM_EPISODE,
    JF_ITEM_AUDIO,
    JF_ITEM_ALBUM,
    JF_ITEM_FOLDER
} JellyfinItemType;

typedef struct {
    char id[40];
    char name[64];
    char collection_type[24];
} JellyfinView;

typedef struct {
    char             id[40];
    char             image_item_id[40];
    char             primary_image_tag[40];
    char             name[96];
    char             subtitle[64];
    char             overview[240];
    char             video_codec[12];
    char             video_profile[16];
    char             audio_codec[12];
    int64_t          runtime_ticks;
    int64_t          playback_pos_ticks;
    int16_t          production_year;
    int16_t          video_level;
    int16_t          video_width;
    int16_t          video_height;
    int8_t           audio_channels;
    uint8_t          type;
    bool             has_primary_image;
} JellyfinItem;

typedef struct {
    bool connected;
    char server_name[96];
    char server_version[24];
    char last_error[160];
} JellyfinStatus;

bool jellyfin_net_init(void);
void jellyfin_net_shutdown(void);

bool jellyfin_ping(const JellyXMBConfig *cfg, JellyfinStatus *status);
bool jellyfin_authenticate(JellyXMBConfig *cfg, JellyfinStatus *status);

int  jellyfin_get_views(const JellyXMBConfig *cfg, JellyfinView *views, int max_views);
int  jellyfin_get_items(const JellyXMBConfig *cfg, const char *parent_id, JellyfinItem *items, int max_items);
int  jellyfin_get_resume(const JellyXMBConfig *cfg, JellyfinItem *items, int max_items);

vita2d_texture *jellyfin_fetch_poster(const JellyXMBConfig *cfg, const JellyfinItem *item, int max_w, int max_h);
uint8_t        *jellyfin_fetch_poster_raw(const JellyXMBConfig *cfg, const char *image_item_id, const char *image_tag, int max_w, int max_h, size_t *out_size);
bool            jellyfin_dashboard_scan_libraries(const JellyXMBConfig *cfg);
int             jellyfin_dashboard_get_sessions(const JellyXMBConfig *cfg, char *summary, size_t sum_sz);
bool            jellyfin_dashboard_get_system_info(const JellyXMBConfig *cfg, char *os_out, size_t os_sz, char *arch_out, size_t arch_sz);

bool jellyfin_can_direct_play(const JellyfinItem *item);
void jellyfin_resolve_hls(const JellyXMBConfig *cfg, const JellyfinItem *item, char *out_session_id, size_t sess_sz, char *out_ms_id, size_t ms_sz, char *out_url, size_t out_sz);
void jellyfin_report_playback(const JellyXMBConfig *cfg, const char *item_id, const char *ms_id, const char *play_session_id, bool started);
void jellyfin_stop_transcode(const JellyXMBConfig *cfg, const char *play_session_id);
void jellyfin_build_audio_url(const JellyXMBConfig *cfg, const JellyfinItem *item, char *out_url, size_t out_sz);

#endif
