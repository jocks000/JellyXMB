#include "xmb.h"
#include "audio.h"
#include "bg.h"
#include "boot.h"
#include "i18n.h"
#include "music_player.h"
#include "player.h"

#include <math.h>
#include <psp2/ctrl.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SCREEN_W 960
#define SCREEN_H 544

typedef struct {
    StrId       label_id;
    AssetIconId icon;
} XmbCategoryDef;

static const XmbCategoryDef kCategories[XMB_CAT_COUNT] = {
    [XMB_CAT_SERVER]   = { STR_CAT_SERVER,   ICON_CAT_NETWORK  },
    [XMB_CAT_RESUME]   = { STR_CAT_RESUME,   ICON_CAT_RESUME   },
    [XMB_CAT_MOVIES]   = { STR_CAT_MOVIES,   ICON_CAT_MOVIES   },
    [XMB_CAT_TVSHOWS]  = { STR_CAT_TVSHOWS,  ICON_CAT_TVSHOWS  },
    [XMB_CAT_MUSIC]    = { STR_CAT_MUSIC,    ICON_CAT_MUSIC    },
    [XMB_CAT_SETTINGS] = { STR_CAT_SETTINGS, ICON_CAT_SETTINGS },
};

static SceCtrlData g_old_pad;

static void clear_cached_poster(XmbState *xmb) {
    if (xmb->cached_poster) {
        vita2d_wait_rendering_done();
        vita2d_free_texture(xmb->cached_poster);
        xmb->cached_poster = NULL;
    }
    xmb->cached_poster_id[0] = '\0';
}

static void refresh_selected_poster(XmbState *xmb) {
    int cat = xmb->active_cat;
    if (cat == XMB_CAT_SERVER || cat == XMB_CAT_SETTINGS || xmb->item_counts[cat] <= 0) {
        clear_cached_poster(xmb);
        return;
    }

    if (xmb->selected_item[cat] < 0) xmb->selected_item[cat] = 0;
    if (xmb->selected_item[cat] >= xmb->item_counts[cat]) xmb->selected_item[cat] = xmb->item_counts[cat] - 1;

    const JellyfinItem *it = &xmb->items[cat][xmb->selected_item[cat]];
    if (strcmp(xmb->cached_poster_id, it->id) == 0) return;

    clear_cached_poster(xmb);
    snprintf(xmb->cached_poster_id, sizeof(xmb->cached_poster_id), "%s", it->id);

    if (!it->has_primary_image) return;
    xmb->cached_poster = jellyfin_fetch_poster(xmb->cfg, it, 200, 300);
}

static void schedule_poster_refresh(XmbState *xmb) {
    int cat = xmb->active_cat;
    if (cat == XMB_CAT_SERVER || cat == XMB_CAT_SETTINGS || xmb->item_counts[cat] <= 0) {
        clear_cached_poster(xmb);
        xmb->poster_debounce = 0;
        return;
    }
    const JellyfinItem *it = &xmb->items[cat][xmb->selected_item[cat]];
    if (strcmp(xmb->cached_poster_id, it->id) != 0) {
        clear_cached_poster(xmb);
        xmb->poster_debounce = 9;
    }
}

static void refresh_system_status(XmbState *xmb) {
    SceDateTime dt;
    sceRtcGetCurrentClockLocalTime(&dt);
    snprintf(xmb->clock_str, sizeof(xmb->clock_str), "%02d/%02d  %02d:%02d", dt.day, dt.month, dt.hour, dt.minute);

    int pct = scePowerGetBatteryLifePercent();
    if (pct < 0 || pct > 100) pct = 100;
    xmb->battery_pct      = pct;
    xmb->battery_charging = (scePowerIsBatteryCharging() == SCE_TRUE);
}

static void xmb_toast(XmbState *xmb, const char *msg) {
    snprintf(xmb->toast_msg, sizeof(xmb->toast_msg), "%.191s", msg);
    xmb->toast_timer = 180;
}

