#include "jellyfin.h"
#include "assets.h"
#include "cJSON.h"

#include <curl/curl.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NET_MEMORY_SIZE (1 * 1024 * 1024)
#define MAX_HTTP_BUF    (2 * 1024 * 1024)

static void *g_net_mem   = NULL;
static CURL *g_curl      = NULL;
static bool  g_net_ready = false;

typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
} MemBuf;

static size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t add = size * nmemb;
    MemBuf *mb = (MemBuf *)userdata;
    if (mb->size + add + 1 > mb->cap) {
        size_t new_cap = (mb->cap == 0) ? 8192 : mb->cap * 2;
        while (new_cap < mb->size + add + 1) new_cap *= 2;
        if (new_cap > MAX_HTTP_BUF) return 0;
        uint8_t *tmp = (uint8_t *)realloc(mb->data, new_cap);
        if (!tmp) return 0;
        mb->data = tmp;
        mb->cap  = new_cap;
    }
    memcpy(mb->data + mb->size, ptr, add);
    mb->size += add;
    mb->data[mb->size] = '\0';
    return add;
}

bool jellyfin_net_init(void) {
    if (g_net_ready) return true;

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);

    g_net_mem = malloc(NET_MEMORY_SIZE);
    if (!g_net_mem) return false;

    SceNetInitParam param;
    param.memory = g_net_mem;
    param.size   = NET_MEMORY_SIZE;
    param.flags  = 0;
    sceNetInit(&param);
    sceNetCtlInit();

    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_curl = curl_easy_init();
    g_net_ready = true;
    return true;
}

void jellyfin_net_shutdown(void) {
    if (!g_net_ready) return;
    if (g_curl) {
        curl_easy_cleanup(g_curl);
        g_curl = NULL;
    }
    curl_global_cleanup();
    sceNetCtlTerm();
    sceNetTerm();
    free(g_net_mem);
    g_net_mem = NULL;
    g_net_ready = false;
}

static void build_auth_header(const VitaFinConfig *cfg, char *dst, size_t dst_sz) {
    if (cfg->access_token[0]) {
        snprintf(dst, dst_sz,
            "X-Emby-Authorization: MediaBrowser Client=\"VitaFin\", Device=\"PS Vita\", "
            "DeviceId=\"%s\", Version=\"0.1.0\", Token=\"%s\"",
            cfg->device_id, cfg->access_token);
    } else {
        snprintf(dst, dst_sz,
            "X-Emby-Authorization: MediaBrowser Client=\"VitaFin\", Device=\"PS Vita\", "
            "DeviceId=\"%s\", Version=\"0.1.0\"",
            cfg->device_id);
    }
}

static void apply_vitavpn_proxy(CURL *curl, const char *url) {
    FILE *f = fopen("ux0:data/VitaVPN/config.ini", "r");
    if (!f) return;
    int enabled = 0, mode = 0, bypass_lan = 1, port = 0;
    char ip[48] = {0}, user[64] = {0}, pass[64] = {0}, line[192];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (strcmp(k, "enabled") == 0) enabled = atoi(v);
        else if (strcmp(k, "mode") == 0) mode = atoi(v);
        else if (strcmp(k, "bypass_lan") == 0) bypass_lan = atoi(v);
        else if (strcmp(k, "server_ip") == 0) snprintf(ip, sizeof(ip), "%s", v);
        else if (strcmp(k, "server_port") == 0) port = atoi(v);
        else if (strcmp(k, "username") == 0) snprintf(user, sizeof(user), "%s", v);
        else if (strcmp(k, "password") == 0) snprintf(pass, sizeof(pass), "%s", v);
    }
    fclose(f);
    if (!enabled || !ip[0] || port <= 0) return;
    if (bypass_lan && url) {
        const char *h = strstr(url, "://");
        h = h ? (h + 3) : url;
        if (strncmp(h, "192.168.", 8) == 0 || strncmp(h, "10.", 3) == 0 ||
            strncmp(h, "127.", 4) == 0 || strncmp(h, "localhost", 9) == 0) {
            return;
        }
    }
    char proxy_url[96];
    snprintf(proxy_url, sizeof(proxy_url), "%s://%s:%d", (mode == 1) ? "http" : "socks5h", ip, port);
    curl_easy_setopt(curl, CURLOPT_PROXY, proxy_url);
    if (user[0]) {
        char up[144];
        snprintf(up, sizeof(up), "%s:%s", user, pass);
        curl_easy_setopt(curl, CURLOPT_PROXYUSERPWD, up);
    }
}

