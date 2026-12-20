#ifndef JELLYXMB_XMB_H
#define JELLYXMB_XMB_H

#include "assets.h"
#include "config.h"
#include "jellyfin.h"
#include <psp2/types.h>
#include <stdbool.h>

#define XMB_POSTER_CACHE_SLOTS 10

typedef enum {
    XMB_CAT_SERVER = 0,
    XMB_CAT_DASHBOARD,
    XMB_CAT_RESUME,
    XMB_CAT_MOVIES,
    XMB_CAT_TVSHOWS,
    XMB_CAT_MUSIC,
    XMB_CAT_SETTINGS,
    XMB_CAT_COUNT
} XmbCategoryId;

typedef struct {
    char            item_id[40];
    vita2d_texture *tex;
    uint32_t        last_used;
} XmbPosterSlot;

typedef struct {
    JellyXMBConfig   *cfg;
    JellyXMBAssets   *assets;
    JellyfinStatus   jf_status;

    JellyfinView     views[JF_MAX_VIEWS];
    int              view_count;

    JellyfinItem     items[XMB_CAT_COUNT][JF_MAX_ITEMS];
    int              item_counts[XMB_CAT_COUNT];

    int              active_cat;
    int              selected_item[XMB_CAT_COUNT];

    float            cat_scroll_x;
    float            item_scroll_y;

    XmbPosterSlot    poster_cache[XMB_POSTER_CACHE_SLOTS];
    uint32_t         poster_tick;
    char             active_poster_id[40];
    vita2d_texture  *active_poster;
    float            poster_alpha;

    SceUID           poster_thid;
    SceUID           poster_mtx;
    volatile int     poster_stop;
    volatile int     poster_paused;
    volatile uint32_t req_gen;
    char             req_item_id[40];
    char             req_img_id[40];
    char             req_img_tag[40];
    volatile uint32_t ready_gen;
    char             ready_item_id[40];
    unsigned char   *ready_rgba;
    int              ready_w;
    int              ready_h;

    char             dash_os[48];
    char             dash_arch[24];
    char             dash_sessions[160];
    char             dash_vpn[144];
    int              dash_session_cnt;

    char             clock_str[32];
    char             battery_str[16];
    int              battery_pct;
    bool             battery_charging;
    int              status_refresh;

    char             toast_msg[192];
    int              toast_timer;
    bool             should_quit;
} XmbState;

void xmb_init(XmbState *xmb, JellyXMBConfig *cfg, JellyXMBAssets *assets);
void xmb_connect_and_sync(XmbState *xmb);
void xmb_update_and_draw(XmbState *xmb);
void xmb_shutdown(XmbState *xmb);

#endif