static void populate_static_menus(XmbState *xmb) {
    xmb->item_counts[XMB_CAT_SERVER] = 4;
    snprintf(xmb->items[XMB_CAT_SERVER][0].name, sizeof(xmb->items[0][0].name), "%s", i18n_str(STR_SRV_CONNECT));
    snprintf(xmb->items[XMB_CAT_SERVER][0].subtitle, sizeof(xmb->items[0][0].subtitle), "%.63s", xmb->cfg->server_url);
    snprintf(xmb->items[XMB_CAT_SERVER][0].overview, sizeof(xmb->items[0][0].overview), "%s", i18n_str(STR_SRV_CONNECT_OV));

    snprintf(xmb->items[XMB_CAT_SERVER][1].name, sizeof(xmb->items[0][0].name), "%s", i18n_str(STR_SRV_RECOVERY));
    snprintf(xmb->items[XMB_CAT_SERVER][1].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_SRV_RECOVERY_SUB));
    snprintf(xmb->items[XMB_CAT_SERVER][1].overview, sizeof(xmb->items[0][0].overview), "%s", i18n_str(STR_SRV_RECOVERY_OV));

    snprintf(xmb->items[XMB_CAT_SERVER][2].name, sizeof(xmb->items[0][0].name), i18n_str(STR_SRV_USER_FMT), xmb->cfg->username);
    snprintf(xmb->items[XMB_CAT_SERVER][2].subtitle, sizeof(xmb->items[0][0].subtitle), "%s",
             i18n_str(xmb->cfg->access_token[0] ? STR_SRV_TOKEN_OK : STR_SRV_TOKEN_NONE));
    snprintf(xmb->items[XMB_CAT_SERVER][2].overview, sizeof(xmb->items[0][0].overview), "%s", i18n_str(STR_SRV_CONFIG_OV));

    snprintf(xmb->items[XMB_CAT_SERVER][3].name, sizeof(xmb->items[0][0].name), "%s", i18n_str(STR_SRV_QUIT));
    snprintf(xmb->items[XMB_CAT_SERVER][3].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_SRV_QUIT_SUB));
    xmb->items[XMB_CAT_SERVER][3].overview[0] = '\0';

    xmb->item_counts[XMB_CAT_SETTINGS] = 5;
    snprintf(xmb->items[XMB_CAT_SETTINGS][0].name, sizeof(xmb->items[0][0].name), i18n_str(STR_SET_LANG_FMT), i18n_lang_display_name(i18n_get_lang()));
    snprintf(xmb->items[XMB_CAT_SETTINGS][0].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_SET_LANG_SUB));

    snprintf(xmb->items[XMB_CAT_SETTINGS][1].name, sizeof(xmb->items[0][0].name), i18n_str(STR_SET_THEME_FMT), i18n_theme_name(xmb->cfg->theme_mode));
    snprintf(xmb->items[XMB_CAT_SETTINGS][1].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_SET_THEME_SUB));

    snprintf(xmb->items[XMB_CAT_SETTINGS][2].name, sizeof(xmb->items[0][0].name), i18n_str(STR_SET_SOUNDS_FMT),
             i18n_str(xmb->cfg->enable_xmb_sounds ? STR_ON : STR_OFF));
    snprintf(xmb->items[XMB_CAT_SETTINGS][2].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_SET_SOUNDS_SUB));

    snprintf(xmb->items[XMB_CAT_SETTINGS][3].name, sizeof(xmb->items[0][0].name), i18n_str(STR_SET_DP_FMT),
             i18n_str(xmb->cfg->prefer_direct_play ? STR_YES : STR_NO));
    snprintf(xmb->items[XMB_CAT_SETTINGS][3].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_SET_DP_SUB));

    snprintf(xmb->items[XMB_CAT_SETTINGS][4].name, sizeof(xmb->items[0][0].name), i18n_str(STR_SET_BITRATE_FMT), xmb->cfg->max_video_bitrate / 1000000);
    snprintf(xmb->items[XMB_CAT_SETTINGS][4].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_SET_BITRATE_SUB));

    if (xmb->item_counts[XMB_CAT_MUSIC] == 0) {
        xmb->item_counts[XMB_CAT_MUSIC] = 1;
        memset(&xmb->items[XMB_CAT_MUSIC][0], 0, sizeof(JellyfinItem));
        snprintf(xmb->items[XMB_CAT_MUSIC][0].id, sizeof(xmb->items[0][0].id), "__PS3_VIS_DEMO__");
        snprintf(xmb->items[XMB_CAT_MUSIC][0].name, sizeof(xmb->items[0][0].name), "%s", i18n_str(STR_MUSIC_DEMO_TITLE));
        snprintf(xmb->items[XMB_CAT_MUSIC][0].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_MUSIC_DEMO_SUB));
        snprintf(xmb->items[XMB_CAT_MUSIC][0].overview, sizeof(xmb->items[0][0].overview), "%s", i18n_str(STR_MUSIC_DEMO_OV));
        xmb->items[XMB_CAT_MUSIC][0].type = JF_ITEM_AUDIO;
    } else if (strcmp(xmb->items[XMB_CAT_MUSIC][0].id, "__PS3_VIS_DEMO__") == 0) {
        snprintf(xmb->items[XMB_CAT_MUSIC][0].name, sizeof(xmb->items[0][0].name), "%s", i18n_str(STR_MUSIC_DEMO_TITLE));
        snprintf(xmb->items[XMB_CAT_MUSIC][0].subtitle, sizeof(xmb->items[0][0].subtitle), "%s", i18n_str(STR_MUSIC_DEMO_SUB));
        snprintf(xmb->items[XMB_CAT_MUSIC][0].overview, sizeof(xmb->items[0][0].overview), "%s", i18n_str(STR_MUSIC_DEMO_OV));
    }
}

