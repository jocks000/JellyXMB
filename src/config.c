#include "config.h"
#include "cJSON.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void config_set_defaults(JellyXMBConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->server_url, sizeof(cfg->server_url), "http://192.168.1.100:8096");
    snprintf(cfg->device_id, sizeof(cfg->device_id), "psvita-jellyxmb-001");
    snprintf(cfg->language, sizeof(cfg->language), "en");
    cfg->max_video_bitrate  = 4000000;
    cfg->theme_mode         = 0;
    cfg->prefer_direct_play = true;
    cfg->enable_xmb_sounds  = true;
    cfg->first_boot_done    = false;
}

static void copy_json_str(const cJSON *obj, const char *key, char *dst, size_t dst_sz) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(item) && item->valuestring) {
        snprintf(dst, dst_sz, "%s", item->valuestring);
    }
}

bool config_load(JellyXMBConfig *cfg) {
    config_set_defaults(cfg);

    bool migrated = false;
    SceUID fd = sceIoOpen(JELLYXMB_CONFIG_PATH, SCE_O_RDONLY, 0);
    if (fd < 0) {
        fd = sceIoOpen("ux0:data/VitaFin/config.json", SCE_O_RDONLY, 0);
        if (fd < 0) {
            config_save(cfg);
            return false;
        }
        migrated = true;
    }

    SceOff size = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (size <= 0 || size > 16384) {
        sceIoClose(fd);
        return false;
    }

    char *buf = (char *)malloc((size_t)size + 1);
    if (!buf) {
        sceIoClose(fd);
        return false;
    }
    SceSSize rd = sceIoRead(fd, buf, (SceSize)size);
    sceIoClose(fd);
    if (rd <= 0) {
        free(buf);
        return false;
    }
    buf[rd] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) return false;

    copy_json_str(root, "server_url",   cfg->server_url,   sizeof(cfg->server_url));
    copy_json_str(root, "username",     cfg->username,     sizeof(cfg->username));
    copy_json_str(root, "password",     cfg->password,     sizeof(cfg->password));
    copy_json_str(root, "access_token", cfg->access_token, sizeof(cfg->access_token));
    copy_json_str(root, "user_id",      cfg->user_id,      sizeof(cfg->user_id));
    copy_json_str(root, "device_id",    cfg->device_id,    sizeof(cfg->device_id));
    copy_json_str(root, "language",     cfg->language,     sizeof(cfg->language));

    const cJSON *br = cJSON_GetObjectItemCaseSensitive(root, "max_video_bitrate");
    if (cJSON_IsNumber(br) && br->valueint > 500000) cfg->max_video_bitrate = br->valueint;

    const cJSON *tm = cJSON_GetObjectItemCaseSensitive(root, "theme_mode");
    if (cJSON_IsNumber(tm) && tm->valueint >= 0 && tm->valueint <= 14) cfg->theme_mode = tm->valueint;

    const cJSON *dp = cJSON_GetObjectItemCaseSensitive(root, "prefer_direct_play");
    if (cJSON_IsBool(dp)) cfg->prefer_direct_play = cJSON_IsTrue(dp);

    const cJSON *snd = cJSON_GetObjectItemCaseSensitive(root, "enable_xmb_sounds");
    if (cJSON_IsBool(snd)) cfg->enable_xmb_sounds = cJSON_IsTrue(snd);

    const cJSON *fbd = cJSON_GetObjectItemCaseSensitive(root, "first_boot_done");
    if (cJSON_IsBool(fbd)) cfg->first_boot_done = cJSON_IsTrue(fbd);

    cJSON_Delete(root);
    if (migrated) config_save(cfg);
    return true;
}

bool config_save(const JellyXMBConfig *cfg) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(JELLYXMB_DATA_DIR, 0777);

    cJSON *root = cJSON_CreateObject();
    if (!root) return false;

    cJSON_AddStringToObject(root, "server_url",         cfg->server_url);
    cJSON_AddStringToObject(root, "username",           cfg->username);
    cJSON_AddStringToObject(root, "password",           cfg->password);
    cJSON_AddStringToObject(root, "access_token",       cfg->access_token);
    cJSON_AddStringToObject(root, "user_id",            cfg->user_id);
    cJSON_AddStringToObject(root, "device_id",          cfg->device_id);
    cJSON_AddStringToObject(root, "language",           cfg->language);
    cJSON_AddNumberToObject(root, "max_video_bitrate",  cfg->max_video_bitrate);
    cJSON_AddNumberToObject(root, "theme_mode",         cfg->theme_mode);
    cJSON_AddBoolToObject(root,   "prefer_direct_play", cfg->prefer_direct_play);
    cJSON_AddBoolToObject(root,   "enable_xmb_sounds",  cfg->enable_xmb_sounds);
    cJSON_AddBoolToObject(root,   "first_boot_done",    cfg->first_boot_done);

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) return false;

    SceUID fd = sceIoOpen(JELLYXMB_CONFIG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) {
        free(json);
        return false;
    }
    sceIoWrite(fd, json, strlen(json));
    sceIoClose(fd);
    free(json);
    return true;
}
