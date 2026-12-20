#include "cJSON.h"
#include "i18n_pc.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <curl/curl.h>

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define strcasecmp _stricmp
#define MKDIR(p) _mkdir(p)
#else
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define MKDIR(p) mkdir(p, 0755)
#endif

#define LOGICAL_W    1920
#define LOGICAL_H    1080
#define PARTICLE_MAX 56
#define WAVE_SEGS    80
#define MAX_ITEMS    64
#define TEXT_CACHE_N 72

typedef enum {
    SCR_COLDBOOT = 0,
    SCR_WARNING,
    SCR_RECOVERY,
    SCR_XMB,
    SCR_GAMEBOOT,
    SCR_MUSIC
} ScreenMode;

typedef enum {
    SND_CURSOR = 0, SND_DECIDE, SND_CANCEL, SND_CAT_DECIDE,
    SND_OPTION, SND_OK, SND_NG, SND_ERR, SND_COUNT
} SndId;

typedef enum {
    ICO_NETWORK = 0, ICO_RESUME, ICO_MOVIES, ICO_TVSHOWS, ICO_MUSIC, ICO_SETTINGS,
    ICO_FOLDER, ICO_REFRESH, ICO_AUTH, ICO_WRENCH, ICO_SOUND, ICO_VIDEO, ICO_POWER,
    ICO_JELLYFIN, ICO_SPARK, ICO_BTN_X, ICO_BTN_O, ICO_BTN_TRI, ICO_GAMEBOOT, ICO_COUNT
} IconId;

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
    bool enable_sounds;
    bool prefer_direct_play;
    bool first_boot_done;
} PcConfig;

typedef struct {
    char    id[40];
    char    image_id[40];
    char    image_tag[40];
    char    name[96];
    char    subtitle[64];
    char    overview[240];
    uint8_t type;
    bool    has_img;
} PcItem;

typedef struct {
    float tr, tg, tb, br, bg, bb, wr, wg, wb;
} Pal;

typedef struct {
    float x, y, vx, vy, sz, alpha, phase, speed;
} Particle;

typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
} MemBuf;

typedef struct {
    TTF_Font    *font;
    uint32_t     hash;
    uint32_t     rgb;
    uint32_t     used_tick;
    int          w, h;
    SDL_Texture *tex;
    char         text[128];
} TextCacheEntry;

static const Pal kPalettes[PC_THEME_COUNT] = {
    {  20,  68, 142,   8,  24,  66, 155, 208, 255 },
    { 112, 122, 134,  48,  54,  64, 220, 230, 245 },
    { 154, 132,  32,  76,  60,  12, 255, 232, 140 },
    {  58, 138,  48,  22,  68,  24, 175, 245, 165 },
    { 166,  72, 114,  82,  26,  56, 255, 190, 220 },
    {  22, 126,  78,   8,  56,  38, 145, 245, 200 },
    {  98,  58, 154,  42,  20,  78, 210, 175, 255 },
    {  24, 136, 166,   8,  60,  86, 155, 238, 255 },
    {  22,  76, 168,   8,  30,  86, 155, 205, 255 },
    {  68,  52, 148,  28,  18,  74, 185, 172, 255 },
    { 168, 114,  28,  84,  48,  10, 255, 215, 135 },
    { 118,  74,  44,  54,  30,  16, 235, 190, 155 },
    { 148,  26,  38,  68,   8,  16, 255, 160, 172 },
    {  20,  68, 142,   8,  24,  66, 155, 208, 255 },
    {  46,  50,  58,  16,  18,  22, 195, 205, 220 },
};

static char           g_exe_dir[384]   = ".";
static char           g_asset_root[384] = "assets";
static char           g_cfg_path[384]   = "config.json";
static SDL_Window    *g_win            = NULL;
static SDL_Renderer  *g_ren            = NULL;
static SDL_Texture   *g_icons[ICO_COUNT];
typedef struct {
    int16_t *pcm;
    uint32_t samples;
} PcWav;

typedef struct {
    const int16_t *pcm;
    uint32_t       samples;
    uint32_t       pos;
    bool           active;
} PcVoice;

static PcConfig       g_cfg;
static SDL_AudioDeviceID g_audio_dev   = 0;
static PcVoice           g_voices[4];
static PcWav            *g_sfx[SND_COUNT];
static PcWav            *g_coldboot_sfx = NULL;
static PcWav            *g_gameboot_sfx = NULL;

static void pc_audio_cb(void *userdata, Uint8 *stream, int len) {
    (void)userdata;
    memset(stream, 0, (size_t)len);
    int16_t *out = (int16_t *)stream;
    uint32_t n = (uint32_t)(len / 2);
    for (int v = 0; v < 4; v++) {
        if (!g_voices[v].active) continue;
        uint32_t rem = g_voices[v].samples - g_voices[v].pos;
        uint32_t cnt = rem < n ? rem : n;
        const int16_t *src = g_voices[v].pcm + g_voices[v].pos;
        for (uint32_t i = 0; i < cnt; i++) {
            int32_t s = (int32_t)out[i] + (int32_t)src[i];
            if (s > 32767) s = 32767;
            else if (s < -32768) s = -32768;
            out[i] = (int16_t)s;
        }
        g_voices[v].pos += cnt;
        if (g_voices[v].pos >= g_voices[v].samples) g_voices[v].active = false;
    }
}

static PcWav *pc_load_wav(const char *path) {
    SDL_AudioSpec spec;
    Uint8 *buf = NULL;
    Uint32 len = 0;
    if (!SDL_LoadWAV(path, &spec, &buf, &len)) return NULL;
    SDL_AudioCVT cvt;
    int16_t *pcm = NULL;
    uint32_t samples = 0;
    if (SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq, AUDIO_S16LSB, 2, 48000) >= 0) {
        if (cvt.needed) {
            cvt.len = (int)len;
            cvt.buf = (Uint8 *)malloc((size_t)len * (size_t)cvt.len_mult);
            if (cvt.buf) {
                memcpy(cvt.buf, buf, len);
                if (SDL_ConvertAudio(&cvt) == 0) {
                    pcm = (int16_t *)cvt.buf;
                    samples = (uint32_t)(cvt.len_cvt / 2);
                } else {
                    free(cvt.buf);
                }
            }
        } else {
            pcm = (int16_t *)malloc(len);
            if (pcm) {
                memcpy(pcm, buf, len);
                samples = len / 2;
            }
        }
    }
    SDL_FreeWAV(buf);
    if (!pcm || samples == 0) { free(pcm); return NULL; }
    PcWav *w = (PcWav *)malloc(sizeof(PcWav));
    if (!w) { free(pcm); return NULL; }
    w->pcm = pcm;
    w->samples = samples;
    return w;
}

static void pc_free_wav(PcWav *w) {
    if (!w) return;
    if (g_audio_dev) {
        SDL_LockAudioDevice(g_audio_dev);
        for (int v = 0; v < 4; v++) {
            if (g_voices[v].active && g_voices[v].pcm == w->pcm) g_voices[v].active = false;
        }
        SDL_UnlockAudioDevice(g_audio_dev);
    }
    free(w->pcm);
    free(w);
}

static void pc_play_wav(PcWav *w) {
    if (!g_cfg.enable_sounds || !w || !g_audio_dev) return;
    SDL_LockAudioDevice(g_audio_dev);
    int slot = 0;
    for (int v = 0; v < 4; v++) {
        if (!g_voices[v].active) { slot = v; break; }
    }
    g_voices[slot].pcm = w->pcm;
    g_voices[slot].samples = w->samples;
    g_voices[slot].pos = 0;
    g_voices[slot].active = true;
    SDL_UnlockAudioDevice(g_audio_dev);
}

static SDL_Surface *stb_rgba_to_surf(unsigned char *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) { if (rgba) stbi_image_free(rgba); return NULL; }
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    if (s) {
        for (int y = 0; y < h; y++) {
            memcpy((uint8_t *)s->pixels + y * s->pitch, rgba + (size_t)y * (size_t)w * 4, (size_t)w * 4);
        }
    }
    stbi_image_free(rgba);
    return s;
}

static SDL_Surface *stb_load_surf_file(const char *path) {
    int w = 0, h = 0, ch = 0;
    unsigned char *rgba = stbi_load(path, &w, &h, &ch, 4);
    return stb_rgba_to_surf(rgba, w, h);
}

static SDL_Surface *stb_load_surf_mem(const void *data, size_t size) {
    int w = 0, h = 0, ch = 0;
    unsigned char *rgba = stbi_load_from_memory((const stbi_uc *)data, (int)size, &w, &h, &ch, 4);
    return stb_rgba_to_surf(rgba, w, h);
}
static TTF_Font      *g_fnt_reg[6];
static TTF_Font      *g_fnt_bold[4];
static TTF_Font      *g_fnt_light[4];
static TextCacheEntry g_tcache[TEXT_CACHE_N];
static uint32_t       g_frame_tick     = 0;
static CURL          *g_curl           = NULL;
static int            g_lang_idx       = 0;

static ScreenMode     g_screen         = SCR_COLDBOOT;
static float          g_phase_t        = 0.0f;
static float          g_wave_t         = 0.0f;
static Pal            g_cur_pal;
static Pal            g_tgt_pal;
static int            g_pal_tick       = 0;
static Particle       g_parts[PARTICLE_MAX];
static uint32_t       g_rng            = 0x56495441u;
static char           g_clock_str[24]  = "";
static int            g_clock_tick     = 0;

static bool           g_connected      = false;
static char           g_srv_name[96]   = "";
static char           g_srv_ver[24]    = "";
static char           g_last_err[128]  = "";

static PcItem         g_items[6][MAX_ITEMS];
static int            g_item_cnt[6];
static int            g_sel_item[6];
static char           g_view_id[6][40];
static char           g_nav_parent[6][40];
static int            g_active_cat     = 0;
static float          g_cat_scroll     = 0.0f;
static float          g_item_scroll    = 0.0f;

static SDL_Texture   *g_poster         = NULL;
static char           g_poster_id[40]  = "";
static int            g_poster_deb     = 0;
static char           g_toast[192]     = "";
static float          g_toast_t        = 0.0f;

static int            g_rec_sel        = 0;
static bool           g_rec_first      = false;
static bool           g_rec_editing    = false;
static char           g_rec_fb[160]    = "";
static bool           g_rec_err        = false;

static char           g_gb_title[96]   = "";
static char           g_gb_item_id[40] = "";
static char           g_gb_url[1024]   = "";
static char           g_gb_session[64] = "";
static bool           g_gb_dp          = false;

static char           g_mus_title[96]  = "";
static char           g_mus_sub[64]    = "";
static int            g_mus_vis        = 0;
static float          g_mus_t          = 0.0f;

#define GAIA_SPH_SZ   480
typedef struct {
    uint16_t u;
    uint16_t v;
    uint8_t  aa;
    uint8_t  ndotl;
    uint8_t  spec;
    uint8_t  rim;
    uint8_t  valid;
} GaiaLutPx;

static uint8_t       *g_earth_rgb      = NULL;
static int            g_earth_w        = 0, g_earth_h = 0;
static uint8_t       *g_cloud_a        = NULL;
static int            g_cloud_w        = 0, g_cloud_h = 0;
static uint8_t       *g_spec_m         = NULL;
static int            g_spec_w         = 0, g_spec_h  = 0;
static uint8_t       *g_canyon_nm      = NULL;
static int            g_canyon_w       = 0, g_canyon_h = 0;
static uint8_t       *g_irid_rgb       = NULL;
static int            g_irid_w         = 0, g_irid_h   = 0;
static GaiaLutPx     *g_gaia_lut       = NULL;
static uint32_t      *g_gaia_buf       = NULL;
static SDL_Texture   *g_gaia_tex       = NULL;
static SDL_Texture   *g_sun_disk       = NULL;
static SDL_Texture   *g_canyon_tex     = NULL;
static uint32_t      *g_canyon_buf     = NULL;
static SDL_GameController *g_pad       = NULL;

static const char *L(PcStrId id) {
    return kPcStrings[g_lang_idx][id];
}

static float rf01(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return (float)((g_rng >> 8) & 0xFFFFFFu) / 16777216.0f;
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

static uint32_t fnv1a(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)(*s++); h *= 16777619u; }
    return h;
}

static void asset_path(char *dst, size_t sz, const char *rel) {
    snprintf(dst, sz, "%.*s/%s", (int)(sz - 64), g_asset_root, rel);
}

static void play_sfx(SndId id) {
    pc_play_wav(g_sfx[id]);
}

static void spawn_particle(Particle *p, bool rx) {
    int d = (int)(rf01() * 3.0f);
    if (d > 2) d = 2;
    float dk = 0.5f + d * 0.35f;
    p->x = rx ? (rf01() * LOGICAL_W) : (-40.0f - rf01() * 80.0f);
    p->y = 50.0f + rf01() * (LOGICAL_H - 100.0f);
    p->vx = (18.0f + rf01() * 34.0f) * dk;
    p->vy = (-12.0f - rf01() * 20.0f) * dk;
    p->sz = (18.0f + rf01() * 38.0f) * dk;
    p->alpha = (0.20f + rf01() * 0.45f) * (0.65f + d * 0.18f);
    p->phase = rf01() * 6.283185f;
    p->speed = 1.1f + rf01() * 2.1f;
}