void xmb_init(XmbState *xmb, VitaFinConfig *cfg, VitaFinAssets *assets) {
    memset(xmb, 0, sizeof(*xmb));
    memset(&g_old_pad, 0, sizeof(g_old_pad));
    xmb->cfg    = cfg;
    xmb->assets = assets;
    refresh_system_status(xmb);
    populate_static_menus(xmb);
}

void xmb_connect_and_sync(XmbState *xmb) {
    if (!jellyfin_ping(xmb->cfg, &xmb->jf_status)) {
        audio_play(XMB_SND_SYSTEM_NG);
        char buf[192];
        snprintf(buf, sizeof(buf), i18n_str(STR_XMB_UNREACHABLE_FMT), xmb->jf_status.last_error);
        xmb_toast(xmb, buf);
        populate_static_menus(xmb);
        return;
    }

    if (!xmb->cfg->access_token[0] || !xmb->cfg->user_id[0]) {
        if (!jellyfin_authenticate(xmb->cfg, &xmb->jf_status)) {
            audio_play(XMB_SND_SYSTEM_NG);
            xmb_toast(xmb, i18n_str(STR_XMB_AUTH_FAILED));
            populate_static_menus(xmb);
            return;
        }
    }

    xmb->item_counts[XMB_CAT_RESUME]  = jellyfin_get_resume(xmb->cfg, xmb->items[XMB_CAT_RESUME], JF_MAX_ITEMS);
    xmb->view_count                   = jellyfin_get_views(xmb->cfg, xmb->views, JF_MAX_VIEWS);
    xmb->item_counts[XMB_CAT_MOVIES]  = 0;
    xmb->item_counts[XMB_CAT_TVSHOWS] = 0;
    xmb->item_counts[XMB_CAT_MUSIC]   = 0;

    for (int i = 0; i < xmb->view_count; i++) {
        const char *ct = xmb->views[i].collection_type;
        if (strcasecmp(ct, "movies") == 0 && xmb->item_counts[XMB_CAT_MOVIES] == 0) {
            xmb->item_counts[XMB_CAT_MOVIES] = jellyfin_get_items(xmb->cfg, xmb->views[i].id, xmb->items[XMB_CAT_MOVIES], JF_MAX_ITEMS);
        } else if (strcasecmp(ct, "tvshows") == 0 && xmb->item_counts[XMB_CAT_TVSHOWS] == 0) {
            xmb->item_counts[XMB_CAT_TVSHOWS] = jellyfin_get_items(xmb->cfg, xmb->views[i].id, xmb->items[XMB_CAT_TVSHOWS], JF_MAX_ITEMS);
        } else if (strcasecmp(ct, "music") == 0 && xmb->item_counts[XMB_CAT_MUSIC] == 0) {
            xmb->item_counts[XMB_CAT_MUSIC] = jellyfin_get_items(xmb->cfg, xmb->views[i].id, xmb->items[XMB_CAT_MUSIC], JF_MAX_ITEMS);
        }
    }

    for (int c = 0; c < XMB_CAT_COUNT; c++) {
        if (xmb->selected_item[c] >= xmb->item_counts[c]) xmb->selected_item[c] = 0;
    }
    clear_cached_poster(xmb);
    populate_static_menus(xmb);
    refresh_selected_poster(xmb);
    audio_play(XMB_SND_SYSTEM_OK);

    char msg[192];
    snprintf(msg, sizeof(msg), i18n_str(STR_XMB_CONNECTED_FMT), xmb->jf_status.server_name, xmb->jf_status.server_version);
    xmb_toast(xmb, msg);
}

