#ifndef VITAFIN_XMB_H
#define VITAFIN_XMB_H

#include "assets.h"
#include "config.h"
#include "jellyfin.h"
#include <stdbool.h>

typedef enum {
    XMB_CAT_SERVER = 0,
    XMB_CAT_RESUME,
    XMB_CAT_MOVIES,
    XMB_CAT_TVSHOWS,
    XMB_CAT_MUSIC,
    XMB_CAT_SETTINGS,
    XMB_CAT_COUNT
} XmbCategoryId;

typedef struct {
    VitaFinConfig   *cfg;
    VitaFinAssets   *assets;
    JellyfinStatus   jf_status;

    JellyfinView     views[JF_MAX_VIEWS];
    int              view_count;

    JellyfinItem     items[XMB_CAT_COUNT][JF_MAX_ITEMS];
    int              item_counts[XMB_CAT_COUNT];

    int              active_cat;
    int              selected_item[XMB_CAT_COUNT];

    float            cat_scroll_x;
    float            item_scroll_y;

    char             cached_poster_id[40];
    vita2d_texture  *cached_poster;
    int              poster_debounce;

    char             clock_str[32];
    int              battery_pct;
    bool             battery_charging;
    int              status_refresh;

    char             toast_msg[192];
    int              toast_timer;
    bool             should_quit;
} XmbState;

void xmb_init(XmbState *xmb, VitaFinConfig *cfg, VitaFinAssets *assets);
void xmb_connect_and_sync(XmbState *xmb);
void xmb_update_and_draw(XmbState *xmb);
void xmb_shutdown(XmbState *xmb);

#endif