static Pal target_palette(void) {
    if (g_cfg.theme_mode == 0) {
        time_t now = time(NULL);
        struct tm *tmv = localtime(&now);
        int m = (tmv && tmv->tm_mon >= 0 && tmv->tm_mon < 12) ? (tmv->tm_mon + 1) : 8;
        Pal p = kPalettes[m];
        if (tmv && (tmv->tm_hour >= 21 || tmv->tm_hour < 6)) {
            p.tr *= 0.72f; p.tg *= 0.72f; p.tb *= 0.72f;
            p.br *= 0.65f; p.bg *= 0.65f; p.bb *= 0.65f;
        }
        return p;
    }
    int idx = g_cfg.theme_mode;
    if (idx < 1 || idx >= PC_THEME_COUNT) idx = 13;
    return kPalettes[idx];
}

static void refresh_clock(void) {
    time_t nowt = time(NULL);
    struct tm *tmv = localtime(&nowt);
    if (tmv) snprintf(g_clock_str, sizeof(g_clock_str), "%02d/%02d  %02d:%02d", tmv->tm_mday, tmv->tm_mon + 1, tmv->tm_hour, tmv->tm_min);
}

static void init_paths(void) {
    char *base = SDL_GetBasePath();
    if (base) {
        size_t l = strlen(base);
        while (l > 0 && (base[l - 1] == '\\' || base[l - 1] == '/')) l--;
        if (l >= sizeof(g_exe_dir)) l = sizeof(g_exe_dir) - 1;
        memcpy(g_exe_dir, base, l);
        g_exe_dir[l] = '\0';
        SDL_free(base);
    }

#ifdef _WIN32
    const char *ap = getenv("APPDATA");
    if (ap) {
        char dir[320];
        snprintf(dir, sizeof(dir), "%.*s\\JellyXMB", 290, ap);
        MKDIR(dir);
        snprintf(g_cfg_path, sizeof(g_cfg_path), "%.*s\\config.json", 360, dir);
    }
#else
    const char *home = getenv("HOME");
    if (home) {
        char d1[300], d2[340];
        snprintf(d1, sizeof(d1), "%.*s/.config", 280, home);
        MKDIR(d1);
        snprintf(d2, sizeof(d2), "%.*s/jellyxmb", 320, d1);
        MKDIR(d2);
        snprintf(g_cfg_path, sizeof(g_cfg_path), "%.*s/config.json", 360, d2);
    }
#endif

    char probe[448];
    snprintf(probe, sizeof(probe), "%.*s/assets/fonts/xmb_regular.ttf", 380, g_exe_dir);
    FILE *f = fopen(probe, "rb");
    if (f) { fclose(f); snprintf(g_asset_root, sizeof(g_asset_root), "%.*s/assets", 370, g_exe_dir); return; }
    f = fopen("assets/fonts/xmb_regular.ttf", "rb");
    if (f) { fclose(f); snprintf(g_asset_root, sizeof(g_asset_root), "assets"); return; }
    f = fopen("../../assets/fonts/xmb_regular.ttf", "rb");
    if (f) { fclose(f); snprintf(g_asset_root, sizeof(g_asset_root), "../../assets"); return; }
}

static void cfg_defaults(void) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    snprintf(g_cfg.server_url, sizeof(g_cfg.server_url), "http://192.168.1.100:8096");
    snprintf(g_cfg.device_id, sizeof(g_cfg.device_id), "jellyxmb-pc-1080p");
    snprintf(g_cfg.language, sizeof(g_cfg.language), "en");
    g_cfg.max_video_bitrate = 12000000;
    g_cfg.theme_mode = 0;
    g_cfg.enable_sounds = true;
    g_cfg.prefer_direct_play = true;
    g_cfg.first_boot_done = false;
}

static void cfg_load(void) {
    cfg_defaults();
    FILE *f = fopen(g_cfg_path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16384) { fclose(f); return; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';
    cJSON *r = cJSON_Parse(buf);
    free(buf);
    if (!r) return;
    const cJSON *v;
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "server_url")) && cJSON_IsString(v)) snprintf(g_cfg.server_url, sizeof(g_cfg.server_url), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "username")) && cJSON_IsString(v)) snprintf(g_cfg.username, sizeof(g_cfg.username), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "password")) && cJSON_IsString(v)) snprintf(g_cfg.password, sizeof(g_cfg.password), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "access_token")) && cJSON_IsString(v)) snprintf(g_cfg.access_token, sizeof(g_cfg.access_token), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "user_id")) && cJSON_IsString(v)) snprintf(g_cfg.user_id, sizeof(g_cfg.user_id), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "language")) && cJSON_IsString(v)) snprintf(g_cfg.language, sizeof(g_cfg.language), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "max_video_bitrate")) && cJSON_IsNumber(v)) g_cfg.max_video_bitrate = v->valueint;
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "theme_mode")) && cJSON_IsNumber(v)) g_cfg.theme_mode = v->valueint % PC_THEME_COUNT;
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "enable_sounds")) && cJSON_IsBool(v)) g_cfg.enable_sounds = cJSON_IsTrue(v);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "prefer_direct_play")) && cJSON_IsBool(v)) g_cfg.prefer_direct_play = cJSON_IsTrue(v);
    if ((v = cJSON_GetObjectItemCaseSensitive(r, "first_boot_done")) && cJSON_IsBool(v)) g_cfg.first_boot_done = cJSON_IsTrue(v);
    cJSON_Delete(r);
    g_lang_idx = 0;
    for (int i = 0; i < PC_LANG_COUNT; i++) if (strcasecmp(g_cfg.language, kPcLangCodes[i]) == 0) g_lang_idx = i;
}

static void cfg_save(void) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "server_url", g_cfg.server_url);
    cJSON_AddStringToObject(r, "username", g_cfg.username);
    cJSON_AddStringToObject(r, "password", g_cfg.password);
    cJSON_AddStringToObject(r, "access_token", g_cfg.access_token);
    cJSON_AddStringToObject(r, "user_id", g_cfg.user_id);
    cJSON_AddStringToObject(r, "language", g_cfg.language);
    cJSON_AddNumberToObject(r, "max_video_bitrate", g_cfg.max_video_bitrate);
    cJSON_AddNumberToObject(r, "theme_mode", g_cfg.theme_mode);
    cJSON_AddBoolToObject(r, "enable_sounds", g_cfg.enable_sounds);
    cJSON_AddBoolToObject(r, "prefer_direct_play", g_cfg.prefer_direct_play);
    cJSON_AddBoolToObject(r, "first_boot_done", g_cfg.first_boot_done);
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    if (s) {
        FILE *f = fopen(g_cfg_path, "wb");
        if (f) { fwrite(s, 1, strlen(s), f); fclose(f); }
        free(s);
    }
}

static size_t curl_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    size_t add = size * nmemb;
    MemBuf *mb = (MemBuf *)ud;
    if (mb->size + add + 1 > mb->cap) {
        size_t nc = mb->cap ? mb->cap * 2 : 8192;
        while (nc < mb->size + add + 1) nc *= 2;
        if (nc > 4 * 1024 * 1024) return 0;
        uint8_t *t = (uint8_t *)realloc(mb->data, nc);
        if (!t) return 0;
        mb->data = t; mb->cap = nc;
    }
    memcpy(mb->data + mb->size, ptr, add);
    mb->size += add;
    mb->data[mb->size] = '\0';
    return add;
}

static long jf_http_ex(const char *method, const char *path, const char *post_body, MemBuf *out) {
    memset(out, 0, sizeof(*out));
    if (!g_curl) return -1;
    curl_easy_reset(g_curl);
    size_t bl = strlen(g_cfg.server_url);
    while (bl > 0 && g_cfg.server_url[bl - 1] == '/') bl--;
    char url[640];
    snprintf(url, sizeof(url), "%.*s%s", (int)bl, g_cfg.server_url, path);

    char auth[320];
    if (g_cfg.access_token[0])
        snprintf(auth, sizeof(auth), "Authorization: MediaBrowser Client=\"JellyXMB\", Device=\"JellyXMB PC\", DeviceId=\"%s\", Version=\"1.0.0\", Token=\"%s\"", g_cfg.device_id, g_cfg.access_token);
    else
        snprintf(auth, sizeof(auth), "Authorization: MediaBrowser Client=\"JellyXMB\", Device=\"JellyXMB PC\", DeviceId=\"%s\", Version=\"1.0.0\"", g_cfg.device_id);

    struct curl_slist *h = NULL;
    h = curl_slist_append(h, auth);
    h = curl_slist_append(h, "Accept: application/json");
    if (g_cfg.access_token[0]) {
        char tk[128];
        snprintf(tk, sizeof(tk), "X-Emby-Token: %s", g_cfg.access_token);
        h = curl_slist_append(h, tk);
    }
    if (method && strcmp(method, "DELETE") == 0) {
        curl_easy_setopt(g_curl, CURLOPT_CUSTOMREQUEST, "DELETE");
    } else if (post_body) {
        h = curl_slist_append(h, "Content-Type: application/json");
        curl_easy_setopt(g_curl, CURLOPT_POSTFIELDS, post_body);
    }
    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, curl_cb);
    curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(g_curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 10L);
    CURLcode res = curl_easy_perform(g_curl);
    long code = 0;
    curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(h);
    if (res != CURLE_OK) {
        snprintf(g_last_err, sizeof(g_last_err), "%.120s", curl_easy_strerror(res));
        free(out->data); out->data = NULL; out->size = 0;
        return -1;
    }
    return code;
}

static long jf_http(const char *path, const char *post_body, MemBuf *out) {
    return jf_http_ex(post_body ? "POST" : "GET", path, post_body, out);
}

static bool jf_ping(void) {
    MemBuf mb;
    long c = jf_http("/System/Info/Public", NULL, &mb);
    if (c != 200 || !mb.data) { g_connected = false; free(mb.data); return false; }
    cJSON *r = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!r) return false;
    const cJSON *sn = cJSON_GetObjectItemCaseSensitive(r, "ServerName");
    const cJSON *sv = cJSON_GetObjectItemCaseSensitive(r, "Version");
    snprintf(g_srv_name, sizeof(g_srv_name), "%.95s", (sn && cJSON_IsString(sn)) ? sn->valuestring : "Jellyfin");
    snprintf(g_srv_ver, sizeof(g_srv_ver), "%.23s", (sv && cJSON_IsString(sv)) ? sv->valuestring : "");
    cJSON_Delete(r);
    g_connected = true;
    g_last_err[0] = '\0';
    return true;
}

static bool jf_auth(void) {
    cJSON *req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "Username", g_cfg.username);
    cJSON_AddStringToObject(req, "Pw", g_cfg.password);
    char *body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    MemBuf mb;
    long c = jf_http("/Users/AuthenticateByName", body, &mb);
    free(body);
    if (c != 200 || !mb.data) { snprintf(g_last_err, sizeof(g_last_err), "Auth HTTP %ld", c); free(mb.data); return false; }
    cJSON *r = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!r) return false;
    const cJSON *tk = cJSON_GetObjectItemCaseSensitive(r, "AccessToken");
    const cJSON *u  = cJSON_GetObjectItemCaseSensitive(r, "User");
    const cJSON *id = u ? cJSON_GetObjectItemCaseSensitive(u, "Id") : NULL;
    bool ok = (tk && cJSON_IsString(tk) && id && cJSON_IsString(id));
    if (ok) {
        snprintf(g_cfg.access_token, sizeof(g_cfg.access_token), "%.63s", tk->valuestring);
        snprintf(g_cfg.user_id, sizeof(g_cfg.user_id), "%.39s", id->valuestring);
        cfg_save();
    }
    cJSON_Delete(r);
    return ok;
}