static void draw_battery_indicator(const XmbState *xmb, float x, float y) {
    const float bw = 30.0f;
    const float bh = 15.0f;
    uint32_t frame_col = RGBA8(230, 240, 255, 220);

    vita2d_draw_rectangle(x, y, bw, 1.5f, frame_col);
    vita2d_draw_rectangle(x, y + bh - 1.5f, bw, 1.5f, frame_col);
    vita2d_draw_rectangle(x, y, 1.5f, bh, frame_col);
    vita2d_draw_rectangle(x + bw - 1.5f, y, 1.5f, bh, frame_col);
    vita2d_draw_rectangle(x + bw, y + 4.0f, 3.0f, bh - 8.0f, frame_col);

    uint32_t fill_col;
    if (xmb->battery_charging)      fill_col = RGBA8(110, 235, 145, 235);
    else if (xmb->battery_pct <= 15) fill_col = RGBA8(255, 85, 85, 240);
    else if (xmb->battery_pct <= 35) fill_col = RGBA8(255, 195, 75, 235);
    else                             fill_col = RGBA8(235, 245, 255, 225);

    float fill_w = ((bw - 6.0f) * (float)xmb->battery_pct) * 0.01f;
    if (fill_w > 0.5f) vita2d_draw_rectangle(x + 3.0f, y + 3.0f, fill_w, bh - 6.0f, fill_col);

    vita2d_font *bfnt = xmb->assets->font_regular ? xmb->assets->font_regular : xmb->assets->font_light;
    if (bfnt) {
        char pct_buf[16];
        snprintf(pct_buf, sizeof(pct_buf), xmb->battery_charging ? "%d%%+" : "%d%%", xmb->battery_pct);
        vita2d_font_draw_text(bfnt, (int)(x + bw + 8.0f), (int)(y + 13.0f), RGBA8(235, 244, 255, 228), 15, pct_buf);
    }
}

