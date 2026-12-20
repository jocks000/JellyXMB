#include "xmb.h"
#include "audio.h"
#include "bg.h"
#include "boot.h"
#include "i18n.h"
#include "music_player.h"
#include "player.h"

#include <math.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/threadmgr.h>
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
    [XMB_CAT_SERVER]    = { STR_CAT_SERVER,   ICON_CAT_NETWORK  },
    [XMB_CAT_DASHBOARD] = { STR_CAT_SERVER,   ICON_WRENCH       },
    [XMB_CAT_RESUME]    = { STR_CAT_RESUME,   ICON_CAT_RESUME   },
    [XMB_CAT_MOVIES]    = { STR_CAT_MOVIES,   ICON_CAT_MOVIES   },
    [XMB_CAT_TVSHOWS]   = { STR_CAT_TVSHOWS,  ICON_CAT_TVSHOWS  },
    [XMB_CAT_MUSIC]     = { STR_CAT_MUSIC,    ICON_CAT_MUSIC    },
    [XMB_CAT_SETTINGS]  = { STR_CAT_SETTINGS, ICON_CAT_SETTINGS },
};

static SceCtrlData g_old_pad;

static const char *dashboard_cat_label(void) {
    JellyXMBLang l = i18n_get_lang();
    if (l == LANG_FR) return "Dashboard";
    if (l == LANG_PT) return "Painel";
    if (l == LANG_ES) return "Panel";
    return "Dashboard";
}

static vita2d_texture *poster_cache_find(XmbState *xmb, const char *item_id) {
    if (!item_id || !item_id[0]) return NULL;
    for (int i = 0; i < XMB_POSTER_CACHE_SLOTS; i++) {
        if (xmb->poster_cache[i].tex && strcmp(xmb->poster_cache[i].item_id, item_id) == 0) {
            xmb->poster_cache[i].last_used = ++xmb->poster_tick;
            return xmb->poster_cache[i].tex;
        }
    }
    return NULL;
}

static vita2d_texture *poster_cache_put(XmbState *xmb, const char *item_id, vita2d_texture *tex) {
    if (!tex || !item_id || !item_id[0]) return NULL;
    int slot = -1;
    uint32_t oldest = 0xFFFFFFFFu;
    for (int i = 0; i < XMB_POSTER_CACHE_SLOTS; i++) {
        if (!xmb->poster_cache[i].tex) { slot = i; break; }
        if (strcmp(xmb->poster_cache[i].item_id, item_id) == 0) { slot = i; break; }
        if (xmb->poster_cache[i].last_used < oldest) {
            oldest = xmb->poster_cache[i].last_used;
            slot = i;
        }
    }
    if (slot < 0) slot = 0;
    if (xmb->poster_cache[slot].tex) {
        if (xmb->active_poster == xmb->poster_cache[slot].tex) xmb->active_poster = NULL;
        vita2d_wait_rendering_done();
        vita2d_free_texture(xmb->poster_cache[slot].tex);
        xmb->poster_cache[slot].tex = NULL;
    }
    snprintf(xmb->poster_cache[slot].item_id, sizeof(xmb->poster_cache[slot].item_id), "%.39s", item_id);
    xmb->poster_cache[slot].tex = tex;
    xmb->poster_cache[slot].last_used = ++xmb->poster_tick;
    return tex;
}

static void poster_cache_clear_all(XmbState *xmb) {
    vita2d_wait_rendering_done();
    for (int i = 0; i < XMB_POSTER_CACHE_SLOTS; i++) {
        if (xmb->poster_cache[i].tex) {
            vita2d_free_texture(xmb->poster_cache[i].tex);
            xmb->poster_cache[i].tex = NULL;
        }
        xmb->poster_cache[i].item_id[0] = '\0';
        xmb->poster_cache[i].last_used = 0;
    }
    xmb->active_poster = NULL;
    xmb->active_poster_id[0] = '\0';
    xmb->poster_alpha = 0.0f;
}