static int parse_items(cJSON *root, PcItem *out) {
    cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "Items");
    if (!cJSON_IsArray(arr)) return 0;
    int n = 0;
    cJSON *o = NULL;
    cJSON_ArrayForEach(o, arr) {
        if (n >= MAX_ITEMS) break;
        PcItem *it = &out[n++];
        memset(it, 0, sizeof(*it));
        const cJSON *v;
        if ((v = cJSON_GetObjectItemCaseSensitive(o, "Id")) && cJSON_IsString(v)) snprintf(it->id, sizeof(it->id), "%.39s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(o, "Name")) && cJSON_IsString(v)) snprintf(it->name, sizeof(it->name), "%.95s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(o, "Overview")) && cJSON_IsString(v)) snprintf(it->overview, sizeof(it->overview), "%.239s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(o, "Type")) && cJSON_IsString(v)) {
            if (strcmp(v->valuestring, "Movie") == 0) it->type = 1;
            else if (strcmp(v->valuestring, "Episode") == 0) it->type = 2;
            else if (strcmp(v->valuestring, "Audio") == 0) it->type = 3;
            else it->type = 4;
        }
        cJSON *tags = cJSON_GetObjectItemCaseSensitive(o, "ImageTags");
        const cJSON *pt = tags ? cJSON_GetObjectItemCaseSensitive(tags, "Primary") : NULL;
        if (pt && cJSON_IsString(pt) && pt->valuestring[0]) {
            snprintf(it->image_id, sizeof(it->image_id), "%s", it->id);
            snprintf(it->image_tag, sizeof(it->image_tag), "%.39s", pt->valuestring);
            it->has_img = true;
        } else {
            const cJSON *sid = cJSON_GetObjectItemCaseSensitive(o, "SeriesId");
            const cJSON *stag = cJSON_GetObjectItemCaseSensitive(o, "SeriesPrimaryImageTag");
            const cJSON *aid = cJSON_GetObjectItemCaseSensitive(o, "AlbumId");
            const cJSON *atag = cJSON_GetObjectItemCaseSensitive(o, "AlbumPrimaryImageTag");
            if (sid && cJSON_IsString(sid) && stag && cJSON_IsString(stag)) {
                snprintf(it->image_id, sizeof(it->image_id), "%.39s", sid->valuestring);
                snprintf(it->image_tag, sizeof(it->image_tag), "%.39s", stag->valuestring);
                it->has_img = true;
            } else if (aid && cJSON_IsString(aid) && atag && cJSON_IsString(atag)) {
                snprintf(it->image_id, sizeof(it->image_id), "%.39s", aid->valuestring);
                snprintf(it->image_tag, sizeof(it->image_tag), "%.39s", atag->valuestring);
                it->has_img = true;
            }
        }
        const cJSON *yr = cJSON_GetObjectItemCaseSensitive(o, "ProductionYear");
        if (yr && cJSON_IsNumber(yr) && yr->valueint > 0) snprintf(it->subtitle, sizeof(it->subtitle), "%d", yr->valueint);
    }
    return n;
}

static bool jf_resolve_playback(const PcItem *it, char *out_url, size_t out_sz, char *out_sess, size_t sess_sz, bool *out_dp) {
    size_t bl = strlen(g_cfg.server_url);
    while (bl > 0 && g_cfg.server_url[bl - 1] == '/') bl--;
    out_sess[0] = '\0';

    char ms_id[64];
    snprintf(ms_id, sizeof(ms_id), "%s", it->id);
    bool use_dp = g_cfg.prefer_direct_play;

    char pb_path[192];
    snprintf(pb_path, sizeof(pb_path), "/Items/%s/PlaybackInfo?UserId=%s", it->id, g_cfg.user_id);
    cJSON *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "UserId", g_cfg.user_id);
    cJSON_AddNumberToObject(body, "MaxStreamingBitrate", g_cfg.max_video_bitrate);
    cJSON_AddBoolToObject(body, "EnableDirectPlay", g_cfg.prefer_direct_play);
    cJSON_AddBoolToObject(body, "EnableDirectStream", true);
    cJSON_AddBoolToObject(body, "EnableTranscoding", true);
    char *json_body = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);

    MemBuf mb;
    long code = jf_http(pb_path, json_body, &mb);
    free(json_body);

    if (code == 200 && mb.data) {
        cJSON *root = cJSON_Parse((const char *)mb.data);
        if (root) {
            const cJSON *ps = cJSON_GetObjectItemCaseSensitive(root, "PlaySessionId");
            if (ps && cJSON_IsString(ps)) snprintf(out_sess, sess_sz, "%.63s", ps->valuestring);
            cJSON *sources = cJSON_GetObjectItemCaseSensitive(root, "MediaSources");
            cJSON *ms0 = cJSON_IsArray(sources) ? cJSON_GetArrayItem(sources, 0) : NULL;
            if (ms0) {
                const cJSON *idv = cJSON_GetObjectItemCaseSensitive(ms0, "Id");
                if (idv && cJSON_IsString(idv) && idv->valuestring[0]) snprintf(ms_id, sizeof(ms_id), "%.63s", idv->valuestring);
                const cJSON *sdp = cJSON_GetObjectItemCaseSensitive(ms0, "SupportsDirectPlay");
                if (cJSON_IsBool(sdp) && !cJSON_IsTrue(sdp)) use_dp = false;
            }
            cJSON_Delete(root);
        }
    }
    free(mb.data);

    *out_dp = use_dp;
    if (use_dp) {
        snprintf(out_url, out_sz,
            "%.*s/Videos/%s/stream?static=true&mediaSourceId=%s&deviceId=%s&api_key=%s",
            (int)bl, g_cfg.server_url, it->id, ms_id, g_cfg.device_id, g_cfg.access_token);
    } else {
        snprintf(out_url, out_sz,
            "%.*s/Videos/%s/master.m3u8?mediaSourceId=%s&playSessionId=%s&videoCodec=h264&audioCodec=aac"
            "&maxWidth=1920&maxHeight=1080&videoBitRate=%d&audioBitRate=256000&audioChannels=2"
            "&profile=high&level=41&segmentContainer=mp4&minSegments=1&deviceId=%s&api_key=%s",
            (int)bl, g_cfg.server_url, it->id, ms_id, out_sess, g_cfg.max_video_bitrate, g_cfg.device_id, g_cfg.access_token);
    }
    return true;
}

static void jf_report_playback(const char *item_id, const char *session_id, bool started) {
    if (!g_cfg.access_token[0] || !item_id[0]) return;
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "ItemId", item_id);
    cJSON_AddStringToObject(r, "PlaySessionId", session_id);
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    MemBuf mb;
    jf_http(started ? "/Sessions/Playing" : "/Sessions/Playing/Stopped", s, &mb);
    free(mb.data);
    free(s);
    if (!started && session_id[0]) {
        char dp[192];
        snprintf(dp, sizeof(dp), "/Videos/ActiveEncodings?deviceId=%s&playSessionId=%s", g_cfg.device_id, session_id);
        jf_http_ex("DELETE", dp, NULL, &mb);
        free(mb.data);
    }
}

static void populate_static(void) {
    g_item_cnt[0] = 4;
    memset(g_items[0], 0, sizeof(g_items[0]));
    snprintf(g_items[0][0].name, 96, "%.95s", L(S_SRV_CONNECT));
    snprintf(g_items[0][0].subtitle, 64, "%.63s", g_cfg.server_url);
    snprintf(g_items[0][0].overview, 240, "%.239s", L(S_SRV_CONNECT_OV));
    snprintf(g_items[0][1].name, 96, "%.95s", L(S_SRV_RECOVERY));
    snprintf(g_items[0][1].subtitle, 64, "%.63s", L(S_SRV_RECOVERY_SUB));
    snprintf(g_items[0][1].overview, 240, "%.239s", L(S_SRV_RECOVERY_OV));
    snprintf(g_items[0][2].name, 96, "%.40s: %.48s", L(S_SRV_USER), g_cfg.username[0] ? g_cfg.username : L(S_REC_NONE));
    snprintf(g_items[0][2].subtitle, 64, "%.63s", g_cfg.access_token[0] ? L(S_SRV_AUTH_OK) : L(S_SRV_AUTH_NO));
    snprintf(g_items[0][3].name, 96, "%.95s", L(S_SRV_QUIT));
    snprintf(g_items[0][3].subtitle, 64, "%.63s", L(S_SRV_QUIT_SUB));

    g_item_cnt[5] = 5;
    memset(g_items[5], 0, sizeof(g_items[5]));
    snprintf(g_items[5][0].name, 96, "%.40s: %.48s", L(S_SET_LANG), kPcLangNames[g_lang_idx]);
    snprintf(g_items[5][0].subtitle, 64, "%.63s", L(S_SET_LANG_SUB));
    snprintf(g_items[5][1].name, 96, "%.36s: %.52s", L(S_SET_THEME), kPcThemeNames[g_lang_idx][g_cfg.theme_mode]);
    snprintf(g_items[5][1].subtitle, 64, "%.63s", L(S_SET_THEME_SUB));
    snprintf(g_items[5][2].name, 96, "%.48s: %.32s", L(S_SET_SFX), g_cfg.enable_sounds ? L(S_ON) : L(S_OFF));
    snprintf(g_items[5][2].subtitle, 64, "%.63s", L(S_SET_SFX_SUB));
    snprintf(g_items[5][3].name, 96, "%.56s: %.24s", L(S_SET_DP), g_cfg.prefer_direct_play ? L(S_YES) : L(S_NO));
    snprintf(g_items[5][3].subtitle, 64, "%.63s", L(S_SET_DP_SUB));
    snprintf(g_items[5][4].name, 96, "%.56s: %d Mbps", L(S_SET_BR), g_cfg.max_video_bitrate / 1000000);
    snprintf(g_items[5][4].subtitle, 64, "%.63s", L(S_SET_BR_SUB));

    if (g_item_cnt[4] == 0) {
        g_item_cnt[4] = 1;
        memset(&g_items[4][0], 0, sizeof(PcItem));
        snprintf(g_items[4][0].id, 40, "__DEMO__");
        snprintf(g_items[4][0].name, 96, "%.95s", L(S_VIS_DEMO));
        snprintf(g_items[4][0].subtitle, 64, "%.63s", L(S_VIS_SUB));
        g_items[4][0].type = 3;
    } else if (strcmp(g_items[4][0].id, "__DEMO__") == 0) {
        snprintf(g_items[4][0].name, 96, "%.95s", L(S_VIS_DEMO));
        snprintf(g_items[4][0].subtitle, 64, "%.63s", L(S_VIS_SUB));
    }
}

static void clear_poster(void) {
    if (g_poster) { SDL_DestroyTexture(g_poster); g_poster = NULL; }
    g_poster_id[0] = '\0';
}

static void refresh_poster_now(void) {
    if (g_active_cat == 0 || g_active_cat == 5 || g_item_cnt[g_active_cat] == 0) { clear_poster(); return; }
    PcItem *it = &g_items[g_active_cat][g_sel_item[g_active_cat]];
    if (strcmp(g_poster_id, it->id) == 0) return;
    clear_poster();
    snprintf(g_poster_id, sizeof(g_poster_id), "%s", it->id);
    if (!it->has_img) return;
    char path[256];
    snprintf(path, sizeof(path), "/Items/%s/Images/Primary?tag=%s&maxWidth=420&maxHeight=620&format=Png", it->image_id, it->image_tag);
    MemBuf mb;
    if (jf_http(path, NULL, &mb) == 200 && mb.data && mb.size > 16) {
        SDL_Surface *s = stb_load_surf_mem(mb.data, mb.size);
        if (s) { g_poster = SDL_CreateTextureFromSurface(g_ren, s); SDL_FreeSurface(s); }
    }
    free(mb.data);
}

static void schedule_poster(void) {
    if (g_active_cat == 0 || g_active_cat == 5 || g_item_cnt[g_active_cat] == 0) { clear_poster(); g_poster_deb = 0; return; }
    PcItem *it = &g_items[g_active_cat][g_sel_item[g_active_cat]];
    if (strcmp(g_poster_id, it->id) != 0) { clear_poster(); g_poster_deb = 8; }
}

static int load_cat_items(int cat, const char *parent_id) {
    char ip[256];
    snprintf(ip, sizeof(ip), "/Users/%s/Items?ParentId=%s&Limit=%d&SortBy=SortName&SortOrder=Ascending&Fields=Overview,ProductionYear",
             g_cfg.user_id, parent_id, MAX_ITEMS);
    MemBuf im;
    int n = 0;
    if (jf_http(ip, NULL, &im) == 200 && im.data) {
        cJSON *ir = cJSON_Parse((const char *)im.data);
        if (ir) { n = parse_items(ir, g_items[cat]); cJSON_Delete(ir); }
    }
    free(im.data);
    return n;
}

static void connect_and_sync(void) {
    if (!jf_ping()) {
        play_sfx(SND_NG);
        snprintf(g_toast, sizeof(g_toast), "%.32s: %.120s", L(S_OFFLINE), g_last_err);
        g_toast_t = 3.0f;
        return;
    }
    if ((!g_cfg.access_token[0] || !g_cfg.user_id[0]) && g_cfg.username[0]) {
        if (!jf_auth()) {
            play_sfx(SND_NG);
            snprintf(g_toast, sizeof(g_toast), "%.150s", g_last_err);
            g_toast_t = 3.0f;
            return;
        }
    }
    if (!g_cfg.user_id[0]) return;
    char path[256];
    MemBuf mb;
    snprintf(path, sizeof(path), "/Users/%s/Items/Resume?Limit=32&MediaTypes=Video&Fields=Overview,ProductionYear", g_cfg.user_id);
    if (jf_http(path, NULL, &mb) == 200 && mb.data) {
        cJSON *r = cJSON_Parse((const char *)mb.data);
        if (r) { g_item_cnt[1] = parse_items(r, g_items[1]); cJSON_Delete(r); }
    }
    free(mb.data);

    snprintf(path, sizeof(path), "/Users/%s/Views", g_cfg.user_id);
    if (jf_http(path, NULL, &mb) == 200 && mb.data) {
        cJSON *r = cJSON_Parse((const char *)mb.data);
        if (r) {
            cJSON *arr = cJSON_GetObjectItemCaseSensitive(r, "Items");
            cJSON *v = NULL;
            g_item_cnt[2] = g_item_cnt[3] = g_item_cnt[4] = 0;
            g_view_id[2][0] = g_view_id[3][0] = g_view_id[4][0] = '\0';
            g_nav_parent[2][0] = g_nav_parent[3][0] = g_nav_parent[4][0] = '\0';
            cJSON_ArrayForEach(v, arr) {
                const cJSON *ct = cJSON_GetObjectItemCaseSensitive(v, "CollectionType");
                const cJSON *id = cJSON_GetObjectItemCaseSensitive(v, "Id");
                if (!ct || !cJSON_IsString(ct) || !id || !cJSON_IsString(id)) continue;
                int dst = -1;
                if (strcasecmp(ct->valuestring, "movies") == 0 && g_item_cnt[2] == 0) dst = 2;
                else if (strcasecmp(ct->valuestring, "tvshows") == 0 && g_item_cnt[3] == 0) dst = 3;
                else if (strcasecmp(ct->valuestring, "music") == 0 && g_item_cnt[4] == 0) dst = 4;
                if (dst > 0) {
                    snprintf(g_view_id[dst], sizeof(g_view_id[dst]), "%.39s", id->valuestring);
                    g_item_cnt[dst] = load_cat_items(dst, g_view_id[dst]);
                }
            }
            cJSON_Delete(r);
        }
    }
    free(mb.data);
    for (int c = 0; c < 6; c++) if (g_sel_item[c] >= g_item_cnt[c]) g_sel_item[c] = 0;
    populate_static();
    refresh_poster_now();
    play_sfx(SND_OK);
    snprintf(g_toast, sizeof(g_toast), "%.32s: %.80s (%.20s)", L(S_CONNECTED), g_srv_name, g_srv_ver);
    g_toast_t = 3.0f;
}