static long http_request(const VitaFinConfig *cfg, const char *path, const char *post_body, MemBuf *out, char *err_buf, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    if (!g_curl) g_curl = curl_easy_init();
    if (!g_curl) return -1;

    curl_easy_reset(g_curl);

    char url[512];
    size_t base_len = strlen(cfg->server_url);
    while (base_len > 0 && cfg->server_url[base_len - 1] == '/') base_len--;
    snprintf(url, sizeof(url), "%.*s%s", (int)base_len, cfg->server_url, path);

    struct curl_slist *headers = NULL;
    char auth_hdr[384];
    build_auth_header(cfg, auth_hdr, sizeof(auth_hdr));
    headers = curl_slist_append(headers, auth_hdr);
    headers = curl_slist_append(headers, "Accept: application/json");
    if (cfg->access_token[0]) {
        char tok_hdr[128];
        snprintf(tok_hdr, sizeof(tok_hdr), "X-Emby-Token: %s", cfg->access_token);
        headers = curl_slist_append(headers, tok_hdr);
    }
    if (post_body) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        curl_easy_setopt(g_curl, CURLOPT_POSTFIELDS, post_body);
    }

    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 12L);
    curl_easy_setopt(g_curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYHOST, 0L);
    apply_vitavpn_proxy(g_curl, url);

    CURLcode res = curl_easy_perform(g_curl);
    long http_code = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &http_code);
    } else if (err_buf && err_sz > 0) {
        snprintf(err_buf, err_sz, "%s", curl_easy_strerror(res));
    }

    curl_slist_free_all(headers);
    return (res == CURLE_OK) ? http_code : -1;
}

bool jellyfin_ping(const VitaFinConfig *cfg, JellyfinStatus *status) {
    memset(status, 0, sizeof(*status));
    MemBuf mb;
    long code = http_request(cfg, "/System/Info/Public", NULL, &mb, status->last_error, sizeof(status->last_error));
    if (code != 200 || !mb.data) {
        if (!status->last_error[0]) snprintf(status->last_error, sizeof(status->last_error), "HTTP %ld", code);
        free(mb.data);
        return false;
    }

    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) {
        snprintf(status->last_error, sizeof(status->last_error), "Invalid JSON");
        return false;
    }

    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "ServerName");
    const cJSON *ver  = cJSON_GetObjectItemCaseSensitive(root, "Version");
    if (cJSON_IsString(name) && name->valuestring) snprintf(status->server_name, sizeof(status->server_name), "%s", name->valuestring);
    if (cJSON_IsString(ver) && ver->valuestring)   snprintf(status->server_version, sizeof(status->server_version), "%s", ver->valuestring);

    status->connected = true;
    cJSON_Delete(root);
    return true;
}

bool jellyfin_authenticate(VitaFinConfig *cfg, JellyfinStatus *status) {
    cJSON *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "Username", cfg->username);
    cJSON_AddStringToObject(body, "Pw",       cfg->password);
    char *body_str = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);

    MemBuf mb;
    long code = http_request(cfg, "/Users/AuthenticateByName", body_str, &mb, status->last_error, sizeof(status->last_error));
    free(body_str);

    if (code != 200 || !mb.data) {
        if (!status->last_error[0]) snprintf(status->last_error, sizeof(status->last_error), "HTTP %ld", code);
        free(mb.data);
        return false;
    }

    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return false;

    const cJSON *tok  = cJSON_GetObjectItemCaseSensitive(root, "AccessToken");
    const cJSON *user = cJSON_GetObjectItemCaseSensitive(root, "User");
    const cJSON *uid  = user ? cJSON_GetObjectItemCaseSensitive(user, "Id") : NULL;

    bool ok = false;
    if (cJSON_IsString(tok) && tok->valuestring && cJSON_IsString(uid) && uid->valuestring) {
        snprintf(cfg->access_token, sizeof(cfg->access_token), "%s", tok->valuestring);
        snprintf(cfg->user_id,      sizeof(cfg->user_id),      "%s", uid->valuestring);
        config_save(cfg);
        ok = true;
    }
    cJSON_Delete(root);
    return ok;
}