static int poster_worker_thread(SceSize args, void *argp) {
    (void)args;
    XmbState *xmb = *(XmbState **)argp;
    uint32_t handled_gen = 0;

    while (!xmb->poster_stop) {
        if (xmb->poster_paused) {
            sceKernelDelayThread(40000);
            continue;
        }
        uint32_t cur_gen = xmb->req_gen;
        if (cur_gen == handled_gen || cur_gen == 0) {
            sceKernelDelayThread(25000);
            continue;
        }

        sceKernelDelayThread(180000);
        if (xmb->poster_stop || xmb->poster_paused) continue;
        if (xmb->req_gen != cur_gen) continue;

        char item_id[40], img_id[40], img_tag[40];
        if (xmb->poster_mtx >= 0) sceKernelLockMutex(xmb->poster_mtx, 1, NULL);
        cur_gen = xmb->req_gen;
        snprintf(item_id, sizeof(item_id), "%.39s", xmb->req_item_id);
        snprintf(img_id, sizeof(img_id), "%.39s", xmb->req_img_id);
        snprintf(img_tag, sizeof(img_tag), "%.39s", xmb->req_img_tag);
        if (xmb->poster_mtx >= 0) sceKernelUnlockMutex(xmb->poster_mtx, 1);

        handled_gen = cur_gen;
        if (!img_id[0]) continue;

        size_t raw_sz = 0;
        uint8_t *raw = jellyfin_fetch_poster_raw(xmb->cfg, img_id, img_tag, 200, 300, &raw_sz);
        if (!raw) continue;
        if (xmb->poster_stop || xmb->req_gen != cur_gen) {
            free(raw);
            continue;
        }

        int w = 0, h = 0;
        unsigned char *rgba = assets_decode_image_rgba(raw, raw_sz, &w, &h);
        free(raw);
        if (!rgba) continue;

        if (xmb->poster_mtx >= 0) sceKernelLockMutex(xmb->poster_mtx, 1, NULL);
        if (xmb->ready_rgba) {
            assets_free_rgba(xmb->ready_rgba);
            xmb->ready_rgba = NULL;
        }
        if (!xmb->poster_stop && xmb->req_gen == cur_gen) {
            snprintf(xmb->ready_item_id, sizeof(xmb->ready_item_id), "%.39s", item_id);
            xmb->ready_rgba = rgba;
            xmb->ready_w = w;
            xmb->ready_h = h;
            xmb->ready_gen = cur_gen;
        } else {
            assets_free_rgba(rgba);
        }
        if (xmb->poster_mtx >= 0) sceKernelUnlockMutex(xmb->poster_mtx, 1);
    }
    return 0;
}

static void request_selected_poster_async(XmbState *xmb) {
    int cat = xmb->active_cat;
    if (cat == XMB_CAT_SERVER || cat == XMB_CAT_DASHBOARD || cat == XMB_CAT_SETTINGS || xmb->item_counts[cat] <= 0) {
        xmb->active_poster = NULL;
        xmb->active_poster_id[0] = '\0';
        xmb->poster_alpha = 0.0f;
        if (xmb->poster_mtx >= 0) sceKernelLockMutex(xmb->poster_mtx, 1, NULL);
        xmb->req_img_id[0] = '\0';
        xmb->req_gen++;
        if (xmb->poster_mtx >= 0) sceKernelUnlockMutex(xmb->poster_mtx, 1);
        return;
    }

    if (xmb->selected_item[cat] < 0) xmb->selected_item[cat] = 0;
    if (xmb->selected_item[cat] >= xmb->item_counts[cat]) xmb->selected_item[cat] = xmb->item_counts[cat] - 1;

    const JellyfinItem *it = &xmb->items[cat][xmb->selected_item[cat]];
    if (strcmp(xmb->active_poster_id, it->id) == 0 && xmb->active_poster != NULL) return;

    snprintf(xmb->active_poster_id, sizeof(xmb->active_poster_id), "%.39s", it->id);
    vita2d_texture *hit = poster_cache_find(xmb, it->id);
    if (hit) {
        xmb->active_poster = hit;
        xmb->poster_alpha = 1.0f;
        return;
    }

    xmb->active_poster = NULL;
    xmb->poster_alpha = 0.0f;

    if (!it->has_primary_image || !it->image_item_id[0]) {
        if (xmb->poster_mtx >= 0) sceKernelLockMutex(xmb->poster_mtx, 1, NULL);
        xmb->req_img_id[0] = '\0';
        xmb->req_gen++;
        if (xmb->poster_mtx >= 0) sceKernelUnlockMutex(xmb->poster_mtx, 1);
        return;
    }

    if (xmb->poster_mtx >= 0) sceKernelLockMutex(xmb->poster_mtx, 1, NULL);
    snprintf(xmb->req_item_id, sizeof(xmb->req_item_id), "%.39s", it->id);
    snprintf(xmb->req_img_id, sizeof(xmb->req_img_id), "%.39s", it->image_item_id);
    snprintf(xmb->req_img_tag, sizeof(xmb->req_img_tag), "%.39s", it->primary_image_tag);
    xmb->req_gen++;
    if (xmb->poster_mtx >= 0) sceKernelUnlockMutex(xmb->poster_mtx, 1);
}