static void draw_text_cached(TTF_Font *fnt, int x, int y, SDL_Color col, const char *txt, bool centered) {
    if (!fnt || !txt || !txt[0] || col.a < 2) return;
    uint32_t rgb = ((uint32_t)col.r << 16) | ((uint32_t)col.g << 8) | (uint32_t)col.b;
    uint32_t h = fnv1a(txt);
    int hit = -1, lru = 0;
    uint32_t oldest = 0xFFFFFFFFu;
    for (int i = 0; i < TEXT_CACHE_N; i++) {
        TextCacheEntry *e = &g_tcache[i];
        if (e->tex && e->font == fnt && e->hash == h && e->rgb == rgb && strncmp(e->text, txt, sizeof(e->text) - 1) == 0) {
            hit = i;
            break;
        }
        if (!e->tex) { lru = i; oldest = 0; }
        else if (e->used_tick < oldest) { oldest = e->used_tick; lru = i; }
    }
    TextCacheEntry *e;
    if (hit >= 0) {
        e = &g_tcache[hit];
    } else {
        e = &g_tcache[lru];
        if (e->tex) { SDL_DestroyTexture(e->tex); e->tex = NULL; }
        SDL_Color solid = { col.r, col.g, col.b, 255 };
        SDL_Surface *s = TTF_RenderUTF8_Blended(fnt, txt, solid);
        if (!s) return;
        e->tex = SDL_CreateTextureFromSurface(g_ren, s);
        e->w = s->w; e->h = s->h;
        SDL_FreeSurface(s);
        if (!e->tex) return;
        e->font = fnt; e->hash = h; e->rgb = rgb;
        snprintf(e->text, sizeof(e->text), "%.127s", txt);
    }
    e->used_tick = g_frame_tick;
    SDL_SetTextureAlphaMod(e->tex, col.a);
    SDL_Rect r = { centered ? (x - e->w / 2) : x, y, e->w, e->h };
    SDL_RenderCopy(g_ren, e->tex, NULL, &r);
}

static void draw_ps3_bg(float dt, float bright) {
    SDL_Vertex gv[4] = {
        { { 0.0f, 0.0f }, { (Uint8)(g_cur_pal.tr * bright), (Uint8)(g_cur_pal.tg * bright), (Uint8)(g_cur_pal.tb * bright), 255 }, { 0, 0 } },
        { { LOGICAL_W, 0.0f }, { (Uint8)(g_cur_pal.tr * bright), (Uint8)(g_cur_pal.tg * bright), (Uint8)(g_cur_pal.tb * bright), 255 }, { 0, 0 } },
        { { LOGICAL_W, LOGICAL_H }, { (Uint8)(g_cur_pal.br * bright), (Uint8)(g_cur_pal.bg * bright), (Uint8)(g_cur_pal.bb * bright), 255 }, { 0, 0 } },
        { { 0.0f, LOGICAL_H }, { (Uint8)(g_cur_pal.br * bright), (Uint8)(g_cur_pal.bg * bright), (Uint8)(g_cur_pal.bb * bright), 255 }, { 0, 0 } },
    };
    int gi[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(g_ren, NULL, gv, 4, gi, 6);

    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    Uint8 wr = (Uint8)g_cur_pal.wr, wg = (Uint8)g_cur_pal.wg, wb = (Uint8)g_cur_pal.wb;
    const float step_x = (float)LOGICAL_W / (float)WAVE_SEGS;

    for (int l = 0; l < 3; l++) {
        SDL_Vertex verts[(WAVE_SEGS + 1) * 3];
        int idx[WAVE_SEGS * 12];
        float amp = 56.0f + l * 26.0f;
        float freq = 0.0019f + l * 0.0005f;
        float spd = 0.60f + l * 0.20f;
        float by = 510.0f + l * 52.0f;
        float tf = 18.0f + l * 6.0f;
        float bf = 104.0f + l * 32.0f;
        Uint8 ra = (Uint8)((40 - l * 8) * bright);
        SDL_Color cz = { wr, wg, wb, 0 };
        SDL_Color cr = { wr, wg, wb, ra };

        float a1 = g_wave_t * spd + l * 1.1f;
        float s1 = sinf(a1), c1 = cosf(a1), ds1 = sinf(freq * step_x), dc1 = cosf(freq * step_x);
        float a2 = -g_wave_t * 0.36f + l * 0.7f;
        float s2 = sinf(a2), c2 = cosf(a2), ds2 = sinf(0.0011f * step_x), dc2 = cosf(0.0011f * step_x);

        for (int i = 0; i <= WAVE_SEGS; i++) {
            float x = i * step_x;
            float yr = by + s1 * amp + c2 * 28.0f;
            float hb = bf + s2 * 24.0f;
            verts[i * 3 + 0] = (SDL_Vertex){ { x, yr - tf }, cz, { 0, 0 } };
            verts[i * 3 + 1] = (SDL_Vertex){ { x, yr }, cr, { 0, 0 } };
            verts[i * 3 + 2] = (SDL_Vertex){ { x, yr + hb }, cz, { 0, 0 } };
            float ns1 = s1 * dc1 + c1 * ds1, nc1 = c1 * dc1 - s1 * ds1; s1 = ns1; c1 = nc1;
            float ns2 = s2 * dc2 + c2 * ds2, nc2 = c2 * dc2 - s2 * ds2; s2 = ns2; c2 = nc2;
        }
        int k = 0;
        for (int i = 0; i < WAVE_SEGS; i++) {
            int a = i * 3, b = (i + 1) * 3;
            idx[k++] = a; idx[k++] = a + 1; idx[k++] = b;
            idx[k++] = a + 1; idx[k++] = b + 1; idx[k++] = b;
            idx[k++] = a + 1; idx[k++] = a + 2; idx[k++] = b + 1;
            idx[k++] = a + 2; idx[k++] = b + 2; idx[k++] = b + 1;
        }
        SDL_RenderGeometry(g_ren, NULL, verts, (WAVE_SEGS + 1) * 3, idx, k);
    }

    for (int i = 0; i < PARTICLE_MAX; i++) {
        Particle *p = &g_parts[i];
        p->x += p->vx * dt;
        p->y += (p->vy + sinf(g_wave_t * 0.9f + p->phase) * 10.0f) * dt;
        if (p->x > LOGICAL_W + 40.0f || p->y < -40.0f) spawn_particle(p, false);
        float tw = 0.52f + 0.48f * sinf(g_wave_t * p->speed + p->phase);
        Uint8 a = (Uint8)(p->alpha * tw * bright * 255.0f);
        if (a < 4 || !g_icons[ICO_SPARK]) continue;
        SDL_SetTextureAlphaMod(g_icons[ICO_SPARK], a);
        SDL_FRect dr = { p->x - p->sz * 0.5f, p->y - p->sz * 0.5f, p->sz, p->sz };
        SDL_RenderCopyF(g_ren, g_icons[ICO_SPARK], NULL, &dr);
    }
    if (g_icons[ICO_SPARK]) SDL_SetTextureAlphaMod(g_icons[ICO_SPARK], 255);
}

static bool launch_external_video(const char *title, const char *url) {
    jf_report_playback(g_gb_item_id, g_gb_session, true);
    bool ok = false;
#ifdef _WIN32
    char mpv_path[448], ffplay_path[448], cmdline[2048];
    snprintf(mpv_path, sizeof(mpv_path), "%.*s\\mpv.exe", 380, g_exe_dir);
    snprintf(ffplay_path, sizeof(ffplay_path), "%.*s\\ffplay.exe", 380, g_exe_dir);

    bool has_mpv = (GetFileAttributesA(mpv_path) != INVALID_FILE_ATTRIBUTES);
    bool has_ffplay = (GetFileAttributesA(ffplay_path) != INVALID_FILE_ATTRIBUTES);

    if (has_mpv) {
        snprintf(cmdline, sizeof(cmdline),
            "\"%s\" --fs --gpu-api=d3d11 --hwdec=auto --osc=yes --keep-open=no --force-window=yes --no-terminal "
            "--http-header-fields=\"X-Emby-Token: %s\" --force-media-title=\"%s\" \"%s\"",
            mpv_path, g_cfg.access_token, title, url);
    } else if (has_ffplay) {
        snprintf(cmdline, sizeof(cmdline),
            "\"%s\" -fs -autoexit -window_title \"%s\" -headers \"X-Emby-Token: %s\r\n\" \"%s\"",
            ffplay_path, title, g_cfg.access_token, url);
    } else {
        snprintf(cmdline, sizeof(cmdline), "mpv --fs --gpu-api=d3d11 --hwdec=auto --osc=yes \"%s\"", url);
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    SDL_MinimizeWindow(g_win);
    if (CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_exe_dir, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        ok = true;
    }
    SDL_RestoreWindow(g_win);
    SDL_RaiseWindow(g_win);
#else
    pid_t pid = fork();
    if (pid == 0) {
        execlp("mpv", "mpv", "--fs", "--hwdec=auto", "--osc=yes", "--force-window=yes", url, (char *)NULL);
        execlp("dragonplayer", "dragonplayer", url, (char *)NULL);
        execlp("ffplay", "ffplay", "-fs", "-autoexit", url, (char *)NULL);
        _exit(127);
    } else if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
        ok = true;
    }
#endif
    jf_report_playback(g_gb_item_id, g_gb_session, false);
    if (!ok) {
        snprintf(g_toast, sizeof(g_toast), "%.150s", L(S_PLAYER_ERR));
        g_toast_t = 4.0f;
        play_sfx(SND_ERR);
    }
    return ok;
}

static SDL_Surface *load_rgba_surf(const char *rel) {
    char p[512];
    asset_path(p, sizeof(p), rel);
    return stb_load_surf_file(p);
}

static void build_gaia(void) {
    SDL_Surface *es = load_rgba_surf("visualizers/gaia_earth.png");
    if (es) {
        g_earth_w = es->w; g_earth_h = es->h;
        g_earth_rgb = (uint8_t *)malloc((size_t)g_earth_w * g_earth_h * 3);
        const uint8_t *sp = (const uint8_t *)es->pixels;
        for (int y = 0; y < g_earth_h; y++) {
            const uint8_t *row = sp + y * es->pitch;
            uint8_t *dst = g_earth_rgb + y * g_earth_w * 3;
            for (int x = 0; x < g_earth_w; x++) {
                dst[x * 3 + 0] = row[x * 4 + 0];
                dst[x * 3 + 1] = row[x * 4 + 1];
                dst[x * 3 + 2] = row[x * 4 + 2];
            }
        }
        SDL_FreeSurface(es);
    }
    SDL_Surface *cs = load_rgba_surf("visualizers/gaia_clouds.png");
    if (cs) {
        g_cloud_w = cs->w; g_cloud_h = cs->h;
        g_cloud_a = (uint8_t *)malloc((size_t)g_cloud_w * g_cloud_h);
        const uint8_t *sp = (const uint8_t *)cs->pixels;
        for (int y = 0; y < g_cloud_h; y++) {
            const uint8_t *row = sp + y * cs->pitch;
            uint8_t *dst = g_cloud_a + y * g_cloud_w;
            for (int x = 0; x < g_cloud_w; x++) dst[x] = row[x * 4 + 3];
        }
        SDL_FreeSurface(cs);
    }
    SDL_Surface *ss = load_rgba_surf("visualizers/gaia_specular.png");
    if (ss) {
        g_spec_w = ss->w; g_spec_h = ss->h;
        g_spec_m = (uint8_t *)malloc((size_t)g_spec_w * g_spec_h);
        const uint8_t *sp = (const uint8_t *)ss->pixels;
        for (int y = 0; y < g_spec_h; y++) {
            const uint8_t *row = sp + y * ss->pitch;
            uint8_t *dst = g_spec_m + y * g_spec_w;
            for (int x = 0; x < g_spec_w; x++) dst[x] = row[x * 4 + 0];
        }
        SDL_FreeSurface(ss);
    }
    SDL_Surface *cn = load_rgba_surf("visualizers/canyon_normalmap.png");
    if (cn) {
        g_canyon_w = cn->w; g_canyon_h = cn->h;
        g_canyon_nm = (uint8_t *)malloc((size_t)g_canyon_w * g_canyon_h * 3);
        const uint8_t *sp = (const uint8_t *)cn->pixels;
        for (int y = 0; y < g_canyon_h; y++) {
            const uint8_t *row = sp + y * cn->pitch;
            uint8_t *dst = g_canyon_nm + y * g_canyon_w * 3;
            for (int x = 0; x < g_canyon_w; x++) {
                dst[x * 3 + 0] = row[x * 4 + 0];
                dst[x * 3 + 1] = row[x * 4 + 1];
                dst[x * 3 + 2] = row[x * 4 + 2];
            }
        }
        SDL_FreeSurface(cn);
    }
    SDL_Surface *ir = load_rgba_surf("visualizers/lines_iridescent.png");
    if (ir) {
        g_irid_w = ir->w; g_irid_h = ir->h;
        g_irid_rgb = (uint8_t *)malloc((size_t)g_irid_w * g_irid_h * 3);
        const uint8_t *sp = (const uint8_t *)ir->pixels;
        for (int y = 0; y < g_irid_h; y++) {
            const uint8_t *row = sp + y * ir->pitch;
            uint8_t *dst = g_irid_rgb + y * g_irid_w * 3;
            for (int x = 0; x < g_irid_w; x++) {
                dst[x * 3 + 0] = row[x * 4 + 0];
                dst[x * 3 + 1] = row[x * 4 + 1];
                dst[x * 3 + 2] = row[x * 4 + 2];
            }
        }
        SDL_FreeSurface(ir);
    }
    char p[512];
    asset_path(p, sizeof(p), "visualizers/earth_disk.png");
    SDL_Surface *sd = stb_load_surf_file(p);
    if (sd) { g_sun_disk = SDL_CreateTextureFromSurface(g_ren, sd); SDL_FreeSurface(sd); }

    g_gaia_lut = (GaiaLutPx *)calloc((size_t)GAIA_SPH_SZ * GAIA_SPH_SZ, sizeof(GaiaLutPx));
    g_gaia_buf = (uint32_t *)calloc((size_t)GAIA_SPH_SZ * GAIA_SPH_SZ, sizeof(uint32_t));
    g_gaia_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, GAIA_SPH_SZ, GAIA_SPH_SZ);
    if (g_gaia_tex) SDL_SetTextureBlendMode(g_gaia_tex, SDL_BLENDMODE_BLEND);

    g_canyon_buf = (uint32_t *)calloc(320 * 180, sizeof(uint32_t));
    g_canyon_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, 320, 180);

    if (g_gaia_lut && g_earth_w > 0) {
        const float half = GAIA_SPH_SZ * 0.5f, rad = half - 4.0f, inv_r = 1.0f / rad;
        const float lx = -0.60f, ly = -0.26f, lz = 0.75f;
        const float hx = -0.35f, hy = -0.15f, hz = 0.92f;
        for (int py = 0; py < GAIA_SPH_SZ; py++) {
            float ny = ((float)py - half) * inv_r;
            float ny2 = ny * ny;
            if (ny2 >= 1.0f) continue;
            int my = (int)((asinf(ny) / 3.14159265f + 0.5f) * (float)(g_earth_h - 1));
            if (my < 0) my = 0;
            if (my >= g_earth_h) my = g_earth_h - 1;
            for (int px = 0; px < GAIA_SPH_SZ; px++) {
                float nx = ((float)px - half) * inv_r;
                float r2 = nx * nx + ny2;
                if (r2 >= 1.0f) continue;
                float nz = sqrtf(1.0f - r2);
                float edge = sqrtf(r2);
                float aa = (edge > 0.985f) ? ((1.0f - edge) / 0.015f) : 1.0f;
                float ndl = nx * lx + ny * ly + nz * lz;
                float lt = (ndl > 0.0f) ? (0.08f + 0.96f * ndl) : 0.04f;
                if (lt > 1.0f) lt = 1.0f;
                float ndh = nx * hx + ny * hy + nz * hz;
                float spv = (ndh > 0.0f && ndl > 0.0f) ? powf(ndh, 12.0f) : 0.0f;
                float rim = powf(1.0f - nz, 2.7f) * (0.35f + 0.65f * clamp01(ndl + 0.4f));
                GaiaLutPx *lp = &g_gaia_lut[py * GAIA_SPH_SZ + px];
                int u = (int)((atan2f(nx, nz) / 6.2831853f + 0.5f) * (float)g_earth_w);
                lp->u = (uint16_t)(u & (g_earth_w - 1));
                lp->v = (uint16_t)my;
                lp->aa = (uint8_t)(aa * 255.0f);
                lp->ndotl = (uint8_t)(lt * 255.0f);
                lp->spec = (uint8_t)(clamp01(spv) * 255.0f);
                lp->rim = (uint8_t)(clamp01(rim) * 255.0f);
                lp->valid = 1;
            }
        }
    }
}