int jellyfin_get_views(const VitaFinConfig *cfg, JellyfinView *views, int max_views) {
    if (!cfg->user_id[0] || !cfg->access_token[0]) return 0;

    char path[128];
    snprintf(path, sizeof(path), "/Users/%s/Views", cfg->user_id);
    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return 0;
    }

    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return 0;

    int count = 0;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "Items");
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        if (count >= max_views) break;
        const cJSON *id   = cJSON_GetObjectItemCaseSensitive(it, "Id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "Name");
        const cJSON *ct   = cJSON_GetObjectItemCaseSensitive(it, "CollectionType");
        if (!cJSON_IsString(id) || !cJSON_IsString(name)) continue;

        memset(&views[count], 0, sizeof(views[count]));
        snprintf(views[count].id, sizeof(views[count].id), "%s", id->valuestring);
        snprintf(views[count].name, sizeof(views[count].name), "%s", name->valuestring);
        if (cJSON_IsString(ct) && ct->valuestring) {
            snprintf(views[count].collection_type, sizeof(views[count].collection_type), "%s", ct->valuestring);
        }
        count++;
    }
    cJSON_Delete(root);
    return count;
}

static uint8_t parse_item_type(const char *t) {
    if (!t) return JF_ITEM_UNKNOWN;
    if (strcmp(t, "Movie") == 0)      return JF_ITEM_MOVIE;
    if (strcmp(t, "Series") == 0)     return JF_ITEM_SERIES;
    if (strcmp(t, "Season") == 0)     return JF_ITEM_SEASON;
    if (strcmp(t, "Episode") == 0)    return JF_ITEM_EPISODE;
    if (strcmp(t, "Audio") == 0)      return JF_ITEM_AUDIO;
    if (strcmp(t, "MusicAlbum") == 0) return JF_ITEM_ALBUM;
    return JF_ITEM_FOLDER;
}