static void pump_ready_poster(XmbState *xmb) {
    if (!xmb->ready_rgba) return;
    unsigned char *rgba = NULL;
    int w = 0, h = 0;
    char id[40] = "";
    if (xmb->poster_mtx >= 0) sceKernelLockMutex(xmb->poster_mtx, 1, NULL);
    if (xmb->ready_rgba) {
        rgba = xmb->ready_rgba;
        w = xmb->ready_w;
        h = xmb->ready_h;
        snprintf(id, sizeof(id), "%.39s", xmb->ready_item_id);
        xmb->ready_rgba = NULL;
    }
    if (xmb->poster_mtx >= 0) sceKernelUnlockMutex(xmb->poster_mtx, 1);
    if (!rgba) return;

    vita2d_texture *tex = assets_texture_from_rgba(rgba, w, h);
    assets_free_rgba(rgba);
    if (!tex) return;

    poster_cache_put(xmb, id, tex);
    if (strcmp(xmb->active_poster_id, id) == 0) {
        xmb->active_poster = tex;
        xmb->poster_alpha = 0.0f;
    }
}

static void read_vitavpn_status(char *out, size_t out_sz) {
    snprintf(out, out_sz, "VitaVPN: OFF");
    FILE *f = fopen("ux0:data/VitaVPN/config.ini", "r");
    if (!f) return;
    int enabled = 0, mode = 0;
    char prof[48] = "", self_ip[32] = "", line[160];
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        if (strcmp(line, "enabled") == 0) enabled = atoi(eq + 1);
        else if (strcmp(line, "mode") == 0) mode = atoi(eq + 1);
        else if (strcmp(line, "profile_name") == 0) snprintf(prof, sizeof(prof), "%.47s", eq + 1);
        else if (strcmp(line, "ts_self_ip") == 0) snprintf(self_ip, sizeof(self_ip), "%.31s", eq + 1);
    }
    fclose(f);
    if (!enabled) {
        snprintf(out, out_sz, "OFF (%s)", prof[0] ? prof : "VitaVPN");
        return;
    }
    char tun[64] = "";
    FILE *tf = fopen("ux0:data/VitaVPN/last_tunnel.txt", "r");
    if (tf) {
        if (fgets(tun, sizeof(tun), tf)) {
            size_t l = strlen(tun);
            while (l > 0 && (tun[l - 1] == '\n' || tun[l - 1] == '\r')) tun[--l] = '\0';
        }
        fclose(tf);
    }
    if (mode == 3 && self_ip[0]) {
        snprintf(out, out_sz, "ON | %s (%s) %s", prof[0] ? prof : "Tailscale", self_ip, tun);
    } else {
        snprintf(out, out_sz, "ON | %s (mode %d) %s", prof[0] ? prof : "VPN", mode, tun);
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
    snprintf(xmb->battery_str, sizeof(xmb->battery_str), xmb->battery_charging ? "%d%%+" : "%d%%", pct);
}

static void xmb_toast(XmbState *xmb, const char *msg) {
    snprintf(xmb->toast_msg, sizeof(xmb->toast_msg), "%.191s", msg);
    xmb->toast_timer = 180;
}