static void render_real_gaia(float t) {
    if (!g_gaia_tex || !g_gaia_lut || !g_gaia_buf || !g_earth_rgb) return;
    int spin = (int)(t * 14.0f) & (g_earth_w - 1);
    int cspin = (int)(t * 19.5f) & (g_cloud_w > 0 ? g_cloud_w - 1 : 0);
    for (int i = 0; i < GAIA_SPH_SZ * GAIA_SPH_SZ; i++) {
        const GaiaLutPx *lp = &g_gaia_lut[i];
        if (!lp->valid) { g_gaia_buf[i] = 0; continue; }
        int eu = (lp->u + spin) & (g_earth_w - 1);
        const uint8_t *er = g_earth_rgb + ((int)lp->v * g_earth_w + eu) * 3;
        int br = er[0], bg = er[1], bb = er[2];
        if (g_spec_m && lp->spec > 2) {
            int su = (eu * g_spec_w) / g_earth_w;
            int sv = ((int)lp->v * g_spec_h) / g_earth_h;
            int sm = g_spec_m[sv * g_spec_w + su];
            int gl = (lp->spec * sm) >> 9;
            br += gl; bg += gl + (gl >> 3); bb += gl + (gl >> 2);
        }
        if (g_cloud_a && g_cloud_w > 0) {
            int cu = (lp->u + cspin) & (g_cloud_w - 1);
            int ca = g_cloud_a[(int)lp->v * g_cloud_w + cu];
            br += ((245 - br) * ca) >> 8;
            bg += ((249 - bg) * ca) >> 8;
            bb += ((255 - bb) * ca) >> 8;
        }
        int lt = lp->ndotl, rm = lp->rim;
        int rr = ((br * lt) >> 8) + ((56 * rm) >> 8);
        int gg = ((bg * lt) >> 8) + ((148 * rm) >> 8);
        int bl = ((bb * lt) >> 8) + ((255 * rm) >> 8);
        if (rr > 255) rr = 255;
        if (gg > 255) gg = 255;
        if (bl > 255) bl = 255;
        g_gaia_buf[i] = ((uint32_t)lp->aa << 24) | ((uint32_t)bl << 16) | ((uint32_t)gg << 8) | (uint32_t)rr;
    }
    SDL_UpdateTexture(g_gaia_tex, NULL, g_gaia_buf, GAIA_SPH_SZ * 4);
}

static void render_real_canyon(float t) {
    if (!g_canyon_tex || !g_canyon_buf || !g_canyon_nm) return;
    static const float kCanyonCol[4][9] = {
        { 0.9f, 1.3f, 4.4f,  0.35f, 0.05f, 0.00f,  1.00f, 0.40f, 0.00f },
        { 2.6f, 5.8f, 2.3f,  0.46f, 0.45f, 0.80f,  1.00f, 1.00f, 0.80f },
        { 2.8f, 1.6f, 1.13f, 0.00f, 0.20f, 0.30f,  0.78f, 0.44f, 0.69f },
        { 4.5f, 3.9f, 1.07f, 0.08f, 0.02f, 0.04f,  0.90f, 0.35f, 0.12f }
    };
    float cyc = fmodf(t * 0.08f, 4.0f);
    int p0 = (int)cyc & 3, p1 = (p0 + 1) & 3;
    float f = cyc - floorf(cyc);
    float cr = kCanyonCol[p0][0] + (kCanyonCol[p1][0] - kCanyonCol[p0][0]) * f;
    float cg = kCanyonCol[p0][1] + (kCanyonCol[p1][1] - kCanyonCol[p0][1]) * f;
    float cb = kCanyonCol[p0][2] + (kCanyonCol[p1][2] - kCanyonCol[p0][2]) * f;
    float fr = kCanyonCol[p0][3] + (kCanyonCol[p1][3] - kCanyonCol[p0][3]) * f;
    float fg = kCanyonCol[p0][4] + (kCanyonCol[p1][4] - kCanyonCol[p0][4]) * f;
    float fb = kCanyonCol[p0][5] + (kCanyonCol[p1][5] - kCanyonCol[p0][5]) * f;

    const int W = 320, H = 180;
    const float horiz = 72.0f;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            float u = ((float)x / (float)W - 0.5f) * 2.0f;
            if (y < (int)horiz) {
                float k = (float)y / horiz;
                int rr = (int)(clamp01(fr * (0.25f + 0.85f * k)) * 255.0f);
                int gg = (int)(clamp01(fg * (0.25f + 0.85f * k)) * 255.0f);
                int bb = (int)(clamp01(fb * (0.25f + 0.85f * k) + 0.08f * (1.0f - k)) * 255.0f);
                g_canyon_buf[y * W + x] = 0xFF000000u | ((uint32_t)bb << 16) | ((uint32_t)gg << 8) | (uint32_t)rr;
            } else {
                float dy = (float)(y - (int)horiz) + 2.5f;
                float z = 110.0f / dy;
                float wx = u * z * 1.15f + sinf(t * 0.45f + z * 0.08f) * 1.4f;
                float wz = z + t * 9.0f;
                int tx = ((int)(wx * 18.0f)) & (g_canyon_w - 1);
                int ty = ((int)(wz * 18.0f)) & (g_canyon_h - 1);
                const uint8_t *nm = g_canyon_nm + (ty * g_canyon_w + tx) * 3;
                float nx = ((float)nm[0] / 127.5f) - 1.0f;
                float ny = ((float)nm[1] / 127.5f) - 1.0f;
                float nz = ((float)nm[2] / 127.5f) - 1.0f;
                float valley = fabsf(u);
                float wall = clamp01(valley * 1.55f);
                float ndl = clamp01(nx * -0.55f + ny * 0.65f + nz * 0.52f);
                float shade = (0.14f + 0.72f * ndl) * (0.35f + 0.85f * wall);
                float fog = clamp01(z * 0.022f);
                float r = clamp01((cr * 0.24f * shade) * (1.0f - fog) + fr * fog);
                float g = clamp01((cg * 0.24f * shade) * (1.0f - fog) + fg * fog);
                float b = clamp01((cb * 0.24f * shade) * (1.0f - fog) + fb * fog);
                g_canyon_buf[y * W + x] = 0xFF000000u | ((uint32_t)(b * 255.0f) << 16) | ((uint32_t)(g * 255.0f) << 8) | (uint32_t)(r * 255.0f);
            }
        }
    }
    SDL_UpdateTexture(g_canyon_tex, NULL, g_canyon_buf, W * 4);
}

static void load_assets(void) {
    static const char *kIcoRel[ICO_COUNT] = {
        "icons/xmb/cat_network.png", "icons/xmb/icon_play_circle.png", "icons/xmb/cat_movies.png",
        "icons/xmb/cat_tvshows.png", "icons/xmb/cat_music.png", "icons/xmb/cat_settings.png",
        "icons/xmb/icon_folder.png", "icons/xmb/icon_refresh.png", "icons/xmb/icon_auth.png",
        "icons/xmb/icon_wrench.png", "icons/xmb/icon_sound_settings.png", "icons/xmb/icon_video_settings.png",
        "icons/xmb/icon_power.png", "icons/ui/jellyfin_logo.png", "icons/ui/particle_spark.png",
        "icons/ui/btn_cross.png", "icons/ui/btn_circle.png", "icons/ui/btn_triangle.png",
        "icons/ui/gameboot_logo.png"
    };
    char p[512];
    for (int i = 0; i < ICO_COUNT; i++) {
        asset_path(p, sizeof(p), kIcoRel[i]);
        SDL_Surface *s = stb_load_surf_file(p);
        if (s) { g_icons[i] = SDL_CreateTextureFromSurface(g_ren, s); SDL_FreeSurface(s); }
    }
    static const char *kSndRel[SND_COUNT] = {
        "sounds/snd_cursor.wav", "sounds/snd_decide.wav", "sounds/snd_cancel.wav",
        "sounds/snd_category_decide.wav", "sounds/snd_option.wav", "sounds/snd_system_ok.wav",
        "sounds/snd_system_ng.wav", "sounds/snd_error.wav"
    };
    for (int i = 0; i < SND_COUNT; i++) { asset_path(p, sizeof(p), kSndRel[i]); g_sfx[i] = pc_load_wav(p); }
    asset_path(p, sizeof(p), "sounds/coldboot.wav"); g_coldboot_sfx = pc_load_wav(p);
    asset_path(p, sizeof(p), "sounds/gameboot.wav"); g_gameboot_sfx = pc_load_wav(p);

    int rs[6] = { 28, 32, 36, 40, 46, 88 };
    int bs[4] = { 34, 38, 42, 46 };
    int ls[4] = { 26, 30, 34, 40 };
    asset_path(p, sizeof(p), "fonts/xmb_regular.ttf");
    for (int i = 0; i < 6; i++) g_fnt_reg[i] = TTF_OpenFont(p, rs[i]);
    asset_path(p, sizeof(p), "fonts/xmb_bold.ttf");
    for (int i = 0; i < 4; i++) g_fnt_bold[i] = TTF_OpenFont(p, bs[i]);
    asset_path(p, sizeof(p), "fonts/xmb_light.ttf");
    for (int i = 0; i < 4; i++) g_fnt_light[i] = TTF_OpenFont(p, ls[i]);
}