static int parse_items_array(const cJSON *root, JellyfinItem *out, int max_items) {
    int count = 0;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "Items");
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        if (count >= max_items) break;
        const cJSON *id   = cJSON_GetObjectItemCaseSensitive(it, "Id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "Name");
        if (!cJSON_IsString(id) || !cJSON_IsString(name)) continue;

        JellyfinItem *dst = &out[count];
        memset(dst, 0, sizeof(*dst));
        snprintf(dst->id, sizeof(dst->id), "%s", id->valuestring);
        snprintf(dst->name, sizeof(dst->name), "%s", name->valuestring);

        const cJSON *type = cJSON_GetObjectItemCaseSensitive(it, "Type");
        dst->type = parse_item_type(cJSON_IsString(type) ? type->valuestring : NULL);

        const cJSON *ov = cJSON_GetObjectItemCaseSensitive(it, "Overview");
        if (cJSON_IsString(ov) && ov->valuestring) snprintf(dst->overview, sizeof(dst->overview), "%s", ov->valuestring);

        const cJSON *yr = cJSON_GetObjectItemCaseSensitive(it, "ProductionYear");
        if (cJSON_IsNumber(yr)) dst->production_year = (int16_t)yr->valueint;

        const cJSON *rt = cJSON_GetObjectItemCaseSensitive(it, "RunTimeTicks");
        if (cJSON_IsNumber(rt)) dst->runtime_ticks = (int64_t)rt->valuedouble;

        const cJSON *ud = cJSON_GetObjectItemCaseSensitive(it, "UserData");
        if (ud) {
            const cJSON *pos = cJSON_GetObjectItemCaseSensitive(ud, "PlaybackPositionTicks");
            if (cJSON_IsNumber(pos)) dst->playback_pos_ticks = (int64_t)pos->valuedouble;
        }

        const cJSON *img_tags = cJSON_GetObjectItemCaseSensitive(it, "ImageTags");
        const cJSON *prim_tag = img_tags ? cJSON_GetObjectItemCaseSensitive(img_tags, "Primary") : NULL;
        if (cJSON_IsString(prim_tag) && prim_tag->valuestring && prim_tag->valuestring[0]) {
            dst->has_primary_image = true;
            snprintf(dst->image_item_id, sizeof(dst->image_item_id), "%s", dst->id);
            snprintf(dst->primary_image_tag, sizeof(dst->primary_image_tag), "%s", prim_tag->valuestring);
        } else {
            const cJSON *ser_id  = cJSON_GetObjectItemCaseSensitive(it, "SeriesId");
            const cJSON *ser_tag = cJSON_GetObjectItemCaseSensitive(it, "SeriesPrimaryImageTag");
            const cJSON *alb_id  = cJSON_GetObjectItemCaseSensitive(it, "AlbumId");
            const cJSON *alb_tag = cJSON_GetObjectItemCaseSensitive(it, "AlbumPrimaryImageTag");
            if (cJSON_IsString(ser_id) && cJSON_IsString(ser_tag) && ser_id->valuestring[0]) {
                dst->has_primary_image = true;
                snprintf(dst->image_item_id, sizeof(dst->image_item_id), "%s", ser_id->valuestring);
                snprintf(dst->primary_image_tag, sizeof(dst->primary_image_tag), "%s", ser_tag->valuestring);
            } else if (cJSON_IsString(alb_id) && cJSON_IsString(alb_tag) && alb_id->valuestring[0]) {
                dst->has_primary_image = true;
                snprintf(dst->image_item_id, sizeof(dst->image_item_id), "%s", alb_id->valuestring);
                snprintf(dst->primary_image_tag, sizeof(dst->primary_image_tag), "%s", alb_tag->valuestring);
            }
        }

        const cJSON *ms_arr  = cJSON_GetObjectItemCaseSensitive(it, "MediaSources");
        const cJSON *ms0     = cJSON_IsArray(ms_arr) ? cJSON_GetArrayItem(ms_arr, 0) : NULL;
        const cJSON *streams = ms0 ? cJSON_GetObjectItemCaseSensitive(ms0, "MediaStreams") : NULL;
        const cJSON *st = NULL;
        cJSON_ArrayForEach(st, streams) {
            const cJSON *stype = cJSON_GetObjectItemCaseSensitive(st, "Type");
            const cJSON *codec = cJSON_GetObjectItemCaseSensitive(st, "Codec");
            if (!cJSON_IsString(stype) || !cJSON_IsString(codec)) continue;

            if (strcmp(stype->valuestring, "Video") == 0 && !dst->video_codec[0]) {
                snprintf(dst->video_codec, sizeof(dst->video_codec), "%s", codec->valuestring);
                const cJSON *prof = cJSON_GetObjectItemCaseSensitive(st, "Profile");
                const cJSON *lvl  = cJSON_GetObjectItemCaseSensitive(st, "Level");
                const cJSON *w    = cJSON_GetObjectItemCaseSensitive(st, "Width");
                const cJSON *h    = cJSON_GetObjectItemCaseSensitive(st, "Height");
                if (cJSON_IsString(prof)) snprintf(dst->video_profile, sizeof(dst->video_profile), "%s", prof->valuestring);
                if (cJSON_IsNumber(lvl))  dst->video_level  = (int16_t)lvl->valueint;
                if (cJSON_IsNumber(w))    dst->video_width  = (int16_t)w->valueint;
                if (cJSON_IsNumber(h))    dst->video_height = (int16_t)h->valueint;
            } else if (strcmp(stype->valuestring, "Audio") == 0 && !dst->audio_codec[0]) {
                snprintf(dst->audio_codec, sizeof(dst->audio_codec), "%s", codec->valuestring);
                const cJSON *ch = cJSON_GetObjectItemCaseSensitive(st, "Channels");
                if (cJSON_IsNumber(ch)) dst->audio_channels = (int8_t)ch->valueint;
            }
        }

        int mins = (int)(dst->runtime_ticks / 600000000LL);
        if (dst->production_year > 0 && mins > 0) {
            snprintf(dst->subtitle, sizeof(dst->subtitle), "%d  |  %dh %02dm", dst->production_year, mins / 60, mins % 60);
        } else if (dst->production_year > 0) {
            snprintf(dst->subtitle, sizeof(dst->subtitle), "%d", dst->production_year);
        } else if (mins > 0) {
            snprintf(dst->subtitle, sizeof(dst->subtitle), "%d min", mins);
        }

        count++;
    }
    return count;
}