static void populate_dashboard_menu(XmbState *xmb) {
    read_vitavpn_status(xmb->dash_vpn, sizeof(xmb->dash_vpn));
    bool fr = (i18n_get_lang() == LANG_FR);
    int cached_cnt = 0;
    for (int i = 0; i < XMB_POSTER_CACHE_SLOTS; i++) {
        if (xmb->poster_cache[i].tex) cached_cnt++;
    }

    xmb->item_counts[XMB_CAT_DASHBOARD] = 5;
    memset(xmb->items[XMB_CAT_DASHBOARD], 0, sizeof(JellyfinItem) * 5);

    snprintf(xmb->items[XMB_CAT_DASHBOARD][0].name, sizeof(xmb->items[0][0].name),
        fr ? "Etat serveur : %.48s" : "Server Status: %.48s",
        xmb->jf_status.connected ? xmb->jf_status.server_name : i18n_str(STR_APP_OFFLINE));
    snprintf(xmb->items[XMB_CAT_DASHBOARD][0].subtitle, sizeof(xmb->items[0][0].subtitle),
        "Jellyfin v%s | %dF / %dS / %dM",
        xmb->jf_status.server_version[0] ? xmb->jf_status.server_version : "-",
        xmb->item_counts[XMB_CAT_MOVIES], xmb->item_counts[XMB_CAT_TVSHOWS], xmb->item_counts[XMB_CAT_MUSIC]);
    snprintf(xmb->items[XMB_CAT_DASHBOARD][0].overview, sizeof(xmb->items[0][0].overview),
        "%s | OS: %s %s | URL: %.90s",
        xmb->jf_status.connected ? "ONLINE" : "OFFLINE",
        xmb->dash_os[0] ? xmb->dash_os : "-",
        xmb->dash_arch[0] ? xmb->dash_arch : "",
        xmb->cfg->server_url);

    snprintf(xmb->items[XMB_CAT_DASHBOARD][1].name, sizeof(xmb->items[0][0].name),
        fr ? "Sessions actives (%d)" : "Active Sessions (%d)", xmb->dash_session_cnt);
    snprintf(xmb->items[XMB_CAT_DASHBOARD][1].subtitle, sizeof(xmb->items[0][0].subtitle),
        "%.63s", xmb->dash_sessions[0] ? xmb->dash_sessions : (fr ? "Appuyez sur X pour actualiser" : "Press X to refresh"));
    snprintf(xmb->items[XMB_CAT_DASHBOARD][1].overview, sizeof(xmb->items[0][0].overview),
        "%.230s", xmb->dash_sessions[0] ? xmb->dash_sessions : (fr ? "Affiche les appareils et flux actifs sur votre serveur Jellyfin." : "Shows active clients and streams on your Jellyfin server."));

    snprintf(xmb->items[XMB_CAT_DASHBOARD][2].name, sizeof(xmb->items[0][0].name),
        "%s", fr ? "Scanner toutes les bibliotheques" : "Scan All Libraries");
    snprintf(xmb->items[XMB_CAT_DASHBOARD][2].subtitle, sizeof(xmb->items[0][0].subtitle),
        "%s", fr ? "Lance POST /Library/Refresh sur Jellyfin" : "Triggers POST /Library/Refresh on Jellyfin");
    snprintf(xmb->items[XMB_CAT_DASHBOARD][2].overview, sizeof(xmb->items[0][0].overview),
        "%s", fr ? "Force Jellyfin a detecter les nouveaux films, series et musiques sur le serveur." : "Triggers a full library scan on your Jellyfin server.");

    snprintf(xmb->items[XMB_CAT_DASHBOARD][3].name, sizeof(xmb->items[0][0].name),
        "%s", fr ? "Tunnel VitaVPN (Tailscale / WireGuard)" : "VitaVPN Tunnel Status");
    snprintf(xmb->items[XMB_CAT_DASHBOARD][3].subtitle, sizeof(xmb->items[0][0].subtitle),
        "%.63s", xmb->dash_vpn);
    snprintf(xmb->items[XMB_CAT_DASHBOARD][3].overview, sizeof(xmb->items[0][0].overview),
        "%.230s", xmb->dash_vpn);

    snprintf(xmb->items[XMB_CAT_DASHBOARD][4].name, sizeof(xmb->items[0][0].name),
        fr ? "Vider le cache jaquettes (%d/%d)" : "Clear Poster Cache (%d/%d)", cached_cnt, XMB_POSTER_CACHE_SLOTS);
    snprintf(xmb->items[XMB_CAT_DASHBOARD][4].subtitle, sizeof(xmb->items[0][0].subtitle),
        "%s", fr ? "Libere les jaquettes en VRAM et recharge en tache de fond" : "Frees cached VRAM posters (async background loader)");
    snprintf(xmb->items[XMB_CAT_DASHBOARD][4].overview, sizeof(xmb->items[0][0].overview),
        "%s", fr ? "Les jaquettes sont chargees en arriere-plan sans jamais bloquer le XMB a 60 FPS." : "Posters are fetched asynchronously in the background with zero UI freeze.");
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

    populate_dashboard_menu(xmb);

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

void xmb_init(XmbState *xmb, JellyXMBConfig *cfg, JellyXMBAssets *assets) {
    memset(xmb, 0, sizeof(*xmb));
    memset(&g_old_pad, 0, sizeof(g_old_pad));
    xmb->cfg         = cfg;
    xmb->assets      = assets;
    xmb->poster_thid = -1;
    xmb->poster_mtx  = sceKernelCreateMutex("vf_poster_mtx", 0, 0, NULL);
    refresh_system_status(xmb);
    populate_static_menus(xmb);

    XmbState *self = xmb;
    xmb->poster_thid = sceKernelCreateThread("vf_poster", poster_worker_thread, 0x10000108, 0x20000, 0, 0, NULL);
    if (xmb->poster_thid >= 0) {
        sceKernelStartThread(xmb->poster_thid, sizeof(self), &self);
    }
}

static void refresh_dashboard_live(XmbState *xmb) {
    if (!xmb->jf_status.connected) return;
    jellyfin_dashboard_get_system_info(xmb->cfg, xmb->dash_os, sizeof(xmb->dash_os), xmb->dash_arch, sizeof(xmb->dash_arch));
    xmb->dash_session_cnt = jellyfin_dashboard_get_sessions(xmb->cfg, xmb->dash_sessions, sizeof(xmb->dash_sessions));
    populate_dashboard_menu(xmb);
}

void xmb_connect_and_sync(XmbState *xmb) {
    xmb->poster_paused = 1;
    if (!jellyfin_ping(xmb->cfg, &xmb->jf_status)) {
        xmb->poster_paused = 0;
        audio_play(XMB_SND_SYSTEM_NG);
        char buf[192];
        snprintf(buf, sizeof(buf), i18n_str(STR_XMB_UNREACHABLE_FMT), xmb->jf_status.last_error);
        xmb_toast(xmb, buf);
        populate_static_menus(xmb);
        return;
    }

    if (!xmb->cfg->access_token[0] || !xmb->cfg->user_id[0]) {
        if (!jellyfin_authenticate(xmb->cfg, &xmb->jf_status)) {
            xmb->poster_paused = 0;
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

    refresh_dashboard_live(xmb);

    for (int c = 0; c < XMB_CAT_COUNT; c++) {
        if (xmb->selected_item[c] >= xmb->item_counts[c]) xmb->selected_item[c] = 0;
    }
    populate_static_menus(xmb);
    xmb->poster_paused = 0;
    request_selected_poster_async(xmb);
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
        vita2d_font_draw_text(bfnt, (int)(x + bw + 8.0f), (int)(y + 13.0f), RGBA8(235, 244, 255, 228), 15, xmb->battery_str);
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
            xmb->poster_paused = 1;
            if (boot_run_recovery_setup(xmb->cfg, xmb->assets, &xmb->jf_status, false)) {
                xmb_connect_and_sync(xmb);
            }
            xmb->poster_paused = 0;
            sceCtrlPeekBufferPositive(0, &g_old_pad, 1);
            populate_static_menus(xmb);
        } else if (idx == 3) {
            audio_play(XMB_SND_DECIDE);
            xmb->should_quit = true;
        }
        return;
    }

    if (cat == XMB_CAT_DASHBOARD) {
        bool fr = (i18n_get_lang() == LANG_FR);
        audio_play(XMB_SND_DECIDE);
        if (idx == 0 || idx == 1) {
            xmb->poster_paused = 1;
            refresh_dashboard_live(xmb);
            xmb->poster_paused = 0;
            xmb_toast(xmb, fr ? "Dashboard actualise !" : "Dashboard refreshed!");
        } else if (idx == 2) {
            xmb->poster_paused = 1;
            bool ok = jellyfin_dashboard_scan_libraries(xmb->cfg);
            xmb->poster_paused = 0;
            audio_play(ok ? XMB_SND_SYSTEM_OK : XMB_SND_SYSTEM_NG);
            xmb_toast(xmb, ok
                ? (fr ? "Scan des bibliotheques lance sur Jellyfin !" : "Library scan triggered on Jellyfin!")
                : (fr ? "Echec scan (droits admin requis)" : "Scan failed (admin rights required)"));
        } else if (idx == 3) {
            populate_dashboard_menu(xmb);
            xmb_toast(xmb, xmb->dash_vpn);
        } else if (idx == 4) {
            poster_cache_clear_all(xmb);
            populate_dashboard_menu(xmb);
            xmb_toast(xmb, fr ? "Cache jaquettes vide !" : "Poster cache cleared!");
        }
        return;
    }

    if (cat == XMB_CAT_SETTINGS) {
        audio_play(XMB_SND_DECIDE);
        if (idx == 0) {
            JellyXMBLang next = (JellyXMBLang)(((int)i18n_get_lang() + 1) % LANG_COUNT);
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
        xmb->poster_paused = 1;
        if (strcmp(it->id, "__PS3_VIS_DEMO__") == 0) {
            music_player_run(xmb->assets, it->name, it->subtitle, NULL, NULL);
        } else {
            char audio_url[512];
            jellyfin_build_audio_url(xmb->cfg, it, audio_url, sizeof(audio_url));
            music_player_run(xmb->assets, it->name, it->subtitle, audio_url, xmb->active_poster);
        }
        xmb->poster_paused = 0;
        sceCtrlPeekBufferPositive(0, &g_old_pad, 1);
    } else if (it->type == JF_ITEM_MOVIE || it->type == JF_ITEM_EPISODE) {
        audio_play(XMB_SND_DECIDE);
        xmb->poster_paused = 1;
        bool dp = xmb->cfg->prefer_direct_play && jellyfin_can_direct_play(it);
        boot_run_gameboot(xmb->assets, it->name, dp);
        player_play_movie(xmb->assets, xmb->cfg, it, dp);
        xmb->poster_paused = 0;
        sceCtrlPeekBufferPositive(0, &g_old_pad, 1);
    } else {
        audio_play(XMB_SND_CATEGORY_DECIDE);
        xmb->poster_paused = 1;
        int n = jellyfin_get_items(xmb->cfg, it->id, xmb->items[cat], JF_MAX_ITEMS);
        xmb->poster_paused = 0;
        if (n > 0) {
            xmb->item_counts[cat] = n;
            xmb->selected_item[cat] = 0;
            xmb->item_scroll_y = 0.0f;
            request_selected_poster_async(xmb);
        } else {
            xmb_toast(xmb, i18n_str(STR_XMB_EMPTY_FOLDER));
        }
    }
}

void xmb_update_and_draw(XmbState *xmb) {
    pump_ready_poster(xmb);

    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t pressed = pad.buttons & ~g_old_pad.buttons;
    g_old_pad = pad;

    if (pressed & SCE_CTRL_LEFT) {
        if (xmb->active_cat > 0) {
            xmb->active_cat--;
            audio_play(XMB_SND_CURSOR);
            if (xmb->active_cat == XMB_CAT_DASHBOARD) populate_dashboard_menu(xmb);
            request_selected_poster_async(xmb);
        }
    } else if (pressed & SCE_CTRL_RIGHT) {
        if (xmb->active_cat < XMB_CAT_COUNT - 1) {
            xmb->active_cat++;
            audio_play(XMB_SND_CURSOR);
            if (xmb->active_cat == XMB_CAT_DASHBOARD) populate_dashboard_menu(xmb);
            request_selected_poster_async(xmb);
        }
    }

    int count = xmb->item_counts[xmb->active_cat];
    if ((pressed & SCE_CTRL_UP) && count > 0) {
        if (xmb->selected_item[xmb->active_cat] > 0) {
            xmb->selected_item[xmb->active_cat]--;
            audio_play(XMB_SND_CURSOR);
            request_selected_poster_async(xmb);
        }
    } else if ((pressed & SCE_CTRL_DOWN) && count > 0) {
        if (xmb->selected_item[xmb->active_cat] < count - 1) {
            xmb->selected_item[xmb->active_cat]++;
            audio_play(XMB_SND_CURSOR);
            request_selected_poster_async(xmb);
        }
    } else if (pressed & SCE_CTRL_CROSS) {
        handle_action(xmb);
    } else if (pressed & SCE_CTRL_TRIANGLE) {
        audio_play(XMB_SND_OPTION);
        xmb_connect_and_sync(xmb);
    }

    if (xmb->active_poster && xmb->poster_alpha < 1.0f) {
        xmb->poster_alpha += 0.14f;
        if (xmb->poster_alpha > 1.0f) xmb->poster_alpha = 1.0f;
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
        vita2d_font_draw_text(fnt_ui, 178, 34, RGBA8(185, 220, 255, 210), 16,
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
            const char *clabel = (i == XMB_CAT_DASHBOARD) ? dashboard_cat_label() : i18n_str(kCategories[i].label_id);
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

        int i_start = (int)floorf(xmb->item_scroll_y) - 3;
        int i_end   = (int)ceilf(xmb->item_scroll_y) + 5;
        if (i_start < 0) i_start = 0;
        if (i_end >= count) i_end = count - 1;
        for (int i = i_start; i <= i_end; i++) {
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
            else if (xmb->active_cat == XMB_CAT_DASHBOARD) row_icon = (i == 0) ? ICON_JELLYFIN_LOGO : (i == 1 ? ICON_AUTH : (i == 2 ? ICON_REFRESH : (i == 3 ? ICON_CAT_NETWORK : ICON_WRENCH)));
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

        if (xmb->active_poster) {
            float pw = (float)vita2d_texture_get_width(xmb->active_poster);
            float ph = (float)vita2d_texture_get_height(xmb->active_poster);
            float scale = fminf(184.0f / pw, 190.0f / ph);
            float dw = pw * scale;
            float dh = ph * scale;
            float px = 638.0f + (294.0f - dw) * 0.5f;
            float py = 180.0f + (190.0f - dh) * 0.5f;
            uint8_t pa = (uint8_t)(xmb->poster_alpha * 255.0f);
            vita2d_draw_texture_tint_scale(xmb->active_poster, px, py, scale, scale, RGBA8(255, 255, 255, pa));
            vita2d_draw_rectangle(px, py, dw, 1.0f, RGBA8(255, 255, 255, (uint8_t)(42.0f * xmb->poster_alpha)));
            vita2d_draw_rectangle(px, py + dh - 1.0f, dw, 1.0f, RGBA8(255, 255, 255, (uint8_t)(32.0f * xmb->poster_alpha)));
        } else {
            AssetIconId fallback = ICON_CAT_MOVIES;
            if (xmb->active_cat == XMB_CAT_SERVER)         fallback = ICON_JELLYFIN_LOGO;
            else if (xmb->active_cat == XMB_CAT_DASHBOARD) fallback = ICON_WRENCH;
            else if (xmb->active_cat == XMB_CAT_SETTINGS)  fallback = ICON_CAT_SETTINGS;
            else if (xmb->active_cat == XMB_CAT_MUSIC)     fallback = ICON_CAT_MUSIC;
            else if (xmb->active_cat == XMB_CAT_TVSHOWS)   fallback = ICON_CAT_TVSHOWS;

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
    xmb->poster_stop = 1;
    if (xmb->poster_thid >= 0) {
        SceUInt tmo = 1000000;
        sceKernelWaitThreadEnd(xmb->poster_thid, NULL, &tmo);
        sceKernelDeleteThread(xmb->poster_thid);
        xmb->poster_thid = -1;
    }
    if (xmb->ready_rgba) {
        assets_free_rgba(xmb->ready_rgba);
        xmb->ready_rgba = NULL;
    }
    if (xmb->poster_mtx >= 0) {
        sceKernelDeleteMutex(xmb->poster_mtx);
        xmb->poster_mtx = -1;
    }
    poster_cache_clear_all(xmb);
}