static char *rec_field_ptr(size_t *max_len) {
    if (g_rec_sel == 0) { *max_len = sizeof(g_cfg.server_url) - 1; return g_cfg.server_url; }
    if (g_rec_sel == 1) { *max_len = sizeof(g_cfg.username) - 1; return g_cfg.username; }
    if (g_rec_sel == 2) { *max_len = sizeof(g_cfg.password) - 1; return g_cfg.password; }
    *max_len = 0;
    return NULL;
}

static void enter_after_warning(void) {
    if (g_coldboot_sfx) { pc_free_wav(g_coldboot_sfx); g_coldboot_sfx = NULL; }
    if (!g_cfg.first_boot_done) { g_screen = SCR_RECOVERY; g_rec_first = true; }
    else { g_screen = SCR_XMB; connect_and_sync(); }
}

int main(int argc, char **argv) {
    bool fullscreen = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--fullscreen") == 0 || strcmp(argv[i], "-f") == 0) fullscreen = true;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) return 1;
    init_paths();
    cfg_load();
    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_curl = curl_easy_init();
    TTF_Init();
    SDL_AudioSpec want;
    memset(&want, 0, sizeof(want));
    want.freq = 48000;
    want.format = AUDIO_S16LSB;
    want.channels = 2;
    want.samples = 1024;
    want.callback = pc_audio_cb;
    g_audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (g_audio_dev) SDL_PauseAudioDevice(g_audio_dev, 0);

    if (SDL_NumJoysticks() > 0 && SDL_IsGameController(0)) g_pad = SDL_GameControllerOpen(0);

    Uint32 wflags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
    if (fullscreen) wflags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    g_win = SDL_CreateWindow("JellyXMB 1080p", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720, wflags);
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g_ren) g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE);
    SDL_RenderSetLogicalSize(g_ren, LOGICAL_W, LOGICAL_H);

    load_assets();
    build_gaia();
    g_tgt_pal = target_palette();
    g_cur_pal = g_tgt_pal;
    refresh_clock();
    for (int i = 0; i < PARTICLE_MAX; i++) spawn_particle(&g_parts[i], true);
    populate_static();

    pc_play_wav(g_coldboot_sfx);

    bool running = true;
    Uint64 last_ticks = SDL_GetPerformanceCounter();
    double freq = (double)SDL_GetPerformanceFrequency();

    while (running) {
        g_frame_tick++;
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - last_ticks) / freq);
        last_ticks = now;
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.05f) dt = 0.05f;
        g_phase_t += dt;
        g_wave_t += dt;
        if (g_toast_t > 0.0f) g_toast_t -= dt;
        if (++g_clock_tick >= 60) { g_clock_tick = 0; refresh_clock(); }
        if (++g_pal_tick >= 600) { g_pal_tick = 0; g_tgt_pal = target_palette(); }
        if (g_poster_deb > 0 && --g_poster_deb == 0) refresh_poster_now();

        float lk = clamp01(dt * 4.0f);
        g_cur_pal.tr += (g_tgt_pal.tr - g_cur_pal.tr) * lk; g_cur_pal.tg += (g_tgt_pal.tg - g_cur_pal.tg) * lk; g_cur_pal.tb += (g_tgt_pal.tb - g_cur_pal.tb) * lk;
        g_cur_pal.br += (g_tgt_pal.br - g_cur_pal.br) * lk; g_cur_pal.bg += (g_tgt_pal.bg - g_cur_pal.bg) * lk; g_cur_pal.bb += (g_tgt_pal.bb - g_cur_pal.bb) * lk;
        g_cur_pal.wr += (g_tgt_pal.wr - g_cur_pal.wr) * lk; g_cur_pal.wg += (g_tgt_pal.wg - g_cur_pal.wg) * lk; g_cur_pal.wb += (g_tgt_pal.wb - g_cur_pal.wb) * lk;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { running = false; break; }
            if (ev.type == SDL_TEXTINPUT && g_screen == SCR_RECOVERY && g_rec_editing) {
                size_t ml = 0;
                char *fp = rec_field_ptr(&ml);
                if (fp && strlen(fp) + strlen(ev.text.text) < ml) {
                    strcat(fp, ev.text.text);
                    g_cfg.access_token[0] = g_cfg.user_id[0] = '\0';
                }
                continue;
            }

            SDL_Keycode k = SDLK_UNKNOWN;
            if (ev.type == SDL_KEYDOWN) k = ev.key.keysym.sym;
            else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  k = SDLK_LEFT; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: k = SDLK_RIGHT; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_UP:    k = SDLK_UP; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  k = SDLK_DOWN; break;
                    case SDL_CONTROLLER_BUTTON_A:          k = SDLK_RETURN; break;
                    case SDL_CONTROLLER_BUTTON_B:          k = SDLK_ESCAPE; break;
                    case SDL_CONTROLLER_BUTTON_Y:          k = SDLK_F5; break;
                    case SDL_CONTROLLER_BUTTON_X:          k = SDLK_s; break;
                    default: break;
                }
            }
            if (k == SDLK_UNKNOWN) continue;

            if (k == SDLK_F11) {
                fullscreen = !fullscreen;
                SDL_SetWindowFullscreen(g_win, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                continue;
            }
            if (g_screen == SCR_RECOVERY && g_rec_editing) {
                if (k == SDLK_RETURN || k == SDLK_ESCAPE) {
                    g_rec_editing = false; SDL_StopTextInput(); play_sfx(SND_DECIDE);
                } else if (k == SDLK_BACKSPACE) {
                    size_t ml = 0; char *fp = rec_field_ptr(&ml);
                    if (fp) { size_t l = strlen(fp); if (l > 0) fp[l - 1] = '\0'; }
                }
                continue;
            }

            bool confirm = (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE || k == SDLK_x);
            bool back = (k == SDLK_ESCAPE || k == SDLK_BACKSPACE || k == SDLK_c);

            if (g_screen == SCR_COLDBOOT && g_phase_t > 1.2f && confirm) { g_screen = SCR_WARNING; g_phase_t = 0.0f; }
            else if (g_screen == SCR_WARNING && g_phase_t > 0.8f && confirm) { play_sfx(SND_DECIDE); enter_after_warning(); }
            else if (g_screen == SCR_RECOVERY) {
                if (k == SDLK_UP) { g_rec_sel = (g_rec_sel + 5) % 6; play_sfx(SND_CURSOR); }
                else if (k == SDLK_DOWN) { g_rec_sel = (g_rec_sel + 1) % 6; play_sfx(SND_CURSOR); }
                else if (g_rec_sel == 3 && (k == SDLK_LEFT || k == SDLK_RIGHT)) {
                    g_lang_idx = (k == SDLK_RIGHT) ? ((g_lang_idx + 1) % PC_LANG_COUNT) : ((g_lang_idx + PC_LANG_COUNT - 1) % PC_LANG_COUNT);
                    snprintf(g_cfg.language, sizeof(g_cfg.language), "%s", kPcLangCodes[g_lang_idx]);
                    cfg_save(); populate_static(); play_sfx(SND_CURSOR);
                } else if (confirm) {
                    play_sfx(SND_DECIDE);
                    if (g_rec_sel <= 2) { g_rec_editing = true; SDL_StartTextInput(); }
                    else if (g_rec_sel == 3) {
                        g_lang_idx = (g_lang_idx + 1) % PC_LANG_COUNT;
                        snprintf(g_cfg.language, sizeof(g_cfg.language), "%s", kPcLangCodes[g_lang_idx]);
                        cfg_save(); populate_static();
                    } else if (g_rec_sel == 4) {
                        if (jf_ping() && (!g_cfg.username[0] || jf_auth())) {
                            g_cfg.first_boot_done = true; cfg_save(); play_sfx(SND_OK); g_screen = SCR_XMB; connect_and_sync();
                        } else {
                            play_sfx(SND_NG); g_rec_err = true; snprintf(g_rec_fb, sizeof(g_rec_fb), "Error: %.120s", g_last_err);
                        }
                    } else if (g_rec_sel == 5) {
                        g_cfg.first_boot_done = true; cfg_save(); g_screen = SCR_XMB; connect_and_sync();
                    }
                } else if (back && !g_rec_first) { play_sfx(SND_CANCEL); g_screen = SCR_XMB; }
            } else if (g_screen == SCR_XMB) {
                if (k == SDLK_LEFT && g_active_cat > 0) { g_active_cat--; g_item_scroll = (float)g_sel_item[g_active_cat]; play_sfx(SND_CURSOR); schedule_poster(); }
                else if (k == SDLK_RIGHT && g_active_cat < 5) { g_active_cat++; g_item_scroll = (float)g_sel_item[g_active_cat]; play_sfx(SND_CURSOR); schedule_poster(); }
                else if (k == SDLK_UP && g_sel_item[g_active_cat] > 0) { g_sel_item[g_active_cat]--; play_sfx(SND_CURSOR); schedule_poster(); }
                else if (k == SDLK_DOWN && g_sel_item[g_active_cat] + 1 < g_item_cnt[g_active_cat]) { g_sel_item[g_active_cat]++; play_sfx(SND_CURSOR); schedule_poster(); }
                else if (k == SDLK_d || k == SDLK_F5) { play_sfx(SND_OPTION); connect_and_sync(); }
                else if (back && g_nav_parent[g_active_cat][0] && g_view_id[g_active_cat][0]) {
                    play_sfx(SND_CANCEL);
                    g_nav_parent[g_active_cat][0] = '\0';
                    g_item_cnt[g_active_cat] = load_cat_items(g_active_cat, g_view_id[g_active_cat]);
                    g_sel_item[g_active_cat] = 0; g_item_scroll = 0.0f;
                    schedule_poster();
                } else if (confirm) {
                    int idx = g_sel_item[g_active_cat];
                    if (g_active_cat == 0) {
                        if (idx == 0) { play_sfx(SND_CAT_DECIDE); connect_and_sync(); }
                        else if (idx == 1) { play_sfx(SND_CAT_DECIDE); g_rec_first = false; g_rec_sel = 0; g_screen = SCR_RECOVERY; }
                        else if (idx == 3) { play_sfx(SND_DECIDE); running = false; }
                    } else if (g_active_cat == 5) {
                        play_sfx(SND_DECIDE);
                        if (idx == 0) { g_lang_idx = (g_lang_idx + 1) % PC_LANG_COUNT; snprintf(g_cfg.language, sizeof(g_cfg.language), "%s", kPcLangCodes[g_lang_idx]); }
                        else if (idx == 1) { g_cfg.theme_mode = (g_cfg.theme_mode + 1) % PC_THEME_COUNT; g_tgt_pal = target_palette(); }
                        else if (idx == 2) g_cfg.enable_sounds = !g_cfg.enable_sounds;
                        else if (idx == 3) g_cfg.prefer_direct_play = !g_cfg.prefer_direct_play;
                        else if (idx == 4) { int m = g_cfg.max_video_bitrate / 1000000; g_cfg.max_video_bitrate = (m >= 20 ? 4 : m + 4) * 1000000; }
                        cfg_save(); populate_static();
                    } else if (g_item_cnt[g_active_cat] > 0) {
                        PcItem *it = &g_items[g_active_cat][idx];
                        if (it->type == 1 || it->type == 2) {
                            play_sfx(SND_DECIDE);
                            snprintf(g_gb_title, sizeof(g_gb_title), "%.95s", it->name);
                            snprintf(g_gb_item_id, sizeof(g_gb_item_id), "%.39s", it->id);
                            jf_resolve_playback(it, g_gb_url, sizeof(g_gb_url), g_gb_session, sizeof(g_gb_session), &g_gb_dp);
                            g_screen = SCR_GAMEBOOT; g_phase_t = 0.0f;
                            pc_play_wav(g_gameboot_sfx);
                        } else if (it->type == 3) {
                            play_sfx(SND_DECIDE);
                            snprintf(g_mus_title, sizeof(g_mus_title), "%.95s", it->name);
                            snprintf(g_mus_sub, sizeof(g_mus_sub), "%.63s", it->subtitle);
                            g_mus_t = 0.0f; g_screen = SCR_MUSIC;
                        } else {
                            play_sfx(SND_CAT_DECIDE);
                            char pid[40];
                            snprintf(pid, sizeof(pid), "%.39s", it->id);
                            int n = load_cat_items(g_active_cat, pid);
                            if (n > 0) {
                                snprintf(g_nav_parent[g_active_cat], sizeof(g_nav_parent[g_active_cat]), "%s", pid);
                                g_item_cnt[g_active_cat] = n;
                                g_sel_item[g_active_cat] = 0; g_item_scroll = 0.0f;
                                schedule_poster();
                            } else {
                                snprintf(g_toast, sizeof(g_toast), "%.150s", L(S_EMPTY_DIR));
                                g_toast_t = 2.5f;
                            }
                        }
                    }
                }
            } else if (g_screen == SCR_MUSIC) {
                if (back) { play_sfx(SND_CANCEL); g_screen = SCR_XMB; }
                else if (k == SDLK_RIGHT || k == SDLK_s) { g_mus_vis = (g_mus_vis + 1) % 3; play_sfx(SND_CURSOR); }
                else if (k == SDLK_LEFT) { g_mus_vis = (g_mus_vis + 2) % 3; play_sfx(SND_CURSOR); }
            }
        }

        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
        SDL_RenderClear(g_ren);

        if (g_screen == SCR_COLDBOOT) {
            if (g_phase_t >= 4.4f) { g_screen = SCR_WARNING; g_phase_t = 0.0f; }
            float bgf = clamp01(g_phase_t / 1.1f);
            float lin = clamp01((g_phase_t - 0.6f) / 1.1f);
            float lout = clamp01((4.4f - g_phase_t) / 0.85f);
            draw_ps3_bg(dt, bgf);
            Uint8 a = (Uint8)(lin * lout * 225.0f);
            if (g_icons[ICO_JELLYFIN]) {
                SDL_SetTextureAlphaMod(g_icons[ICO_JELLYFIN], a);
                SDL_Rect r = { LOGICAL_W / 2 - 240, LOGICAL_H / 2 - 58 + (int)((1.0f - lin) * 14.0f), 112, 112 };
                SDL_RenderCopy(g_ren, g_icons[ICO_JELLYFIN], NULL, &r);
                SDL_SetTextureAlphaMod(g_icons[ICO_JELLYFIN], 255);
            }
            draw_text_cached(g_fnt_reg[5], LOGICAL_W / 2 - 102, LOGICAL_H / 2 - 48 + (int)((1.0f - lin) * 14.0f), (SDL_Color){ 245, 250, 255, a }, "JellyXMB", false);
        } else if (g_screen == SCR_WARNING) {
            if (g_phase_t >= 4.8f) enter_after_warning();
            float a = clamp01(g_phase_t / 0.65f) * clamp01((4.8f - g_phase_t) / 0.65f);
            draw_ps3_bg(dt, 0.42f);
            SDL_SetRenderDrawColor(g_ren, 0, 4, 12, 175);
            SDL_Rect full = { 0, 0, LOGICAL_W, LOGICAL_H };
            SDL_RenderFillRect(g_ren, &full);
            SDL_SetRenderDrawColor(g_ren, 220, 232, 255, (Uint8)(a * 95.0f));
            SDL_Rect l1 = { 280, 345, LOGICAL_W - 560, 2 }, l2 = { 280, 725, LOGICAL_W - 560, 2 };
            SDL_RenderFillRect(g_ren, &l1); SDL_RenderFillRect(g_ren, &l2);
            draw_text_cached(g_fnt_reg[4], LOGICAL_W / 2, 240, (SDL_Color){ 245, 250, 255, (Uint8)(a * 225.0f) }, "JellyXMB", true);
            draw_text_cached(g_fnt_reg[2], LOGICAL_W / 2, 465, (SDL_Color){ 240, 244, 252, (Uint8)(a * 240.0f) }, "WARNING: The developer of this client does not condone piracy.", true);
            draw_text_cached(g_fnt_reg[2], LOGICAL_W / 2, 525, (SDL_Color){ 240, 244, 252, (Uint8)(a * 240.0f) }, "However, you are legally warned that you are about to enjoy this app way too much.", true);
            draw_text_cached(g_fnt_light[2], LOGICAL_W / 2, 835, (SDL_Color){ 205, 220, 245, (Uint8)(a * 210.0f) }, L(S_PRESS_CONT), true);
        } else if (g_screen == SCR_RECOVERY) {
            SDL_SetRenderDrawColor(g_ren, 6, 7, 10, 255);
            SDL_Rect full = { 0, 0, LOGICAL_W, LOGICAL_H };
            SDL_RenderFillRect(g_ren, &full);
            draw_text_cached(g_fnt_bold[3], 110, 76, (SDL_Color){ 240, 244, 252, 255 }, L(S_REC_TITLE), false);
            SDL_SetRenderDrawColor(g_ren, 150, 158, 172, 180);
            SDL_Rect sep = { 110, 146, LOGICAL_W - 220, 2 };
            SDL_RenderFillRect(g_ren, &sep);
            draw_text_cached(g_fnt_reg[1], 110, 174, (SDL_Color){ 168, 178, 195, 255 }, L(S_REC_SUB), false);
            char rows[6][256];
            snprintf(rows[0], 256, "%.48s  %.160s%s", L(S_REC_URL), g_cfg.server_url, (g_rec_editing && g_rec_sel == 0) ? "_" : "");
            snprintf(rows[1], 256, "%.48s  %.64s%s", L(S_REC_USER), g_cfg.username[0] ? g_cfg.username : L(S_REC_NONE), (g_rec_editing && g_rec_sel == 1) ? "_" : "");
            snprintf(rows[2], 256, "%.48s  %s%s", L(S_REC_PASS), g_cfg.password[0] ? "********" : L(S_REC_NONE), (g_rec_editing && g_rec_sel == 2) ? "_" : "");
            snprintf(rows[3], 256, "%.48s  < %s >", L(S_REC_LANG), kPcLangNames[g_lang_idx]);
            snprintf(rows[4], 256, "%.120s", L(S_REC_TEST));
            snprintf(rows[5], 256, "%.120s", L(S_REC_CONT));
            for (int i = 0; i < 6; i++) {
                int y = 266 + i * 94;
                if (i == g_rec_sel) {
                    SDL_SetRenderDrawColor(g_ren, 255, 255, 255, 38);
                    SDL_Rect hl = { 110, y - 14, LOGICAL_W - 220, 72 };
                    SDL_RenderFillRect(g_ren, &hl);
                }
                draw_text_cached(i == g_rec_sel ? g_fnt_bold[1] : g_fnt_reg[2], 145, y,
                                 i == g_rec_sel ? (SDL_Color){ 255, 255, 255, 255 } : (SDL_Color){ 185, 194, 210, 255 }, rows[i], false);
            }
            if (g_rec_fb[0]) draw_text_cached(g_fnt_reg[1], 110, LOGICAL_H - 156, g_rec_err ? (SDL_Color){ 255, 130, 130, 255 } : (SDL_Color){ 135, 235, 165, 255 }, g_rec_fb, false);
            draw_text_cached(g_fnt_reg[0], 110, LOGICAL_H - 86, (SDL_Color){ 160, 175, 198, 220 }, L(S_REC_HINT), false);
        } else if (g_screen == SCR_XMB) {
            float ce = (float)g_active_cat - g_cat_scroll;
            g_cat_scroll = fabsf(ce) < 0.001f ? (float)g_active_cat : (g_cat_scroll + ce * clamp01(dt * 12.0f));
            float ty = g_item_cnt[g_active_cat] > 0 ? (float)g_sel_item[g_active_cat] : 0.0f;
            float ie = ty - g_item_scroll;
            g_item_scroll = fabsf(ie) < 0.001f ? ty : (g_item_scroll + ie * clamp01(dt * 13.0f));

            draw_ps3_bg(dt, 1.0f);
            if (g_icons[ICO_JELLYFIN]) { SDL_Rect r = { 52, 26, 56, 56 }; SDL_RenderCopy(g_ren, g_icons[ICO_JELLYFIN], NULL, &r); }
            draw_text_cached(g_fnt_reg[4], 122, 28, (SDL_Color){ 245, 250, 255, 232 }, "JellyXMB", false);
            draw_text_cached(g_fnt_reg[1], 304, 38, (SDL_Color){ 185, 222, 255, 215 }, g_connected ? g_srv_name : L(S_OFFLINE), false);
            draw_text_cached(g_fnt_reg[2], LOGICAL_W - 280, 36, (SDL_Color){ 235, 244, 255, 232 }, g_clock_str, false);

            const char *clabs[6] = { L(S_CAT_SERVER), L(S_CAT_RESUME), L(S_CAT_MOVIES), L(S_CAT_TV), L(S_CAT_MUSIC), L(S_CAT_SETTINGS) };
            for (int i = 0; i < 6; i++) {
                float cx = 370.0f + ((float)i - g_cat_scroll) * 264.0f;
                if (cx < -160.0f || cx > LOGICAL_W + 160.0f) continue;
                float d = fabsf((float)i - g_cat_scroll);
                float f = d < 1.0f ? (1.0f - d) : 0.0f;
                f = f * f * (3.0f - 2.0f * f);
                float sz = 104.0f + 62.0f * f;
                if (g_icons[i]) {
                    SDL_SetTextureAlphaMod(g_icons[i], (Uint8)(135.0f + 120.0f * f));
                    SDL_FRect dr = { cx - sz * 0.5f, 224.0f - sz * 0.5f, sz, sz };
                    SDL_RenderCopyF(g_ren, g_icons[i], NULL, &dr);
                    SDL_SetTextureAlphaMod(g_icons[i], 255);
                }
                if (f > 0.08f) draw_text_cached(g_fnt_bold[1], (int)cx, 316, (SDL_Color){ 255, 255, 255, (Uint8)(f * 255.0f) }, clabs[i], true);
            }

            float fy = 510.0f;
            if (g_item_cnt[g_active_cat] == 0) {
                draw_text_cached(g_fnt_reg[2], 322, (int)fy - 18, (SDL_Color){ 215, 232, 250, 200 }, g_connected ? L(S_NO_ITEMS) : L(S_CONNECT_FIRST), false);
            } else {
                float pulse = 0.5f + 0.5f * sinf(g_wave_t * 2.7f);
                SDL_SetRenderDrawColor(g_ren, 255, 255, 255, (Uint8)(24.0f + pulse * 12.0f));
                SDL_Rect bar = { 286, (int)fy - 54, 912, 108 };
                SDL_RenderFillRect(g_ren, &bar);
                for (int i = 0; i < g_item_cnt[g_active_cat]; i++) {
                    float y = fy + ((float)i - g_item_scroll) * 122.0f;
                    if (y < 352.0f || y > LOGICAL_H - 104.0f) continue;
                    float rd = fabsf((float)i - g_item_scroll);
                    float rf = rd < 1.0f ? (1.0f - rd) : 0.0f;
                    rf = rf * rf * (3.0f - 2.0f * rf);
                    bool sel = (i == g_sel_item[g_active_cat]);
                    PcItem *it = &g_items[g_active_cat][i];
                    IconId ri = ICO_FOLDER;
                    if (g_active_cat == 0) ri = (i == 0 ? ICO_REFRESH : (i == 1 ? ICO_WRENCH : (i == 2 ? ICO_AUTH : ICO_POWER)));
                    else if (g_active_cat == 5) ri = (i == 0 ? ICO_NETWORK : (i == 1 ? ICO_SETTINGS : (i == 2 ? ICO_SOUND : (i == 3 ? ICO_VIDEO : ICO_WRENCH))));
                    else if (it->type == 1 || it->type == 2) ri = ICO_MOVIES;
                    else if (it->type == 3) ri = ICO_MUSIC;
                    if (g_icons[ri]) {
                        float isz = 64.0f + 22.0f * rf;
                        SDL_SetTextureAlphaMod(g_icons[ri], (Uint8)(145.0f + 110.0f * rf));
                        SDL_FRect ir = { 338.0f - isz * 0.5f, y - isz * 0.5f, isz, isz };
                        SDL_RenderCopyF(g_ren, g_icons[ri], NULL, &ir);
                        SDL_SetTextureAlphaMod(g_icons[ri], 255);
                    }
                    draw_text_cached(sel ? g_fnt_bold[2] : g_fnt_reg[2], 414, (int)y - 26, (SDL_Color){ 255, 255, 255, (Uint8)(172.0f + 83.0f * rf) }, it->name, false);
                    if (rf > 0.15f && it->subtitle[0])
                        draw_text_cached(g_fnt_reg[0], 414, (int)y + 18, (SDL_Color){ 195, 224, 255, (Uint8)(215.0f * rf) }, it->subtitle, false);
                }

                SDL_SetRenderDrawColor(g_ren, 4, 14, 28, 134);
                SDL_Rect card = { 1276, 336, 588, 630 };
                SDL_RenderFillRect(g_ren, &card);
                if (g_poster) {
                    int pw = 0, ph = 0; SDL_QueryTexture(g_poster, NULL, NULL, &pw, &ph);
                    float sc = fminf(368.0f / (float)pw, 380.0f / (float)ph);
                    SDL_FRect pr = { 1276.0f + (588.0f - pw * sc) * 0.5f, 360.0f + (380.0f - ph * sc) * 0.5f, pw * sc, ph * sc };
                    SDL_RenderCopyF(g_ren, g_poster, NULL, &pr);
                } else {
                    IconId fb = (g_active_cat == 0 ? ICO_JELLYFIN : (g_active_cat == 5 ? ICO_SETTINGS : (g_active_cat == 4 ? ICO_MUSIC : (g_active_cat == 3 ? ICO_TVSHOWS : ICO_MOVIES))));
                    if (g_icons[fb]) { SDL_Rect fr = { 1478, 444, 184, 184 }; SDL_RenderCopy(g_ren, g_icons[fb], NULL, &fr); }
                }
                PcItem *cur = &g_items[g_active_cat][g_sel_item[g_active_cat]];
                if (cur->overview[0]) {
                    char l1[44], l2[44];
                    snprintf(l1, sizeof(l1), "%.42s", cur->overview);
                    draw_text_cached(g_fnt_reg[0], 1310, 780, (SDL_Color){ 232, 240, 252, 232 }, l1, false);
                    if (strlen(cur->overview) > 42) {
                        snprintf(l2, sizeof(l2), "%.42s", cur->overview + 42);
                        draw_text_cached(g_fnt_reg[0], 1310, 822, (SDL_Color){ 232, 240, 252, 232 }, l2, false);
                    }
                }
            }

            SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 140);
            SDL_Rect bot = { 0, LOGICAL_H - 84, LOGICAL_W, 84 };
            SDL_RenderFillRect(g_ren, &bot);
            draw_text_cached(g_fnt_reg[1], 56, LOGICAL_H - 62, (SDL_Color){ 242, 246, 255, 240 }, L(S_HINT_BAR), false);
            if (g_toast_t > 0.0f && g_toast[0]) {
                SDL_SetRenderDrawColor(g_ren, 10, 28, 64, 225);
                SDL_Rect tb = { LOGICAL_W - 760, LOGICAL_H - 168, 712, 66 };
                SDL_RenderFillRect(g_ren, &tb);
                draw_text_cached(g_fnt_reg[1], LOGICAL_W - 732, LOGICAL_H - 152, (SDL_Color){ 255, 255, 255, 255 }, g_toast, false);
            }
        } else if (g_screen == SCR_GAMEBOOT) {
            if (g_phase_t >= 2.22f) {
                g_screen = SCR_XMB;
                launch_external_video(g_gb_title, g_gb_url);
                last_ticks = SDL_GetPerformanceCounter();
            } else if (g_phase_t < 0.50f) {
                float u = g_phase_t / 0.50f, inv = 1.0f - u;
                draw_ps3_bg(dt * 3.0f, inv * inv);
                SDL_SetRenderDrawColor(g_ren, 0, 0, 0, (Uint8)(u * u * 255.0f));
                SDL_Rect full = { 0, 0, LOGICAL_W, LOGICAL_H }; SDL_RenderFillRect(g_ren, &full);
                float fl = sinf(u * 3.14159265f);
                SDL_SetRenderDrawColor(g_ren, 240, 248, 255, (Uint8)(fl * 145.0f));
                int sw = (int)(LOGICAL_W * (0.25f + u * 0.95f));
                SDL_Rect st = { (LOGICAL_W - sw) / 2, LOGICAL_H / 2 - 2, sw, 4 }; SDL_RenderFillRect(g_ren, &st);
            } else {
                float sc = 1.0f, al = 0.0f;
                if (g_phase_t < 1.363f) { float u = (g_phase_t - 0.50f) / 0.863f, inv = 1.0f - u, e = 1.0f - inv * inv * inv; sc = 0.938f + 0.062f * e; al = e; }
                else if (g_phase_t < 1.720f) { sc = 1.0f; al = 1.0f; }
                else if (g_phase_t < 1.894f) { float u = (g_phase_t - 1.720f) / 0.174f, e = u * u; sc = 1.0f + 0.284f * e; al = 1.0f - e; }
                if (al > 0.004f && g_icons[ICO_GAMEBOOT]) {
                    int lw = 0, lh = 0; SDL_QueryTexture(g_icons[ICO_GAMEBOOT], NULL, NULL, &lw, &lh);
                    float dw = 920.0f * sc, dh = (920.0f * (float)lh / (float)lw) * sc;
                    SDL_SetTextureAlphaMod(g_icons[ICO_GAMEBOOT], (Uint8)(al * 255.0f));
                    SDL_FRect lr = { LOGICAL_W * 0.5f - dw * 0.5f, LOGICAL_H * 0.5f - dh * 0.5f - 36.0f, dw, dh };
                    SDL_RenderCopyF(g_ren, g_icons[ICO_GAMEBOOT], NULL, &lr);
                    SDL_SetTextureAlphaMod(g_icons[ICO_GAMEBOOT], 255);
                    draw_text_cached(g_fnt_light[2], LOGICAL_W / 2, LOGICAL_H / 2 + 120, (SDL_Color){ 226, 234, 246, (Uint8)(al * 200.0f) }, g_gb_title, true);
                }
            }
        } else if (g_screen == SCR_MUSIC) {
            g_mus_t += dt;
            if (g_mus_vis == 0) {
                SDL_SetRenderDrawColor(g_ren, 2, 5, 14, 255);
                SDL_Rect f = { 0, 0, LOGICAL_W, LOGICAL_H }; SDL_RenderFillRect(g_ren, &f);
                if (g_icons[ICO_SPARK]) {
                    for (int i = 0; i < PARTICLE_MAX; i++) {
                        Particle *p = &g_parts[i];
                        float tw = 0.45f + 0.55f * sinf(g_mus_t * p->speed + p->phase);
                        SDL_SetTextureAlphaMod(g_icons[ICO_SPARK], (Uint8)(tw * 195.0f));
                        SDL_FRect sr = { p->x, p->y, 10.0f + (i % 5) * 3.0f, 10.0f + (i % 5) * 3.0f };
                        SDL_RenderCopyF(g_ren, g_icons[ICO_SPARK], NULL, &sr);
                    }
                    SDL_SetTextureAlphaMod(g_icons[ICO_SPARK], 255);
                }
                if (g_sun_disk) {
                    SDL_SetTextureBlendMode(g_sun_disk, SDL_BLENDMODE_ADD);
                    SDL_SetTextureColorMod(g_sun_disk, 80, 165, 255);
                    SDL_SetTextureAlphaMod(g_sun_disk, 110);
                    SDL_Rect halo = { LOGICAL_W / 2 - 430, LOGICAL_H / 2 - 460, 860, 860 };
                    SDL_RenderCopy(g_ren, g_sun_disk, NULL, &halo);
                    SDL_SetTextureColorMod(g_sun_disk, 255, 232, 190);
                    SDL_SetTextureAlphaMod(g_sun_disk, 180);
                    SDL_Rect sun = { 210, 95, 260, 260 };
                    SDL_RenderCopy(g_ren, g_sun_disk, NULL, &sun);
                    SDL_SetTextureColorMod(g_sun_disk, 255, 255, 255);
                    SDL_SetTextureAlphaMod(g_sun_disk, 255);
                }
                render_real_gaia(g_mus_t);
                if (g_gaia_tex) {
                    SDL_Rect gr = { LOGICAL_W / 2 - 360, LOGICAL_H / 2 - 390, 720, 720 };
                    SDL_RenderCopy(g_ren, g_gaia_tex, NULL, &gr);
                }
            } else if (g_mus_vis == 1) {
                render_real_canyon(g_mus_t);
                if (g_canyon_tex) {
                    SDL_Rect cr = { 0, 0, LOGICAL_W, LOGICAL_H };
                    SDL_RenderCopy(g_ren, g_canyon_tex, NULL, &cr);
                }
                SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_ADD);
                for (int r = 0; r < 5; r++) {
                    SDL_SetRenderDrawColor(g_ren, 255, (Uint8)(140 + r * 22), (Uint8)(60 + r * 28), 150);
                    int prev_x = 0, prev_y = 490 + r * 42;
                    for (int s = 1; s <= 64; s++) {
                        int nx = (s * LOGICAL_W) / 64;
                        float wave = sinf(s * 0.24f + g_mus_t * (2.2f + r * 0.45f) + r) * (36.0f + r * 14.0f)
                                   + cosf(s * 0.11f - g_mus_t * 1.4f) * 22.0f;
                        int ny = 460 + r * 46 + (int)wave;
                        SDL_RenderDrawLine(g_ren, prev_x, prev_y, nx, ny);
                        SDL_RenderDrawLine(g_ren, prev_x, prev_y + 1, nx, ny + 1);
                        prev_x = nx; prev_y = ny;
                    }
                }
                SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
            } else {
                draw_ps3_bg(dt * 1.8f, 1.0f);
                if (g_irid_rgb && g_icons[ICO_SPARK]) {
                    SDL_SetTextureBlendMode(g_icons[ICO_SPARK], SDL_BLENDMODE_ADD);
                    for (int i = 0; i < PARTICLE_MAX; i++) {
                        Particle *p = &g_parts[i];
                        int ix = ((int)(p->x * 0.15f + g_mus_t * 30.0f)) & (g_irid_w - 1);
                        int iy = ((int)(p->y * 0.15f)) & (g_irid_h - 1);
                        const uint8_t *ic = g_irid_rgb + (iy * g_irid_w + ix) * 3;
                        SDL_SetTextureColorMod(g_icons[ICO_SPARK], ic[0], ic[1], ic[2]);
                        SDL_SetTextureAlphaMod(g_icons[ICO_SPARK], 175);
                        SDL_FRect dr = { p->x - p->sz, p->y - p->sz, p->sz * 2.0f, p->sz * 2.0f };
                        SDL_RenderCopyF(g_ren, g_icons[ICO_SPARK], NULL, &dr);
                    }
                    SDL_SetTextureColorMod(g_icons[ICO_SPARK], 255, 255, 255);
                    SDL_SetTextureAlphaMod(g_icons[ICO_SPARK], 255);
                    SDL_SetTextureBlendMode(g_icons[ICO_SPARK], SDL_BLENDMODE_BLEND);
                }
            }
            SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 155);
            SDL_Rect mb = { 0, LOGICAL_H - 148, LOGICAL_W, 148 }; SDL_RenderFillRect(g_ren, &mb);
            draw_text_cached(g_fnt_bold[2], 64, LOGICAL_H - 120, (SDL_Color){ 255, 255, 255, 255 }, g_mus_title, false);
            const char *vn[3] = { "Gaia HD (earth.qrc)", "Canyon (canyon.qrc)", "XMB Ribbons (lines.qrc)" };
            char info[192]; snprintf(info, sizeof(info), "%.48s   |   %s   |   %.80s", g_mus_sub, vn[g_mus_vis], L(S_VIS_HINT));
            draw_text_cached(g_fnt_reg[1], 64, LOGICAL_H - 64, (SDL_Color){ 185, 215, 255, 240 }, info, false);
        }

        SDL_RenderPresent(g_ren);
    }

    clear_poster();
    if (g_gaia_tex) SDL_DestroyTexture(g_gaia_tex);
    if (g_sun_disk) SDL_DestroyTexture(g_sun_disk);
    if (g_canyon_tex) SDL_DestroyTexture(g_canyon_tex);
    free(g_gaia_lut); free(g_gaia_buf); free(g_canyon_buf);
    free(g_earth_rgb); free(g_cloud_a); free(g_spec_m); free(g_canyon_nm); free(g_irid_rgb);
    for (int i = 0; i < TEXT_CACHE_N; i++) if (g_tcache[i].tex) SDL_DestroyTexture(g_tcache[i].tex);
    for (int i = 0; i < ICO_COUNT; i++) if (g_icons[i]) SDL_DestroyTexture(g_icons[i]);
    for (int i = 0; i < SND_COUNT; i++) if (g_sfx[i]) pc_free_wav(g_sfx[i]);
    if (g_coldboot_sfx) pc_free_wav(g_coldboot_sfx);
    if (g_gameboot_sfx) pc_free_wav(g_gameboot_sfx);
    for (int i = 0; i < 6; i++) if (g_fnt_reg[i]) TTF_CloseFont(g_fnt_reg[i]);
    for (int i = 0; i < 4; i++) if (g_fnt_bold[i]) TTF_CloseFont(g_fnt_bold[i]);
    for (int i = 0; i < 4; i++) if (g_fnt_light[i]) TTF_CloseFont(g_fnt_light[i]);
    if (g_pad) SDL_GameControllerClose(g_pad);
    if (g_curl) curl_easy_cleanup(g_curl);
    curl_global_cleanup();
    if (g_audio_dev) SDL_CloseAudioDevice(g_audio_dev);
    TTF_Quit();
    SDL_DestroyRenderer(g_ren);
    SDL_DestroyWindow(g_win);
    SDL_Quit();
    return 0;
}