int jellyfin_get_items(const VitaFinConfig *cfg, const char *parent_id, JellyfinItem *items, int max_items) {
    if (!cfg->user_id[0] || !cfg->access_token[0]) return 0;

    char path[384];
    snprintf(path, sizeof(path),
        "/Users/%s/Items?ParentId=%s&SortBy=SortName&SortOrder=Ascending"
        "&Fields=Overview,MediaSources,ProductionYear&Limit=%d",
        cfg->user_id, parent_id, max_items);

    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return 0;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return 0;

    int n = parse_items_array(root, items, max_items);
    cJSON_Delete(root);
    return n;
}

int jellyfin_get_resume(const VitaFinConfig *cfg, JellyfinItem *items, int max_items) {
    if (!cfg->user_id[0] || !cfg->access_token[0]) return 0;

    char path[256];
    snprintf(path, sizeof(path),
        "/Users/%s/Items/Resume?Limit=%d&MediaTypes=Video&Fields=Overview,MediaSources,ProductionYear",
        cfg->user_id, max_items);

    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return 0;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return 0;

    int n = parse_items_array(root, items, max_items);
    cJSON_Delete(root);
    return n;
}

vita2d_texture *jellyfin_fetch_poster(const VitaFinConfig *cfg, const JellyfinItem *item, int max_w, int max_h) {
    if (!item || !item->has_primary_image || !item->image_item_id[0]) return NULL;

    char path[256];
    if (item->primary_image_tag[0]) {
        snprintf(path, sizeof(path),
            "/Items/%s/Images/Primary?tag=%s&maxWidth=%d&maxHeight=%d&format=Png",
            item->image_item_id, item->primary_image_tag, max_w, max_h);
    } else {
        snprintf(path, sizeof(path),
            "/Items/%s/Images/Primary?maxWidth=%d&maxHeight=%d&format=Png",
            item->image_item_id, max_w, max_h);
    }

    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data || mb.size < 16) {
        free(mb.data);
        return NULL;
    }

    vita2d_texture *tex = assets_load_image_mem(mb.data, mb.size);
    free(mb.data);
    return tex;
}

bool jellyfin_can_direct_play(const JellyfinItem *item) {
    bool v_ok = (strcasecmp(item->video_codec, "h264") == 0) &&
                (item->video_level <= 41) &&
                (item->video_width > 0 && item->video_width <= 1280) &&
                (item->video_height > 0 && item->video_height <= 720);
    bool a_ok = (strcasecmp(item->audio_codec, "aac") == 0) &&
                (item->audio_channels > 0 && item->audio_channels <= 2);
    return v_ok && a_ok;
}

void jellyfin_resolve_hls(const VitaFinConfig *cfg, const JellyfinItem *item, char *out_session_id, size_t sess_sz, char *out_ms_id, size_t ms_sz, char *out_url, size_t out_sz) {
    size_t base_len = strlen(cfg->server_url);
    while (base_len > 0 && cfg->server_url[base_len - 1] == '/') base_len--;

    snprintf(out_ms_id, ms_sz, "%s", item->id);
    if (cfg->user_id[0] && cfg->access_token[0]) {
        char pb_path[192];
        snprintf(pb_path, sizeof(pb_path), "/Items/%s/PlaybackInfo?UserId=%s", item->id, cfg->user_id);
        cJSON *req = cJSON_CreateObject();
        cJSON_AddStringToObject(req, "UserId", cfg->user_id);
        cJSON_AddNumberToObject(req, "MaxStreamingBitrate", cfg->max_video_bitrate);
        cJSON_AddBoolToObject(req, "EnableDirectPlay", false);
        cJSON_AddBoolToObject(req, "EnableDirectStream", true);
        cJSON_AddBoolToObject(req, "EnableTranscoding", true);
        char *body = cJSON_PrintUnformatted(req);
        cJSON_Delete(req);

        MemBuf mb;
        if (http_request(cfg, pb_path, body, &mb, NULL, 0) == 200 && mb.data) {
            cJSON *root = cJSON_Parse((const char *)mb.data);
            if (root) {
                const cJSON *ps = cJSON_GetObjectItemCaseSensitive(root, "PlaySessionId");
                if (cJSON_IsString(ps) && ps->valuestring && ps->valuestring[0]) {
                    snprintf(out_session_id, sess_sz, "%s", ps->valuestring);
                }
                const cJSON *sources = cJSON_GetObjectItemCaseSensitive(root, "MediaSources");
                const cJSON *ms0 = cJSON_IsArray(sources) ? cJSON_GetArrayItem(sources, 0) : NULL;
                const cJSON *msid = ms0 ? cJSON_GetObjectItemCaseSensitive(ms0, "Id") : NULL;
                if (cJSON_IsString(msid) && msid->valuestring && msid->valuestring[0]) {
                    snprintf(out_ms_id, ms_sz, "%s", msid->valuestring);
                }
                cJSON_Delete(root);
            }
        }
        free(mb.data);
        free(body);
    }

    snprintf(out_url, out_sz,
        "%.*s/Videos/%s/master.m3u8?mediaSourceId=%s&videoCodec=h264&audioCodec=aac"
        "&maxWidth=1280&maxHeight=720&videoBitRate=%d&audioBitRate=192000"
        "&audioChannels=2&audioSampleRate=48000&profile=high&level=41"
        "&segmentContainer=mp4&minSegments=1&breakOnNonKeyFrames=true"
        "&transcodingMaxAudioChannels=2&playSessionId=%s&deviceId=%s&api_key=%s",
        (int)base_len, cfg->server_url, item->id, out_ms_id,
        cfg->max_video_bitrate, out_session_id, cfg->device_id, cfg->access_token);
}