static void handle_action(XmbState *xmb) {
    int cat = xmb->active_cat;
    int idx = xmb->selected_item[cat];

    if (cat == XMB_CAT_SERVER) {
        if (idx == 0) {
            audio_play(XMB_SND_CATEGORY_DECIDE);
            xmb_connect_and_sync(xmb);
        } else if (idx == 1) {
            audio_play(XMB_SND_CATEGORY_DECIDE);
            if (boot_run_recovery_setup(xmb->cfg, xmb->assets, &xmb->jf_status, false)) {
                xmb_connect_and_sync(xmb);
            }
            sceCtrlPeekBufferPositive(0, &g_old_pad, 1);
            populate_static_menus(xmb);
        } else if (idx == 3) {
            audio_play(XMB_SND_DECIDE);
            xmb->should_quit = true;
        }
        return;
    }

    if (cat == XMB_CAT_SETTINGS) {
        audio_play(XMB_SND_DECIDE);
        if (idx == 0) {
            VitaFinLang next = (VitaFinLang)(((int)i18n_get_lang() + 1) % LANG_COUNT);
            i18n_set_lang(next);
            snprintf(xmb->cfg->language, sizeof(xmb->cfg->language), "%s", i18n_lang_to_code(next));
        } else if (idx == 1) {
            xmb->cfg->theme_mode = (xmb->cfg->theme_mode + 1) % THEME_COUNT;
            bg_set_theme_mode(xmb->cfg->theme_mode);
        } else if (idx == 2) {
            xmb->cfg->enable_xmb_sounds = !xmb->cfg->enable_xmb_sounds;
            audio_set_enabled(xmb->cfg->enable_xmb_sounds);
        } else if (idx == 3) {
            xmb->cfg->prefer_direct_play = !xmb->cfg->prefer_direct_play;
        } else if (idx == 4) {
            int mbps = xmb->cfg->max_video_bitrate / 1000000;
            mbps = (mbps >= 8) ? 2 : (mbps + 2);
            xmb->cfg->max_video_bitrate = mbps * 1000000;
        }
        config_save(xmb->cfg);
        populate_static_menus(xmb);
        return;
    }

    if (xmb->item_counts[cat] <= 0) {
        audio_play(XMB_SND_ERROR);
        return;
    }

    const JellyfinItem *it = &xmb->items[cat][idx];
    if (it->type == JF_ITEM_AUDIO) {
        audio_play(XMB_SND_DECIDE);
        if (strcmp(it->id, "__PS3_VIS_DEMO__") == 0) {
            music_player_run(xmb->assets, it->name, it->subtitle, NULL, NULL);
        } else {
            char audio_url[512];
            jellyfin_build_audio_url(xmb->cfg, it, audio_url, sizeof(audio_url));
            music_player_run(xmb->assets, it->name, it->subtitle, audio_url, xmb->cached_poster);
        }
        sceCtrlPeekBufferPositive(0, &g_old_pad, 1);
    } else if (it->type == JF_ITEM_MOVIE || it->type == JF_ITEM_EPISODE) {
        audio_play(XMB_SND_DECIDE);
        bool dp = xmb->cfg->prefer_direct_play && jellyfin_can_direct_play(it);
        boot_run_gameboot(xmb->assets, it->name, dp);
        player_play_movie(xmb->assets, xmb->cfg, it, dp);
        sceCtrlPeekBufferPositive(0, &g_old_pad, 1);
    } else {
        audio_play(XMB_SND_CATEGORY_DECIDE);
        int n = jellyfin_get_items(xmb->cfg, it->id, xmb->items[cat], JF_MAX_ITEMS);
        if (n > 0) {
            xmb->item_counts[cat] = n;
            xmb->selected_item[cat] = 0;
            xmb->item_scroll_y = 0.0f;
            clear_cached_poster(xmb);
            refresh_selected_poster(xmb);
        } else {
            xmb_toast(xmb, i18n_str(STR_XMB_EMPTY_FOLDER));
        }
    }
}