void jellyfin_report_playback(const VitaFinConfig *cfg, const char *item_id, const char *ms_id, const char *play_session_id, bool started) {
    if (!cfg->access_token[0] || !item_id || !item_id[0]) return;
    cJSON *req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "ItemId", item_id);
    cJSON_AddStringToObject(req, "MediaSourceId", (ms_id && ms_id[0]) ? ms_id : item_id);
    cJSON_AddStringToObject(req, "PlaySessionId", play_session_id ? play_session_id : "");
    char *body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    MemBuf mb;
    http_request(cfg, started ? "/Sessions/Playing" : "/Sessions/Playing/Stopped", body, &mb, NULL, 0);
    free(mb.data);
    free(body);
}

void jellyfin_stop_transcode(const VitaFinConfig *cfg, const char *play_session_id) {
    if (!g_curl || !cfg->server_url[0]) return;
    size_t base_len = strlen(cfg->server_url);
    while (base_len > 0 && cfg->server_url[base_len - 1] == '/') base_len--;

    char url[512];
    snprintf(url, sizeof(url),
        "%.*s/Videos/ActiveEncodings?DeviceId=%s&PlaySessionId=%s",
        (int)base_len, cfg->server_url, cfg->device_id, play_session_id ? play_session_id : "");

    char auth_hdr[320];
    build_auth_header(cfg, auth_hdr, sizeof(auth_hdr));

    struct curl_slist *hdrs = NULL;
    hdrs = curl_slist_append(hdrs, auth_hdr);
    if (cfg->access_token[0]) {
        char tok_hdr[128];
        snprintf(tok_hdr, sizeof(tok_hdr), "X-Emby-Token: %s", cfg->access_token);
        hdrs = curl_slist_append(hdrs, tok_hdr);
    }

    curl_easy_reset(g_curl);
    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_CUSTOMREQUEST, "DELETE");
    curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYHOST, 0L);
    apply_vitavpn_proxy(g_curl, url);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 4L);
    apply_vitavpn_proxy(g_curl, url);
    curl_easy_perform(g_curl);
    curl_slist_free_all(hdrs);
}

void jellyfin_build_audio_url(const VitaFinConfig *cfg, const JellyfinItem *item, char *out_url, size_t out_sz) {
    size_t base_len = strlen(cfg->server_url);
    while (base_len > 0 && cfg->server_url[base_len - 1] == '/') base_len--;

    snprintf(out_url, out_sz,
        "%.*s/Audio/%s/stream.wav?static=false&AudioCodec=pcm_s16le"
        "&AudioSampleRate=48000&AudioChannels=2&DeviceId=%s&api_key=%s",
        (int)base_len, cfg->server_url, item->id, cfg->device_id, cfg->access_token);
}