void xmb_update_and_draw(XmbState *xmb) {
    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t pressed = pad.buttons & ~g_old_pad.buttons;
    g_old_pad = pad;

    if (pressed & SCE_CTRL_LEFT) {
        if (xmb->active_cat > 0) {
            xmb->active_cat--;
            audio_play(XMB_SND_CURSOR);
            schedule_poster_refresh(xmb);
        }
    } else if (pressed & SCE_CTRL_RIGHT) {
        if (xmb->active_cat < XMB_CAT_COUNT - 1) {
            xmb->active_cat++;
            audio_play(XMB_SND_CURSOR);
            schedule_poster_refresh(xmb);
        }
    }

    int count = xmb->item_counts[xmb->active_cat];
    if ((pressed & SCE_CTRL_UP) && count > 0) {
        if (xmb->selected_item[xmb->active_cat] > 0) {
            xmb->selected_item[xmb->active_cat]--;
            audio_play(XMB_SND_CURSOR);
            schedule_poster_refresh(xmb);
        }
    } else if ((pressed & SCE_CTRL_DOWN) && count > 0) {
        if (xmb->selected_item[xmb->active_cat] < count - 1) {
            xmb->selected_item[xmb->active_cat]++;
            audio_play(XMB_SND_CURSOR);
            schedule_poster_refresh(xmb);
        }
    } else if (pressed & SCE_CTRL_CROSS) {
        handle_action(xmb);
    } else if (pressed & SCE_CTRL_TRIANGLE) {
        audio_play(XMB_SND_OPTION);
        xmb_connect_and_sync(xmb);
    }

    if (xmb->poster_debounce > 0 && --xmb->poster_debounce == 0) {
        refresh_selected_poster(xmb);
    }

    if (++xmb->status_refresh >= 60) {
        xmb->status_refresh = 0;
        refresh_system_status(xmb);
    }

    static float pulse_t = 0.0f;
    pulse_t += 0.045f;

    float cat_err = (float)xmb->active_cat - xmb->cat_scroll_x;
    xmb->cat_scroll_x = (fabsf(cat_err) < 0.001f) ? (float)xmb->active_cat : (xmb->cat_scroll_x + cat_err * 0.20f);
    float target_y = (count > 0) ? (float)xmb->selected_item[xmb->active_cat] : 0.0f;
    float item_err = target_y - xmb->item_scroll_y;
    xmb->item_scroll_y = (fabsf(item_err) < 0.001f) ? target_y : (xmb->item_scroll_y + item_err * 0.22f);

    vita2d_start_drawing();
    vita2d_clear_screen();

    bg_update_and_draw(xmb->assets, 0.016f, 1.0f);

    bg_draw_brand_logo(xmb->assets, 26.0f, 12.0f, 28.0f, 22, 0.92f);
    vita2d_font *fnt_ui = xmb->assets->font_regular ? xmb->assets->font_regular : xmb->assets->font_light;
    if (fnt_ui) {
        vita2d_font_draw_text(fnt_ui, 152, 34, RGBA8(185, 220, 255, 210), 16,
                              xmb->jf_status.connected ? xmb->jf_status.server_name : i18n_str(STR_APP_OFFLINE));
        vita2d_font_draw_text(fnt_ui, SCREEN_W - 246, 34, RGBA8(235, 244, 255, 228), 18, xmb->clock_str);
    }
    draw_battery_indicator(xmb, (float)(SCREEN_W - 110), 20.0f);

    const float anchor_x = 185.0f;
    const float cat_y    = 112.0f;
    const float cat_step = 132.0f;

    for (int i = 0; i < XMB_CAT_COUNT; i++) {
        float cx = anchor_x + ((float)i - xmb->cat_scroll_x) * cat_step;
        if (cx < -80.0f || cx > SCREEN_W + 80.0f) continue;

        float dist = fabsf((float)i - xmb->cat_scroll_x);
        float focus = (dist < 1.0f) ? (1.0f - dist) : 0.0f;
        focus = focus * focus * (3.0f - 2.0f * focus);
        float scale = 0.54f + 0.32f * focus;
        uint8_t alpha = (uint8_t)(135.0f + 120.0f * focus);

        vita2d_texture *ico = xmb->assets->icons[kCategories[i].icon];
        if (ico) {
            float w = (float)vita2d_texture_get_width(ico) * scale;
            float h = (float)vita2d_texture_get_height(ico) * scale;
            vita2d_draw_texture_tint_scale(ico, cx - w * 0.5f, cat_y - h * 0.5f, scale, scale, RGBA8(255, 255, 255, alpha));
        }
        if (focus > 0.08f && xmb->assets->font_bold) {
            const char *clabel = i18n_str(kCategories[i].label_id);
            int tw = vita2d_font_text_width(xmb->assets->font_bold, 18, clabel);
            vita2d_font_draw_text(xmb->assets->font_bold, (int)roundf(cx - tw * 0.5f), (int)(cat_y + 56.0f),
                                  RGBA8(255, 255, 255, (uint8_t)(focus * 255.0f)), 18, clabel);
        }
    }

    const float list_x   = anchor_x;
    const float focus_y  = 256.0f;
    const float row_step = 62.0f;

    if (count == 0) {
        if (fnt_ui) {
            vita2d_font_draw_text(fnt_ui, (int)list_x - 24, (int)focus_y,
                                  RGBA8(215, 232, 250, 200), 19,
                                  i18n_str(xmb->jf_status.connected ? STR_XMB_NO_ITEMS : STR_XMB_CONNECT_FIRST));
        }
    } else {
        float pulse = 0.5f + 0.5f * sinf(pulse_t);
        vita2d_draw_rectangle(list_x - 42.0f, focus_y - 27.0f, 456.0f, 54.0f, RGBA8(255, 255, 255, (uint8_t)(24.0f + pulse * 12.0f)));
        vita2d_draw_rectangle(list_x - 42.0f, focus_y - 27.0f, 456.0f, 1.0f, RGBA8(255, 255, 255, (uint8_t)(52.0f + pulse * 30.0f)));
        vita2d_draw_rectangle(list_x - 42.0f, focus_y + 26.0f, 456.0f, 1.0f, RGBA8(255, 255, 255, (uint8_t)(38.0f + pulse * 22.0f)));

        for (int i = 0; i < count; i++) {
            float y = focus_y + ((float)i - xmb->item_scroll_y) * row_step;
            if (y < 176.0f || y > SCREEN_H - 52.0f) continue;

            float edge_a = 1.0f;
            if (y < 214.0f) edge_a = (y - 176.0f) / 38.0f;
            else if (y > SCREEN_H - 90.0f) edge_a = (SCREEN_H - 52.0f - y) / 38.0f;
            if (edge_a < 0.0f) edge_a = 0.0f;
            if (edge_a > 1.0f) edge_a = 1.0f;

            float rdist = fabsf((float)i - xmb->item_scroll_y);
            float rfocus = (rdist < 1.0f) ? (1.0f - rdist) : 0.0f;
            rfocus = rfocus * rfocus * (3.0f - 2.0f * rfocus);
            bool sel = (i == xmb->selected_item[xmb->active_cat]);
            const JellyfinItem *it = &xmb->items[xmb->active_cat][i];

            AssetIconId row_icon = ICON_FOLDER;
            if (xmb->active_cat == XMB_CAT_SERVER)        row_icon = (i == 3) ? ICON_POWER : (i == 2 ? ICON_AUTH : (i == 1 ? ICON_WRENCH : ICON_REFRESH));
            else if (xmb->active_cat == XMB_CAT_SETTINGS) row_icon = (i == 0) ? ICON_CAT_NETWORK : (i == 1 ? ICON_CAT_SETTINGS : (i == 2 ? ICON_SOUND_SETTINGS : (i == 3 ? ICON_VIDEO_SETTINGS : ICON_WRENCH)));
            else if (it->type == JF_ITEM_MOVIE || it->type == JF_ITEM_EPISODE) row_icon = ICON_CAT_MOVIES;
            else if (it->type == JF_ITEM_AUDIO || it->type == JF_ITEM_ALBUM)   row_icon = ICON_CAT_MUSIC;

            vita2d_texture *rico = xmb->assets->icons[row_icon];
            if (rico) {
                float s = 0.34f + 0.10f * rfocus;
                float rw = (float)vita2d_texture_get_width(rico) * s;
                float rh = (float)vita2d_texture_get_height(rico) * s;
                uint8_t ia = (uint8_t)((145.0f + 110.0f * rfocus) * edge_a);
                vita2d_draw_texture_tint_scale(rico, list_x - 16.0f - rw * 0.5f, y - rh * 0.5f, s, s, RGBA8(255, 255, 255, ia));
            }

            if (xmb->assets->font_regular) {
                uint8_t ta = (uint8_t)((172.0f + 83.0f * rfocus) * edge_a);
                int ry = (int)roundf(y);
                vita2d_font_draw_text(
                    sel && xmb->assets->font_bold ? xmb->assets->font_bold : xmb->assets->font_regular,
                    (int)list_x + 22, ry - 2,
                    RGBA8(255, 255, 255, ta),
                    sel ? 20 : 17, it->name
                );
                if (rfocus > 0.15f && it->subtitle[0]) {
                    uint8_t sa = (uint8_t)(215.0f * rfocus * edge_a);
                    vita2d_font_draw_text(xmb->assets->font_regular, (int)list_x + 22, ry + 18,
                                          RGBA8(195, 224, 255, sa), 15, it->subtitle);
                }
            }
        }
    }

    if (count > 0) {
        const JellyfinItem *cur = &xmb->items[xmb->active_cat][xmb->selected_item[xmb->active_cat]];
        vita2d_draw_rectangle(638, 168, 294, 316, RGBA8(4, 14, 28, 132));
        vita2d_draw_rectangle(638, 168, 294, 1, RGBA8(255, 255, 255, 28));
        vita2d_draw_rectangle(638, 483, 294, 1, RGBA8(255, 255, 255, 22));
        vita2d_draw_rectangle(638, 168, 1, 316, RGBA8(255, 255, 255, 22));
        vita2d_draw_rectangle(931, 168, 1, 316, RGBA8(255, 255, 255, 22));

        if (xmb->cached_poster) {
            float pw = (float)vita2d_texture_get_width(xmb->cached_poster);
            float ph = (float)vita2d_texture_get_height(xmb->cached_poster);
            float scale = fminf(184.0f / pw, 190.0f / ph);
            float dw = pw * scale;
            float dh = ph * scale;
            float px = 638.0f + (294.0f - dw) * 0.5f;
            float py = 180.0f + (190.0f - dh) * 0.5f;
            vita2d_draw_texture_scale(xmb->cached_poster, px, py, scale, scale);
            vita2d_draw_rectangle(px, py, dw, 1.0f, RGBA8(255, 255, 255, 42));
            vita2d_draw_rectangle(px, py + dh - 1.0f, dw, 1.0f, RGBA8(255, 255, 255, 32));
        } else {
            AssetIconId fallback = ICON_CAT_MOVIES;
            if (xmb->active_cat == XMB_CAT_SERVER)        fallback = ICON_JELLYFIN_LOGO;
            else if (xmb->active_cat == XMB_CAT_SETTINGS) fallback = ICON_CAT_SETTINGS;
            else if (xmb->active_cat == XMB_CAT_MUSIC)    fallback = ICON_CAT_MUSIC;
            else if (xmb->active_cat == XMB_CAT_TVSHOWS)  fallback = ICON_CAT_TVSHOWS;

            vita2d_texture *fico = xmb->assets->icons[fallback];
            if (fico) {
                float iw = (float)vita2d_texture_get_width(fico);
                float ih = (float)vita2d_texture_get_height(fico);
                float scale = fminf(92.0f / iw, 92.0f / ih);
                float dw = iw * scale;
                float dh = ih * scale;
                vita2d_draw_texture_tint_scale(fico, 638.0f + (294.0f - dw) * 0.5f, 222.0f + (92.0f - dh) * 0.5f,
                                               scale, scale, RGBA8(240, 248, 255, 210));
            }
        }

        if (fnt_ui && cur->overview[0]) {
            bg_draw_wrapped_text(fnt_ui, 656, 386, 258, 21, 4, RGBA8(232, 240, 252, 232), 15, cur->overview, false);
        }
    }

    vita2d_draw_rectangle(0, SCREEN_H - 42, SCREEN_W, 42, RGBA8(0, 0, 0, 138));
    vita2d_draw_rectangle(0, SCREEN_H - 42, SCREEN_W, 1, RGBA8(255, 255, 255, 24));
    int hx = 28;
    if (xmb->assets->icons[ICON_BTN_CROSS])    vita2d_draw_texture_scale(xmb->assets->icons[ICON_BTN_CROSS],    hx,       SCREEN_H - 32, 0.85f, 0.85f);
    if (xmb->assets->font_regular)             vita2d_font_draw_text(xmb->assets->font_regular, hx + 28,  SCREEN_H - 15, RGBA8(242, 246, 255, 240), 16, i18n_str(STR_HINT_SELECT));
    if (xmb->assets->icons[ICON_BTN_TRIANGLE]) vita2d_draw_texture_scale(xmb->assets->icons[ICON_BTN_TRIANGLE], hx + 165, SCREEN_H - 32, 0.85f, 0.85f);
    if (xmb->assets->font_regular)             vita2d_font_draw_text(xmb->assets->font_regular, hx + 193, SCREEN_H - 15, RGBA8(242, 246, 255, 240), 16, i18n_str(STR_HINT_REFRESH));

    if (xmb->toast_timer > 0) {
        xmb->toast_timer--;
        vita2d_draw_rectangle(SCREEN_W - 430, SCREEN_H - 86, 405, 36, RGBA8(10, 28, 64, 225));
        if (xmb->assets->font_regular) {
            vita2d_font_draw_text(xmb->assets->font_regular, SCREEN_W - 416, SCREEN_H - 63, RGBA8(255, 255, 255, 255), 15, xmb->toast_msg);
        }
    }

    vita2d_end_drawing();
    vita2d_swap_buffers();
}

void xmb_shutdown(XmbState *xmb) {
    clear_cached_poster(xmb);
}
