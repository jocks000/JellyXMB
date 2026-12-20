#include <tiny3d.h>
#include <libfont.h>
#include <spu_soundlib.h>
#include <io/pad.h>
#include <net/net.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/sysutil.h>
#include <sys/stat.h>
#include <png.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <curl/curl.h>
#include "cJSON.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define VW            848.0f
#define VH            512.0f
#define WAVE_SEGS     64
#define PARTICLE_MAX  48
#define MAX_ITEMS     48
#define THEME_COUNT   15
#define LANG_COUNT    7
#define APP_DIR       "/dev_hdd0/game/VFIN00001/USRDIR"

typedef enum {
    SCR_COLDBOOT = 0,
    SCR_WARNING,
    SCR_RECOVERY,
    SCR_XMB,
    SCR_GAMEBOOT,
    SCR_MUSIC
} Ps3Screen;

typedef enum {
    ICO_NETWORK = 0,
    ICO_RESUME,
    ICO_MOVIES,
    ICO_TVSHOWS,
    ICO_MUSIC,
    ICO_SETTINGS,
    ICO_FOLDER,
    ICO_REFRESH,
    ICO_AUTH,
    ICO_WRENCH,
    ICO_SOUND,
    ICO_VIDEO,
    ICO_POWER,
    ICO_JELLYFIN,
    ICO_SPARK,
    ICO_GAMEBOOT,
    ICO_GAIA_EARTH,
    ICO_GAIA_CLOUDS,
    ICO_EARTH_DISK,
    ICO_CANYON_NM,
    ICO_LINES_IRID,
    ICO_COUNT
} IconId;

typedef enum {
    SFX_CURSOR = 0,
    SFX_DECIDE,
    SFX_CANCEL,
    SFX_CAT_DECIDE,
    SFX_OK,
    SFX_NG,
    SFX_COLDBOOT,
    SFX_GAMEBOOT,
    SFX_COUNT
} SfxId;

typedef struct {
    u32  offset;
    int  w, h;
    bool loaded;
} RsxTex;

typedef struct {
    void *pcm;
    u32   bytes;
    int   rate;
    int   fmt;
} WavSfx;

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
} Ps3Config;

typedef struct {
    char    id[40];
    char    name[80];
    char    subtitle[64];
    char    overview[200];
    uint8_t type;
} Ps3Item;

typedef struct {
    float tr, tg, tb;
    float br, bg, bb;
    float wr, wg, wb;
} Pal;

typedef struct {
    float x, y, vx, vy, sz, alpha, phase, speed;
} Particle;

typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
} MemBuf;

static const Pal kPalettes[THEME_COUNT] = {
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

static const char *kLangCodes[LANG_COUNT] = { "en", "fr", "es", "pt", "de", "it", "nl" };
static const char *kLangNames[LANG_COUNT] = { "English", "Francais", "Espanol", "Portugues", "Deutsch", "Italiano", "Nederlands" };

static u8           *g_rsx_mem   = NULL;
static u8           *g_rsx_ptr   = NULL;
static u8           *g_rsx_end   = NULL;
static FT_Library    g_ft_lib;
static FT_Face       g_ft_face;
static bool          g_ft_ok     = false;
static RsxTex        g_icons[ICO_COUNT];
static WavSfx        g_sfx[SFX_COUNT];
static CURL         *g_curl      = NULL;
static Ps3Config     g_cfg;
static int           g_lang_idx  = 0;
static volatile bool g_exit_req  = false;

static Ps3Screen     g_screen    = SCR_COLDBOOT;
static float         g_phase_t   = 0.0f;
static float         g_wave_t    = 0.0f;
static Pal           g_cur_pal;
static Particle      g_parts[PARTICLE_MAX];
static uint32_t      g_rng       = 0x56495441u;

static bool          g_connected = false;
static char          g_srv_name[64] = "";
static char          g_last_err[96] = "";
static Ps3Item       g_items[6][MAX_ITEMS];
static int           g_item_cnt[6];
static int           g_sel_item[6];
static int           g_active_cat = 0;
static float         g_cat_scroll = 0.0f;
static float         g_item_scroll = 0.0f;
static char          g_toast[128] = "";
static float         g_toast_t = 0.0f;
static int           g_rec_sel = 0;
static char          g_gb_title[80] = "";
static char          g_mus_title[80] = "";
static int           g_mus_vis = 0;
static float         g_mus_t = 0.0f;

static u32 rgba32(u8 r, u8 g, u8 b, u8 a) {
    return ((u32)r << 24) | ((u32)g << 16) | ((u32)b << 8) | (u32)a;
}

static float rf01(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return (float)((g_rng >> 8) & 0xFFFFFFu) / 16777216.0f;
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

typedef enum {
    PS_CAT_SRV = 0, PS_CAT_RES, PS_CAT_MOV, PS_CAT_TV, PS_CAT_MUS, PS_CAT_SET,
    PS_OFFLINE, PS_NONE, PS_ON, PS_OFF, PS_YES, PS_NO,
    PS_SRV_CONN, PS_SRV_REC, PS_SRV_USER, PS_SRV_QUIT,
    PS_SET_LANG, PS_SET_THEME, PS_SET_SND, PS_SET_DP, PS_SET_BR,
    PS_GB_DEMO, PS_VIS_DEMO, PS_PRESS_X, PS_REC_TITLE,
    PS_REC_URL, PS_REC_LANG, PS_REC_TEST, PS_REC_RET, PS_HINT,
    PS_STR_COUNT
} PsStr;

static const char *kStr[LANG_COUNT][PS_STR_COUNT] = {
    { "Server", "Resume", "Movies", "TV Shows", "Music", "Settings", "Offline", "(none)", "On", "Off", "Yes", "No",
      "Connect / Refresh Jellyfin", "Configure Server (Safe Mode)", "Active user", "Exit to PS3 XMB",
      "Language", "XMB Theme", "XMB Sounds", "Direct Play (1080p)", "Max Bitrate",
      "PS3 Gameboot Preview (1080p)", "PS3 Visualizers (1080p)", "Press X to continue", "JellyXMB Safe Mode  -  PS3 1080p Setup",
      "1. Server URL: ", "2. Language: < ", "3. Test Jellyfin Connection", "4. Return to JellyXMB XMB", "X: Select    Triangle: Refresh    PS: Exit" },
    { "Serveur", "Reprendre", "Films", "Series", "Musique", "Parametres", "Hors ligne", "(aucun)", "Actives", "Desactives", "Oui", "Non",
      "Connexion / Actualiser Jellyfin", "Configurer le serveur (Recovery)", "Utilisateur actif", "Quitter vers le XMB PS3",
      "Langue", "Theme XMB", "Sons XMB", "Lecture directe (1080p)", "Debit max",
      "Apercu Gameboot PS3 (1080p)", "Visualiseurs PS3 (1080p)", "Appuyez sur X pour continuer", "Mode sans echec JellyXMB  -  PS3 1080p",
      "1. URL du serveur : ", "2. Langue : < ", "3. Tester la connexion Jellyfin", "4. Retour au XMB JellyXMB", "X : Selectionner    Triangle : Actualiser    PS : Quitter" },
    { "Servidor", "Reanudar", "Peliculas", "Series", "Musica", "Ajustes", "Sin conexion", "(ninguno)", "Activado", "Desactivado", "Si", "No",
      "Conectar / Actualizar Jellyfin", "Configurar servidor (Modo seguro)", "Usuario activo", "Salir al XMB PS3",
      "Idioma", "Tema XMB", "Sonidos XMB", "Reproduccion directa (1080p)", "Tasa maxima",
      "Vista previa Gameboot PS3 (1080p)", "Visualizadores PS3 (1080p)", "Pulsa X para continuar", "Modo seguro JellyXMB  -  PS3 1080p",
      "1. URL del servidor: ", "2. Idioma: < ", "3. Probar conexion Jellyfin", "4. Volver a JellyXMB XMB", "X: Seleccionar    Triangulo: Actualizar    PS: Salir" },
    { "Servidor", "Retomar", "Filmes", "Series", "Musica", "Definicoes", "Offline", "(nenhum)", "Ligado", "Desligado", "Sim", "Nao",
      "Ligar / Atualizar Jellyfin", "Configurar servidor (Modo seguro)", "Utilizador ativo", "Sair para o XMB PS3",
      "Idioma", "Tema XMB", "Sons XMB", "Reproducao direta (1080p)", "Taxa maxima",
      "Previa Gameboot PS3 (1080p)", "Visualizadores PS3 (1080p)", "Prima X para continuar", "Modo de seguranca JellyXMB  -  PS3 1080p",
      "1. URL do servidor: ", "2. Idioma: < ", "3. Testar ligacao Jellyfin", "4. Voltar ao JellyXMB XMB", "X: Selecionar    Triangulo: Atualizar    PS: Sair" },
    { "Server", "Fortsetzen", "Filme", "Serien", "Musik", "Einstellungen", "Offline", "(keine)", "An", "Aus", "Ja", "Nein",
      "Jellyfin verbinden / aktualisieren", "Server einrichten (Sicherheitsmodus)", "Aktiver Benutzer", "Zum PS3-XMB beenden",
      "Sprache", "XMB-Design", "XMB-Tone", "Direktwiedergabe (1080p)", "Max. Bitrate",
      "PS3 Gameboot Vorschau (1080p)", "PS3 Visualisierungen (1080p)", "X drucken zum Fortfahren", "JellyXMB Sicherheitsmodus  -  PS3 1080p",
      "1. Server-URL: ", "2. Sprache: < ", "3. Jellyfin-Verbindung testen", "4. Zuruck zu JellyXMB XMB", "X: Auswahlen    Dreieck: Aktualisieren    PS: Beenden" },
    { "Server", "Riprendi", "Film", "Serie TV", "Musica", "Impostazioni", "Offline", "(nessuno)", "Attivi", "Disattivi", "Si", "No",
      "Connetti / Aggiorna Jellyfin", "Configura server (Modalita sicura)", "Utente attivo", "Esci verso XMB PS3",
      "Lingua", "Tema XMB", "Suoni XMB", "Riproduzione diretta (1080p)", "Bitrate massimo",
      "Anteprima Gameboot PS3 (1080p)", "Visualizzatori PS3 (1080p)", "Premi X per continuare", "Modalita sicura JellyXMB  -  PS3 1080p",
      "1. URL server: ", "2. Lingua: < ", "3. Testa connessione Jellyfin", "4. Torna a JellyXMB XMB", "X: Seleziona    Triangolo: Aggiorna    PS: Esci" },
    { "Server", "Hervatten", "Films", "Series", "Muziek", "Instellingen", "Offline", "(geen)", "Aan", "Uit", "Ja", "Nee",
      "Jellyfin verbinden / vernieuwen", "Server instellen (Veilige modus)", "Actieve gebruiker", "Terug naar PS3 XMB",
      "Taal", "XMB-thema", "XMB-geluiden", "Direct afspelen (1080p)", "Max. bitrate",
      "PS3 Gameboot Voorbeeld (1080p)", "PS3 Visualisaties (1080p)", "Druk op X om door te gaan", "JellyXMB Veilige modus  -  PS3 1080p",
      "1. Server-URL: ", "2. Taal: < ", "3. Jellyfin-verbinding testen", "4. Terug naar JellyXMB XMB", "X: Selecteren    Driehoek: Vernieuwen    PS: Afsluiten" }
};

static const char *L(PsStr id) {
    return kStr[g_lang_idx % LANG_COUNT][id];
}

static void sysutil_cb(u64 status, u64 param, void *userdata) {
    (void)param; (void)userdata;
    if (status == SYSUTIL_EXIT_GAME) g_exit_req = true;
}

static u8 *rsx_alloc_aligned(u32 size) {
    uintptr_t p = ((uintptr_t)g_rsx_ptr + 15u) & ~(uintptr_t)15u;
    if (p + size > (uintptr_t)g_rsx_end) return NULL;
    g_rsx_ptr = (u8 *)(p + size);
    return (u8 *)p;
}

static void ttf_glyph_cb(u8 chr, u8 *bitmap, short *w, short *h, short *y_correction) {
    memset(bitmap, 0, (size_t)(*w) * (size_t)(*h));
    if (!g_ft_ok || chr < 32) { *w = 8; *y_correction = 0; return; }
    if (FT_Load_Char(g_ft_face, chr, FT_LOAD_RENDER) != 0) { *w = 8; *y_correction = 0; return; }
    FT_GlyphSlot slot = g_ft_face->glyph;
    int bw = slot->bitmap.width;
    int bh = slot->bitmap.rows;
    int cw = *w;
    int ch = *h;
    int ox = slot->bitmap_left;
    if (ox < 0) ox = 0;
    int oy = (ch * 3) / 4 - slot->bitmap_top;
    if (oy < 0) oy = 0;
    for (int y = 0; y < bh && (oy + y) < ch; y++) {
        for (int x = 0; x < bw && (ox + x) < cw; x++) {
            bitmap[(oy + y) * cw + (ox + x)] = slot->bitmap.buffer[y * bw + x];
        }
    }
    int adv = (int)(slot->advance.x >> 6);
    if (adv < 4) adv = 4;
    if (adv > cw) adv = cw;
    *w = (short)adv;
    *y_correction = 0;
}

static bool load_png_rsx(const char *path, RsxTex *out) {
    memset(out, 0, sizeof(*out));
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) { fclose(fp); return false; }
    png_infop info = png_create_info_struct(png);
    if (!info || setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return false;
    }
    png_init_io(png, fp);
    png_read_info(png, info);
    u32 w = png_get_image_width(png, info);
    u32 h = png_get_image_height(png, info);
    int ctype = png_get_color_type(png, info);
    int bdepth = png_get_bit_depth(png, info);
    if (bdepth == 16) png_set_strip_16(png);
    if (ctype == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (ctype == PNG_COLOR_TYPE_GRAY && bdepth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (ctype == PNG_COLOR_TYPE_RGB || ctype == PNG_COLOR_TYPE_GRAY || ctype == PNG_COLOR_TYPE_PALETTE)
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    if (ctype == PNG_COLOR_TYPE_GRAY || ctype == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    png_read_update_info(png, info);

    u8 *dst = rsx_alloc_aligned(w * h * 4);
    if (!dst) { png_destroy_read_struct(&png, &info, NULL); fclose(fp); return false; }

    png_bytep *rows = (png_bytep *)malloc(sizeof(png_bytep) * h);
    for (u32 y = 0; y < h; y++) rows[y] = dst + y * w * 4;
    png_read_image(png, rows);
    free(rows);
    png_destroy_read_struct(&png, &info, NULL);
    fclose(fp);

    u32 *px = (u32 *)dst;
    for (u32 i = 0; i < w * h; i++) {
        u8 *c = (u8 *)&px[i];
        u8 r = c[0], g = c[1], b = c[2], a = c[3];
        px[i] = ((u32)a << 24) | ((u32)r << 16) | ((u32)g << 8) | (u32)b;
    }

    out->offset = tiny3d_TextureOffset(dst);
    out->w = (int)w;
    out->h = (int)h;
    out->loaded = true;
    return true;
}

static bool load_wav_sfx(const char *path, WavSfx *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 44 || sz > 2 * 1024 * 1024) { fclose(f); return false; }
    u8 *raw = (u8 *)malloc((size_t)sz);
    if (!raw) { fclose(f); return false; }
    size_t rd = fread(raw, 1, (size_t)sz, f);
    fclose(f);
    if (rd < 44 || memcmp(raw, "RIFF", 4) != 0) { free(raw); return false; }
    u16 ch = (u16)(raw[22] | (raw[23] << 8));
    u32 rate = (u32)raw[24] | ((u32)raw[25] << 8) | ((u32)raw[26] << 16) | ((u32)raw[27] << 24);
    size_t off = 12;
    const u8 *dp = NULL;
    u32 dlen = 0;
    while (off + 8 <= rd) {
        u32 csz = (u32)raw[off + 4] | ((u32)raw[off + 5] << 8) | ((u32)raw[off + 6] << 16) | ((u32)raw[off + 7] << 24);
        if (memcmp(raw + off, "data", 4) == 0) { dp = raw + off + 8; dlen = csz; break; }
        off += 8 + csz + (csz & 1);
    }
    if (!dp || dlen < 4) { free(raw); return false; }
    u8 *pcm = (u8 *)malloc(dlen);
    if (!pcm) { free(raw); return false; }
    for (u32 i = 0; i + 1 < dlen; i += 2) {
        pcm[i] = dp[i + 1];
        pcm[i + 1] = dp[i];
    }
    free(raw);
    out->pcm = pcm;
    out->bytes = dlen;
    out->rate = (int)rate;
    out->fmt = (ch == 2) ? VOICE_STEREO_16BIT : VOICE_MONO_16BIT;
    return true;
}

static void play_sfx(SfxId id) {
    if (!g_cfg.enable_sounds || !g_sfx[id].pcm) return;
    int v = SND_GetFirstUnusedVoice();
    if (v >= 0) SND_SetVoice(v, g_sfx[id].fmt, g_sfx[id].rate, 0, g_sfx[id].pcm, g_sfx[id].bytes, 220, 220, NULL);
}

static void draw_rect(float x, float y, float w, float h, u32 col) {
    tiny3d_SetPolygon(TINY3D_QUADS);
    tiny3d_VertexPos(x, y, 0.0f); tiny3d_VertexColor(col);
    tiny3d_VertexPos(x + w, y, 0.0f); tiny3d_VertexColor(col);
    tiny3d_VertexPos(x + w, y + h, 0.0f); tiny3d_VertexColor(col);
    tiny3d_VertexPos(x, y + h, 0.0f); tiny3d_VertexColor(col);
    tiny3d_End();
}

static void draw_tex(const RsxTex *t, float x, float y, float w, float h, u32 col) {
    if (!t || !t->loaded) return;
    tiny3d_SetTexture(0, t->offset, t->w, t->h, t->w * 4, TINY3D_TEX_FORMAT_A8R8G8B8, TEXTURE_LINEAR);
    tiny3d_SetPolygon(TINY3D_QUADS);
    tiny3d_VertexPos(x, y, 0.0f); tiny3d_VertexColor(col); tiny3d_VertexTexture(0.0f, 0.0f);
    tiny3d_VertexPos(x + w, y, 0.0f); tiny3d_VertexColor(col); tiny3d_VertexTexture(1.0f, 0.0f);
    tiny3d_VertexPos(x + w, y + h, 0.0f); tiny3d_VertexColor(col); tiny3d_VertexTexture(1.0f, 1.0f);
    tiny3d_VertexPos(x, y + h, 0.0f); tiny3d_VertexColor(col); tiny3d_VertexTexture(0.0f, 1.0f);
    tiny3d_End();
}

static void spawn_particle(Particle *p, bool rx) {
    int d = (int)(rf01() * 3.0f);
    if (d > 2) d = 2;
    float dk = 0.5f + d * 0.35f;
    p->x = rx ? (rf01() * VW) : (-20.0f - rf01() * 40.0f);
    p->y = 24.0f + rf01() * (VH - 48.0f);
    p->vx = (9.0f + rf01() * 16.0f) * dk;
    p->vy = (-5.0f - rf01() * 9.0f) * dk;
    p->sz = (8.0f + rf01() * 16.0f) * dk;
    p->alpha = (0.20f + rf01() * 0.45f) * (0.65f + d * 0.18f);
    p->phase = rf01() * 6.283185f;
    p->speed = 1.1f + rf01() * 2.1f;
}

static Pal target_palette(void) {
    if (g_cfg.theme_mode == 0) {
        time_t now = time(NULL);
        struct tm *tmv = localtime(&now);
        int m = (tmv && tmv->tm_mon >= 0 && tmv->tm_mon < 12) ? (tmv->tm_mon + 1) : 8;
        return kPalettes[m];
    }
    int idx = g_cfg.theme_mode;
    if (idx < 1 || idx >= THEME_COUNT) idx = 13;
    return kPalettes[idx];
}

static void draw_ps3_bg(float dt, float bright) {
    u32 ct = rgba32((u8)(g_cur_pal.tr * bright), (u8)(g_cur_pal.tg * bright), (u8)(g_cur_pal.tb * bright), 255);
    u32 cb = rgba32((u8)(g_cur_pal.br * bright), (u8)(g_cur_pal.bg * bright), (u8)(g_cur_pal.bb * bright), 255);
    tiny3d_SetPolygon(TINY3D_QUADS);
    tiny3d_VertexPos(0, 0, 0); tiny3d_VertexColor(ct);
    tiny3d_VertexPos(VW, 0, 0); tiny3d_VertexColor(ct);
    tiny3d_VertexPos(VW, VH, 0); tiny3d_VertexColor(cb);
    tiny3d_VertexPos(0, VH, 0); tiny3d_VertexColor(cb);
    tiny3d_End();

    u8 wr = (u8)g_cur_pal.wr, wg = (u8)g_cur_pal.wg, wb = (u8)g_cur_pal.wb;
    u32 cz = rgba32(wr, wg, wb, 0);
    const float sx = VW / (float)WAVE_SEGS;

    for (int l = 0; l < 3; l++) {
        float amp = 26.0f + l * 12.0f;
        float freq = 0.0042f + l * 0.0011f;
        float spd = 0.60f + l * 0.20f;
        float by = 242.0f + l * 24.0f;
        float tf = 9.0f + l * 3.0f;
        float bf = 48.0f + l * 15.0f;
        u32 cr = rgba32(wr, wg, wb, (u8)((40 - l * 8) * bright));

        float ys[WAVE_SEGS + 1];
        float d1 = sx * freq, c1 = cosf(d1), s1 = sinf(d1);
        float a1 = g_wave_t * spd + l * 1.1f, sa = sinf(a1), ca = cosf(a1);
        float d2 = sx * 0.0023f, c2 = cosf(d2), s2 = sinf(d2);
        float a2 = -g_wave_t * 0.36f, sb = sinf(a2), cb = cosf(a2);
        for (int i = 0; i <= WAVE_SEGS; i++) {
            ys[i] = by + sa * amp + cb * 14.0f;
            float nsa = sa * c1 + ca * s1; ca = ca * c1 - sa * s1; sa = nsa;
            float nsb = sb * c2 + cb * s2; cb = cb * c2 - sb * s2; sb = nsb;
        }

        tiny3d_SetPolygon(TINY3D_TRIANGLE_STRIP);
        for (int i = 0; i <= WAVE_SEGS; i++) {
            float x = i * sx;
            tiny3d_VertexPos(x, ys[i] - tf, 0); tiny3d_VertexColor(cz);
            tiny3d_VertexPos(x, ys[i], 0); tiny3d_VertexColor(cr);
        }
        tiny3d_End();

        tiny3d_SetPolygon(TINY3D_TRIANGLE_STRIP);
        for (int i = 0; i <= WAVE_SEGS; i++) {
            float x = i * sx;
            tiny3d_VertexPos(x, ys[i], 0); tiny3d_VertexColor(cr);
            tiny3d_VertexPos(x, ys[i] + bf, 0); tiny3d_VertexColor(cz);
        }
        tiny3d_End();
    }

    for (int i = 0; i < PARTICLE_MAX; i++) {
        Particle *p = &g_parts[i];
        p->x += p->vx * dt;
        p->y += (p->vy + sinf(g_wave_t * 0.9f + p->phase) * 5.0f) * dt;
        if (p->x > VW + 20.0f || p->y < -20.0f) spawn_particle(p, false);
        float tw = 0.52f + 0.48f * sinf(g_wave_t * p->speed + p->phase);
        u8 a = (u8)(p->alpha * tw * bright * 255.0f);
        if (a < 4) continue;
        draw_tex(&g_icons[ICO_SPARK], p->x - p->sz * 0.5f, p->y - p->sz * 0.5f, p->sz, p->sz, rgba32(235, 244, 255, a));
    }
}

static size_t curl_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    size_t add = size * nmemb;
    MemBuf *mb = (MemBuf *)ud;
    if (mb->size + add + 1 > mb->cap) {
        size_t nc = mb->cap ? mb->cap * 2 : 8192;
        while (nc < mb->size + add + 1) nc *= 2;
        if (nc > 1024 * 1024) return 0;
        uint8_t *t = (uint8_t *)realloc(mb->data, nc);
        if (!t) return 0;
        mb->data = t; mb->cap = nc;
    }
    memcpy(mb->data + mb->size, ptr, add);
    mb->size += add;
    mb->data[mb->size] = '\0';
    return add;
}

static long jf_http(const char *path, const char *post_body, MemBuf *out) {
    memset(out, 0, sizeof(*out));
    if (!g_curl) return -1;
    curl_easy_reset(g_curl);
    size_t bl = strlen(g_cfg.server_url);
    while (bl > 0 && g_cfg.server_url[bl - 1] == '/') bl--;
    char url[512];
    snprintf(url, sizeof(url), "%.*s%s", (int)bl, g_cfg.server_url, path);

    struct curl_slist *h = NULL;
    h = curl_slist_append(h, "Accept: application/json");
    if (g_cfg.access_token[0]) {
        char tk[128];
        snprintf(tk, sizeof(tk), "X-Emby-Token: %s", g_cfg.access_token);
        h = curl_slist_append(h, tk);
    }
    if (post_body) {
        h = curl_slist_append(h, "Content-Type: application/json");
        curl_easy_setopt(g_curl, CURLOPT_POSTFIELDS, post_body);
    }
    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, curl_cb);
    curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 4L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 8L);
    CURLcode res = curl_easy_perform(g_curl);
    long code = 0;
    curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(h);
    if (res != CURLE_OK) {
        snprintf(g_last_err, sizeof(g_last_err), "%s", curl_easy_strerror(res));
        free(out->data); out->data = NULL; out->size = 0;
        return -1;
    }
    return code;
}

static void populate_static(void) {
    g_item_cnt[0] = 4;
    memset(g_items[0], 0, sizeof(g_items[0]));
    snprintf(g_items[0][0].name, 80, "%s", L(PS_SRV_CONN));
    snprintf(g_items[0][0].subtitle, 64, "%.63s", g_cfg.server_url);
    snprintf(g_items[0][1].name, 80, "%s", L(PS_SRV_REC));
    snprintf(g_items[0][2].name, 80, "%s: %s", L(PS_SRV_USER), g_cfg.username[0] ? g_cfg.username : L(PS_NONE));
    snprintf(g_items[0][3].name, 80, "%s", L(PS_SRV_QUIT));

    g_item_cnt[5] = 5;
    memset(g_items[5], 0, sizeof(g_items[5]));
    snprintf(g_items[5][0].name, 80, "%s: %s", L(PS_SET_LANG), kLangNames[g_lang_idx]);
    snprintf(g_items[5][1].name, 80, "%s: #%d", L(PS_SET_THEME), g_cfg.theme_mode);
    snprintf(g_items[5][2].name, 80, "%s: %s", L(PS_SET_SND), g_cfg.enable_sounds ? L(PS_ON) : L(PS_OFF));
    snprintf(g_items[5][3].name, 80, "%s: %s", L(PS_SET_DP), g_cfg.prefer_direct_play ? L(PS_YES) : L(PS_NO));
    snprintf(g_items[5][4].name, 80, "%s: %d Mbps", L(PS_SET_BR), g_cfg.max_video_bitrate / 1000000);

    if (g_item_cnt[2] == 0) {
        g_item_cnt[2] = 1;
        memset(&g_items[2][0], 0, sizeof(Ps3Item));
        snprintf(g_items[2][0].name, 80, "%s", L(PS_GB_DEMO));
        snprintf(g_items[2][0].subtitle, 64, "1080p RSX Hardware");
        g_items[2][0].type = 1;
    } else if (!g_items[2][0].id[0]) {
        snprintf(g_items[2][0].name, 80, "%s", L(PS_GB_DEMO));
    }
    if (g_item_cnt[4] == 0) {
        g_item_cnt[4] = 1;
        memset(&g_items[4][0], 0, sizeof(Ps3Item));
        snprintf(g_items[4][0].name, 80, "%s", L(PS_VIS_DEMO));
        snprintf(g_items[4][0].subtitle, 64, "Gaia HD | Canyon | XMB Ribbons");
        g_items[4][0].type = 3;
    } else if (!g_items[4][0].id[0]) {
        snprintf(g_items[4][0].name, 80, "%s", L(PS_VIS_DEMO));
    }
}

static int parse_ps3_items(cJSON *root, Ps3Item *out) {
    cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "Items");
    if (!cJSON_IsArray(arr)) return 0;
    int n = 0;
    cJSON *o = NULL;
    cJSON_ArrayForEach(o, arr) {
        if (n >= MAX_ITEMS) break;
        Ps3Item *it = &out[n++];
        memset(it, 0, sizeof(*it));
        const cJSON *v;
        if ((v = cJSON_GetObjectItemCaseSensitive(o, "Id")) && cJSON_IsString(v)) snprintf(it->id, sizeof(it->id), "%.39s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(o, "Name")) && cJSON_IsString(v)) snprintf(it->name, sizeof(it->name), "%.79s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(o, "ProductionYear")) && cJSON_IsNumber(v)) snprintf(it->subtitle, sizeof(it->subtitle), "%d", v->valueint);
        const cJSON *tp = cJSON_GetObjectItemCaseSensitive(o, "Type");
        if (tp && cJSON_IsString(tp)) {
            if (strcmp(tp->valuestring, "Movie") == 0 || strcmp(tp->valuestring, "Episode") == 0) it->type = 1;
            else if (strcmp(tp->valuestring, "Audio") == 0) it->type = 3;
            else it->type = 2;
        }
    }
    return n;
}

static void connect_sync(void) {
    MemBuf mb;
    if (jf_http("/System/Info/Public", NULL, &mb) == 200 && mb.data) {
        cJSON *r = cJSON_Parse((const char *)mb.data);
        if (r) {
            const cJSON *sn = cJSON_GetObjectItemCaseSensitive(r, "ServerName");
            snprintf(g_srv_name, sizeof(g_srv_name), "%s", (sn && cJSON_IsString(sn)) ? sn->valuestring : "Jellyfin");
            g_connected = true;
            cJSON_Delete(r);
        }
        free(mb.data);
        if ((!g_cfg.access_token[0] || !g_cfg.user_id[0]) && g_cfg.username[0]) {
            cJSON *aq = cJSON_CreateObject();
            cJSON_AddStringToObject(aq, "Username", g_cfg.username);
            cJSON_AddStringToObject(aq, "Pw", g_cfg.password);
            char *ab = cJSON_PrintUnformatted(aq);
            cJSON_Delete(aq);
            if (jf_http("/Users/AuthenticateByName", ab, &mb) == 200 && mb.data) {
                cJSON *ar = cJSON_Parse((const char *)mb.data);
                if (ar) {
                    const cJSON *tk = cJSON_GetObjectItemCaseSensitive(ar, "AccessToken");
                    const cJSON *u = cJSON_GetObjectItemCaseSensitive(ar, "User");
                    const cJSON *uid = u ? cJSON_GetObjectItemCaseSensitive(u, "Id") : NULL;
                    if (tk && cJSON_IsString(tk)) snprintf(g_cfg.access_token, sizeof(g_cfg.access_token), "%.63s", tk->valuestring);
                    if (uid && cJSON_IsString(uid)) snprintf(g_cfg.user_id, sizeof(g_cfg.user_id), "%.39s", uid->valuestring);
                    cJSON_Delete(ar);
                }
            }
            free(mb.data);
            free(ab);
        }
        if (g_cfg.user_id[0]) {
            char p[256];
            snprintf(p, sizeof(p), "/Users/%s/Views", g_cfg.user_id);
            if (jf_http(p, NULL, &mb) == 200 && mb.data) {
                cJSON *vr = cJSON_Parse((const char *)mb.data);
                if (vr) {
                    cJSON *arr = cJSON_GetObjectItemCaseSensitive(vr, "Items");
                    cJSON *v = NULL;
                    g_item_cnt[2] = g_item_cnt[3] = g_item_cnt[4] = 0;
                    cJSON_ArrayForEach(v, arr) {
                        const cJSON *ct = cJSON_GetObjectItemCaseSensitive(v, "CollectionType");
                        const cJSON *id = cJSON_GetObjectItemCaseSensitive(v, "Id");
                        if (!ct || !cJSON_IsString(ct) || !id || !cJSON_IsString(id)) continue;
                        int dst = (strcasecmp(ct->valuestring, "movies") == 0) ? 2 : ((strcasecmp(ct->valuestring, "tvshows") == 0) ? 3 : ((strcasecmp(ct->valuestring, "music") == 0) ? 4 : -1));
                        if (dst > 0 && g_item_cnt[dst] == 0) {
                            MemBuf im;
                            snprintf(p, sizeof(p), "/Users/%s/Items?ParentId=%s&Limit=%d&SortBy=SortName&SortOrder=Ascending&Fields=ProductionYear", g_cfg.user_id, id->valuestring, MAX_ITEMS);
                            if (jf_http(p, NULL, &im) == 200 && im.data) {
                                cJSON *ir = cJSON_Parse((const char *)im.data);
                                if (ir) { g_item_cnt[dst] = parse_ps3_items(ir, g_items[dst]); cJSON_Delete(ir); }
                            }
                            free(im.data);
                        }
                    }
                    cJSON_Delete(vr);
                }
            }
            free(mb.data);
        }
        populate_static();
        play_sfx(SFX_OK);
        snprintf(g_toast, sizeof(g_toast), "Connected: %s", g_srv_name);
        g_toast_t = 3.0f;
    } else {
        free(mb.data);
        g_connected = false;
        play_sfx(SFX_NG);
        snprintf(g_toast, sizeof(g_toast), "%s: %s", L(PS_OFFLINE), g_last_err);
        g_toast_t = 3.0f;
    }
}

static void load_all_assets(void) {
    static const char *kIcoRel[ICO_COUNT] = {
        "assets/icons/xmb/cat_network.png", "assets/icons/xmb/icon_play_circle.png",
        "assets/icons/xmb/cat_movies.png", "assets/icons/xmb/cat_tvshows.png",
        "assets/icons/xmb/cat_music.png", "assets/icons/xmb/cat_settings.png",
        "assets/icons/xmb/icon_folder.png", "assets/icons/xmb/icon_refresh.png",
        "assets/icons/xmb/icon_auth.png", "assets/icons/xmb/icon_wrench.png",
        "assets/icons/xmb/icon_sound_settings.png", "assets/icons/xmb/icon_video_settings.png",
        "assets/icons/xmb/icon_power.png", "assets/icons/ui/jellyfin_logo.png",
        "assets/icons/ui/particle_spark.png", "assets/icons/ui/gameboot_logo.png",
        "assets/visualizers/gaia_earth.png", "assets/visualizers/gaia_clouds.png",
        "assets/visualizers/earth_disk.png", "assets/visualizers/canyon_normalmap.png",
        "assets/visualizers/lines_iridescent.png"
    };
    char p[256];
    for (int i = 0; i < ICO_COUNT; i++) {
        snprintf(p, sizeof(p), "%s/%s", APP_DIR, kIcoRel[i]);
        load_png_rsx(p, &g_icons[i]);
    }
    static const char *kSndRel[SFX_COUNT] = {
        "assets/sounds/snd_cursor.wav", "assets/sounds/snd_decide.wav",
        "assets/sounds/snd_cancel.wav", "assets/sounds/snd_category_decide.wav",
        "assets/sounds/snd_system_ok.wav", "assets/sounds/snd_system_ng.wav",
        "assets/sounds/coldboot.wav", "assets/sounds/gameboot.wav"
    };
    for (int i = 0; i < SFX_COUNT; i++) {
        snprintf(p, sizeof(p), "%s/%s", APP_DIR, kSndRel[i]);
        load_wav_sfx(p, &g_sfx[i]);
    }

    ResetFont();
    snprintf(p, sizeof(p), "%s/assets/fonts/xmb_regular.ttf", APP_DIR);
    if (FT_Init_FreeType(&g_ft_lib) == 0 && FT_New_Face(g_ft_lib, p, 0, &g_ft_face) == 0) {
        FT_Set_Pixel_Sizes(g_ft_face, 0, 26);
        g_ft_ok = true;
    }
    u8 *font_tex = g_rsx_ptr;
    g_rsx_ptr = AddFontFromTTF(font_tex, 32, 126, 32, 32, ttf_glyph_cb);
    SetCurrentFont(0);
    SetFontScreenLimits(VW, VH);
    SetFontZ(0.0f);
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    tiny3d_Init(1024 * 1024);
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, sysutil_cb, NULL);
    ioPadInit(7);
    netInitialize();
    SND_Init(0);
    SND_Pause(0);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_curl = curl_easy_init();

    g_rsx_mem = (u8 *)tiny3d_AllocTexture(32 * 1024 * 1024);
    g_rsx_ptr = g_rsx_mem;
    g_rsx_end = g_rsx_mem + 32 * 1024 * 1024;

    memset(&g_cfg, 0, sizeof(g_cfg));
    snprintf(g_cfg.server_url, sizeof(g_cfg.server_url), "http://192.168.1.100:8096");
    snprintf(g_cfg.device_id, sizeof(g_cfg.device_id), "jellyxmb-ps3-1080p");
    snprintf(g_cfg.language, sizeof(g_cfg.language), "en");
    g_cfg.max_video_bitrate = 12000000;
    g_cfg.enable_sounds = true;
    g_cfg.prefer_direct_play = true;
    g_cfg.first_boot_done = true;

    load_all_assets();
    g_cur_pal = target_palette();
    for (int i = 0; i < PARTICLE_MAX; i++) spawn_particle(&g_parts[i], true);
    populate_static();
    play_sfx(SFX_COLDBOOT);

    padInfo padinfo;
    padData paddata;
    u32 old_btn = 0;

    while (!g_exit_req) {
        sysUtilCheckCallback();
        u32 btn = 0;
        ioPadGetInfo(&padinfo);
        if (padinfo.status[0]) {
            ioPadGetData(0, &paddata);
            if (paddata.BTN_LEFT)     btn |= 0x01;
            if (paddata.BTN_RIGHT)    btn |= 0x02;
            if (paddata.BTN_UP)       btn |= 0x04;
            if (paddata.BTN_DOWN)     btn |= 0x08;
            if (paddata.BTN_CROSS)    btn |= 0x10;
            if (paddata.BTN_CIRCLE)   btn |= 0x20;
            if (paddata.BTN_TRIANGLE) btn |= 0x40;
            if (paddata.BTN_SQUARE)   btn |= 0x80;
            if (paddata.BTN_START)    btn |= 0x100;
        }
        u32 pressed = btn & ~old_btn;
        old_btn = btn;

        const float dt = 0.016f;
        g_phase_t += dt;
        g_wave_t += dt;
        if (g_toast_t > 0.0f) g_toast_t -= dt;

        Pal tp = target_palette();
        float lk = 0.08f;
        g_cur_pal.tr += (tp.tr - g_cur_pal.tr) * lk; g_cur_pal.tg += (tp.tg - g_cur_pal.tg) * lk; g_cur_pal.tb += (tp.tb - g_cur_pal.tb) * lk;
        g_cur_pal.br += (tp.br - g_cur_pal.br) * lk; g_cur_pal.bg += (tp.bg - g_cur_pal.bg) * lk; g_cur_pal.bb += (tp.bb - g_cur_pal.bb) * lk;
        g_cur_pal.wr += (tp.wr - g_cur_pal.wr) * lk; g_cur_pal.wg += (tp.wg - g_cur_pal.wg) * lk; g_cur_pal.wb += (tp.wb - g_cur_pal.wb) * lk;

        if (g_screen == SCR_COLDBOOT && g_phase_t > 1.2f && (pressed & 0x110)) { g_screen = SCR_WARNING; g_phase_t = 0.0f; }
        else if (g_screen == SCR_WARNING && g_phase_t > 0.8f && (pressed & 0x110)) { play_sfx(SFX_DECIDE); g_screen = SCR_XMB; }
        else if (g_screen == SCR_RECOVERY) {
            if (pressed & 0x04) { g_rec_sel = (g_rec_sel + 3) % 4; play_sfx(SFX_CURSOR); }
            else if (pressed & 0x08) { g_rec_sel = (g_rec_sel + 1) % 4; play_sfx(SFX_CURSOR); }
            else if (pressed & 0x10) {
                play_sfx(SFX_DECIDE);
                if (g_rec_sel == 1) { g_lang_idx = (g_lang_idx + 1) % LANG_COUNT; snprintf(g_cfg.language, sizeof(g_cfg.language), "%s", kLangCodes[g_lang_idx]); populate_static(); }
                else if (g_rec_sel == 2) { connect_sync(); g_screen = SCR_XMB; }
                else if (g_rec_sel == 3) { g_screen = SCR_XMB; }
            } else if (pressed & 0x20) { play_sfx(SFX_CANCEL); g_screen = SCR_XMB; }
        } else if (g_screen == SCR_XMB) {
            if ((pressed & 0x01) && g_active_cat > 0) { g_active_cat--; g_item_scroll = (float)g_sel_item[g_active_cat]; play_sfx(SFX_CURSOR); }
            else if ((pressed & 0x02) && g_active_cat < 5) { g_active_cat++; g_item_scroll = (float)g_sel_item[g_active_cat]; play_sfx(SFX_CURSOR); }
            else if ((pressed & 0x04) && g_sel_item[g_active_cat] > 0) { g_sel_item[g_active_cat]--; play_sfx(SFX_CURSOR); }
            else if ((pressed & 0x08) && g_sel_item[g_active_cat] + 1 < g_item_cnt[g_active_cat]) { g_sel_item[g_active_cat]++; play_sfx(SFX_CURSOR); }
            else if (pressed & 0x40) { connect_sync(); }
            else if (pressed & 0x10) {
                int idx = g_sel_item[g_active_cat];
                if (g_active_cat == 0) {
                    if (idx == 0) { play_sfx(SFX_CAT_DECIDE); connect_sync(); }
                    else if (idx == 1) { play_sfx(SFX_CAT_DECIDE); g_rec_sel = 0; g_screen = SCR_RECOVERY; }
                    else if (idx == 3) { play_sfx(SFX_DECIDE); g_exit_req = true; }
                } else if (g_active_cat == 5) {
                    play_sfx(SFX_DECIDE);
                    if (idx == 0) { g_lang_idx = (g_lang_idx + 1) % LANG_COUNT; snprintf(g_cfg.language, sizeof(g_cfg.language), "%s", kLangCodes[g_lang_idx]); }
                    else if (idx == 1) g_cfg.theme_mode = (g_cfg.theme_mode + 1) % THEME_COUNT;
                    else if (idx == 2) g_cfg.enable_sounds = !g_cfg.enable_sounds;
                    else if (idx == 3) g_cfg.prefer_direct_play = !g_cfg.prefer_direct_play;
                    else if (idx == 4) { int m = g_cfg.max_video_bitrate / 1000000; g_cfg.max_video_bitrate = (m >= 20 ? 4 : m + 4) * 1000000; }
                    populate_static();
                } else if (g_item_cnt[g_active_cat] > 0) {
                    Ps3Item *it = &g_items[g_active_cat][idx];
                    if (it->type == 1) {
                        play_sfx(SFX_DECIDE);
                        snprintf(g_gb_title, sizeof(g_gb_title), "%s", it->name);
                        g_screen = SCR_GAMEBOOT; g_phase_t = 0.0f;
                        play_sfx(SFX_GAMEBOOT);
                    } else if (it->type == 3) {
                        play_sfx(SFX_DECIDE);
                        snprintf(g_mus_title, sizeof(g_mus_title), "%s", it->name);
                        g_mus_t = 0.0f; g_screen = SCR_MUSIC;
                    }
                }
            }
        } else if (g_screen == SCR_MUSIC) {
            if (pressed & 0x20) { play_sfx(SFX_CANCEL); g_screen = SCR_XMB; }
            else if (pressed & 0x82) { g_mus_vis = (g_mus_vis + 1) % 3; play_sfx(SFX_CURSOR); }
            else if (pressed & 0x01) { g_mus_vis = (g_mus_vis + 2) % 3; play_sfx(SFX_CURSOR); }
        }

        tiny3d_Clear(0x000000ff, TINY3D_CLEAR_ALL);
        tiny3d_AlphaTest(0, 0, TINY3D_ALPHA_FUNC_ALWAYS);
        tiny3d_BlendFunc(1, TINY3D_BLEND_FUNC_SRC_RGB_SRC_ALPHA | TINY3D_BLEND_FUNC_SRC_ALPHA_SRC_ALPHA,
                         TINY3D_BLEND_FUNC_DST_RGB_ONE_MINUS_SRC_ALPHA | TINY3D_BLEND_FUNC_DST_ALPHA_ZERO,
                         TINY3D_BLEND_RGB_FUNC_ADD | TINY3D_BLEND_ALPHA_FUNC_ADD);
        tiny3d_Project2D();

        if (g_screen == SCR_COLDBOOT) {
            if (g_phase_t >= 4.2f) { g_screen = SCR_WARNING; g_phase_t = 0.0f; }
            float bgf = clamp01(g_phase_t / 1.1f);
            float lin = clamp01((g_phase_t - 0.55f) / 1.1f);
            float lout = clamp01((4.2f - g_phase_t) / 0.8f);
            u8 a = (u8)(lin * lout * 230.0f);
            draw_ps3_bg(dt, bgf);
            draw_tex(&g_icons[ICO_GAMEBOOT], VW * 0.5f - 210.0f, VH * 0.5f - 45.0f + (1.0f - lin) * 8.0f, 420.0f, 90.0f, rgba32(255, 255, 255, a));
        } else if (g_screen == SCR_WARNING) {
            if (g_phase_t >= 4.5f) { g_screen = SCR_XMB; }
            float a = clamp01(g_phase_t / 0.6f) * clamp01((4.5f - g_phase_t) / 0.6f);
            draw_ps3_bg(dt, 0.42f);
            draw_rect(0, 0, VW, VH, rgba32(0, 4, 12, 175));
            draw_rect(100, 162, VW - 200, 1, rgba32(220, 232, 255, (u8)(a * 100.0f)));
            draw_rect(100, 344, VW - 200, 1, rgba32(220, 232, 255, (u8)(a * 100.0f)));
            draw_tex(&g_icons[ICO_GAMEBOOT], VW * 0.5f - 120.0f, 102.0f, 240.0f, 52.0f, rgba32(255, 255, 255, (u8)(a * 230.0f)));
            SetFontAutoCenter(1);
            SetFontSize(14, 18);
            SetFontColor(rgba32(240, 244, 252, (u8)(a * 240.0f)), 0);
            DrawString(0, 212, "WARNING: The developer of this client does not condone piracy.");
            DrawString(0, 246, "However, you are legally warned that you are about to enjoy");
            DrawString(0, 276, "this app way too much.");
            SetFontSize(12, 16);
            SetFontColor(rgba32(205, 220, 245, (u8)(a * 210.0f)), 0);
            DrawString(0, 386, (char *)L(PS_PRESS_X));
            SetFontAutoCenter(0);
        } else if (g_screen == SCR_RECOVERY) {
            draw_rect(0, 0, VW, VH, rgba32(6, 7, 10, 255));
            draw_rect(52, 74, VW - 104, 1, rgba32(150, 158, 172, 180));
            SetFontSize(18, 22);
            SetFontColor(rgba32(240, 244, 252, 255), 0);
            DrawString(52, 42, (char *)L(PS_REC_TITLE));
            char rows[4][128];
            snprintf(rows[0], 128, "%s%s", L(PS_REC_URL), g_cfg.server_url);
            snprintf(rows[1], 128, "%s%s >", L(PS_REC_LANG), kLangNames[g_lang_idx]);
            snprintf(rows[2], 128, "%s", L(PS_REC_TEST));
            snprintf(rows[3], 128, "%s", L(PS_REC_RET));
            for (int i = 0; i < 4; i++) {
                float y = 138.0f + i * 52.0f;
                if (i == g_rec_sel) draw_rect(52, y - 8, VW - 104, 38, rgba32(255, 255, 255, 38));
                SetFontSize(14, 18);
                SetFontColor(i == g_rec_sel ? rgba32(255, 255, 255, 255) : rgba32(185, 194, 210, 255), 0);
                DrawString(68, y, rows[i]);
            }
        } else if (g_screen == SCR_XMB) {
            float ce = (float)g_active_cat - g_cat_scroll;
            g_cat_scroll = fabsf(ce) < 0.001f ? (float)g_active_cat : (g_cat_scroll + ce * 0.20f);
            float ty = g_item_cnt[g_active_cat] > 0 ? (float)g_sel_item[g_active_cat] : 0.0f;
            float ie = ty - g_item_scroll;
            g_item_scroll = fabsf(ie) < 0.001f ? ty : (g_item_scroll + ie * 0.22f);

            draw_ps3_bg(dt, 1.0f);
            draw_tex(&g_icons[ICO_JELLYFIN], 24, 14, 26, 26, rgba32(245, 250, 255, 235));
            SetFontSize(16, 20);
            SetFontColor(rgba32(245, 250, 255, 235), 0);
            DrawString(56, 17, "JellyXMB PS3 1080p");
            SetFontSize(12, 16);
            SetFontColor(rgba32(185, 222, 255, 215), 0);
            DrawString(245, 20, g_connected ? g_srv_name : (char *)L(PS_OFFLINE));

            const char *clabs[6] = { L(PS_CAT_SRV), L(PS_CAT_RES), L(PS_CAT_MOV), L(PS_CAT_TV), L(PS_CAT_MUS), L(PS_CAT_SET) };
            for (int i = 0; i < 6; i++) {
                float cx = 164.0f + ((float)i - g_cat_scroll) * 116.0f;
                if (cx < -60.0f || cx > VW + 60.0f) continue;
                float d = fabsf((float)i - g_cat_scroll);
                float f = d < 1.0f ? (1.0f - d) : 0.0f;
                f = f * f * (3.0f - 2.0f * f);
                float sz = 46.0f + 26.0f * f;
                draw_tex(&g_icons[i], cx - sz * 0.5f, 106.0f - sz * 0.5f, sz, sz, rgba32(255, 255, 255, (u8)(135.0f + 120.0f * f)));
                if (f > 0.1f) {
                    SetFontSize(13, 17);
                    SetFontColor(rgba32(255, 255, 255, (u8)(f * 255.0f)), 0);
                    DrawString(cx - 28.0f, 148.0f, (char *)clabs[i]);
                }
            }

            float fy = 242.0f;
            if (g_item_cnt[g_active_cat] > 0) {
                float pulse = 0.5f + 0.5f * sinf(g_wave_t * 2.7f);
                draw_rect(128, fy - 24, 410, 50, rgba32(255, 255, 255, (u8)(24.0f + pulse * 12.0f)));
                draw_rect(128, fy - 24, 410, 1, rgba32(255, 255, 255, 70));
                draw_rect(128, fy + 25, 410, 1, rgba32(255, 255, 255, 50));

                for (int i = 0; i < g_item_cnt[g_active_cat]; i++) {
                    float y = fy + ((float)i - g_item_scroll) * 58.0f;
                    if (y < 168.0f || y > VH - 48.0f) continue;
                    float rd = fabsf((float)i - g_item_scroll);
                    float rf = rd < 1.0f ? (1.0f - rd) : 0.0f;
                    rf = rf * rf * (3.0f - 2.0f * rf);
                    Ps3Item *it = &g_items[g_active_cat][i];
                    IconId ri = ICO_FOLDER;
                    if (g_active_cat == 0) ri = (i == 0 ? ICO_REFRESH : (i == 1 ? ICO_WRENCH : (i == 2 ? ICO_AUTH : ICO_POWER)));
                    else if (g_active_cat == 5) ri = (i == 0 ? ICO_NETWORK : (i == 1 ? ICO_SETTINGS : (i == 2 ? ICO_SOUND : (i == 3 ? ICO_VIDEO : ICO_WRENCH))));
                    else if (it->type == 1) ri = ICO_MOVIES;
                    else if (it->type == 3) ri = ICO_MUSIC;
                    float isz = 28.0f + 10.0f * rf;
                    draw_tex(&g_icons[ri], 150.0f - isz * 0.5f, y - isz * 0.5f, isz, isz, rgba32(255, 255, 255, (u8)(145.0f + 110.0f * rf)));
                    SetFontSize(i == g_sel_item[g_active_cat] ? 15 : 13, i == g_sel_item[g_active_cat] ? 19 : 17);
                    SetFontColor(rgba32(255, 255, 255, (u8)(172.0f + 83.0f * rf)), 0);
                    DrawString(184.0f, y - 12.0f, it->name);
                    if (rf > 0.2f && it->subtitle[0]) {
                        SetFontSize(11, 14);
                        SetFontColor(rgba32(195, 224, 255, (u8)(210.0f * rf)), 0);
                        DrawString(184.0f, y + 8.0f, it->subtitle);
                    }
                }
            }

            draw_rect(564, 160, 258, 294, rgba32(4, 14, 28, 134));
            draw_rect(564, 160, 258, 1, rgba32(255, 255, 255, 28));
            draw_rect(564, 453, 258, 1, rgba32(255, 255, 255, 22));
            IconId fb = (g_active_cat == 0 ? ICO_JELLYFIN : (g_active_cat == 5 ? ICO_SETTINGS : (g_active_cat == 4 ? ICO_MUSIC : ICO_MOVIES)));
            draw_tex(&g_icons[fb], 693 - 42, 230, 84, 84, rgba32(240, 248, 255, 215));

            draw_rect(0, VH - 38, VW, 38, rgba32(0, 0, 0, 140));
            draw_rect(0, VH - 38, VW, 1, rgba32(255, 255, 255, 24));
            SetFontSize(12, 16);
            SetFontColor(rgba32(242, 246, 255, 240), 0);
            DrawString(28, VH - 26, (char *)L(PS_HINT));

            if (g_toast_t > 0.0f && g_toast[0]) {
                draw_rect(VW - 360, VH - 78, 336, 32, rgba32(10, 28, 64, 225));
                SetFontSize(12, 16);
                SetFontColor(rgba32(255, 255, 255, 255), 0);
                DrawString(VW - 348, VH - 70, g_toast);
            }
        } else if (g_screen == SCR_GAMEBOOT) {
            if (g_phase_t >= 2.22f) {
                g_screen = SCR_XMB;
                snprintf(g_toast, sizeof(g_toast), "Gameboot complete: %s", g_gb_title);
                g_toast_t = 2.5f;
            } else if (g_phase_t < 0.50f) {
                float u = g_phase_t / 0.50f, inv = 1.0f - u;
                draw_ps3_bg(dt * 3.0f, inv * inv);
                draw_rect(0, 0, VW, VH, rgba32(0, 0, 0, (u8)(u * u * 255.0f)));
                float fl = sinf(u * 3.14159265f);
                float sw = VW * (0.25f + u * 0.95f);
                draw_rect((VW - sw) * 0.5f, VH * 0.5f - 1.0f, sw, 2.0f, rgba32(240, 248, 255, (u8)(fl * 145.0f)));
            } else {
                float sc = 1.0f, al = 0.0f;
                if (g_phase_t < 1.363f) { float u = (g_phase_t - 0.50f) / 0.863f, inv = 1.0f - u, e = 1.0f - inv * inv * inv; sc = 0.938f + 0.062f * e; al = e; }
                else if (g_phase_t < 1.720f) { sc = 1.0f; al = 1.0f; }
                else if (g_phase_t < 1.894f) { float u = (g_phase_t - 1.720f) / 0.174f, e = u * u; sc = 1.0f + 0.284f * e; al = 1.0f - e; }
                if (al > 0.004f) {
                    float dw = 420.0f * sc, dh = 90.0f * sc;
                    draw_tex(&g_icons[ICO_GAMEBOOT], VW * 0.5f - dw * 0.5f, VH * 0.5f - dh * 0.5f - 16.0f, dw, dh, rgba32(255, 255, 255, (u8)(al * 255.0f)));
                    SetFontAutoCenter(1);
                    SetFontSize(14, 18);
                    SetFontColor(rgba32(226, 234, 246, (u8)(al * 200.0f)), 0);
                    DrawString(0, VH * 0.5f + 54.0f, g_gb_title);
                    SetFontAutoCenter(0);
                }
            }
        } else if (g_screen == SCR_MUSIC) {
            g_mus_t += dt;
            if (g_mus_vis == 0) {
                draw_rect(0, 0, VW, VH, rgba32(2, 5, 14, 255));
                draw_tex(&g_icons[ICO_EARTH_DISK], VW * 0.5f - 180.0f, VH * 0.46f - 180.0f, 360.0f, 360.0f, rgba32(80, 165, 255, 85));
                draw_tex(&g_icons[ICO_EARTH_DISK], 96.0f, 44.0f, 118.0f, 118.0f, rgba32(255, 232, 190, 175));
                float r = 142.0f + 5.0f * sinf(g_mus_t * 2.0f);
                const RsxTex *et = &g_icons[ICO_GAIA_EARTH];
                const RsxTex *ct = &g_icons[ICO_GAIA_CLOUDS];
                if (et->loaded) {
                    tiny3d_SetTexture(0, et->offset, et->w, et->h, et->w * 4, TINY3D_TEX_FORMAT_A8R8G8B8, TEXTURE_LINEAR);
                    float uoff = fmodf(g_mus_t * 0.035f, 1.0f);
                    for (int row = 0; row < 20; row++) {
                        float v0 = (float)row / 20.0f, v1 = (float)(row + 1) / 20.0f;
                        float lat0 = (0.5f - v0) * 3.1415926f, lat1 = (0.5f - v1) * 3.1415926f;
                        float y0 = VH * 0.46f - sinf(lat0) * r, y1 = VH * 0.46f - sinf(lat1) * r;
                        float r0 = cosf(lat0) * r, r1 = cosf(lat1) * r;
                        tiny3d_SetPolygon(TINY3D_TRIANGLE_STRIP);
                        for (int col = 0; col <= 32; col++) {
                            float ang = ((float)col / 32.0f - 0.5f) * 3.1415926f;
                            float s = sinf(ang), c = cosf(ang);
                            float tu = fmodf(uoff + (float)col / 64.0f, 1.0f);
                            float ndl = clamp01(s * -0.58f + c * 0.78f);
                            u8 lv = (u8)(24.0f + 231.0f * ndl);
                            u32 vc = rgba32(lv, lv, lv, 255);
                            tiny3d_VertexPos(VW * 0.5f + s * r0, y0, 0); tiny3d_VertexColor(vc); tiny3d_VertexTexture(tu, v0);
                            tiny3d_VertexPos(VW * 0.5f + s * r1, y1, 0); tiny3d_VertexColor(vc); tiny3d_VertexTexture(tu, v1);
                        }
                        tiny3d_End();
                    }
                }
                if (ct->loaded) {
                    tiny3d_SetTexture(0, ct->offset, ct->w, ct->h, ct->w * 4, TINY3D_TEX_FORMAT_A8R8G8B8, TEXTURE_LINEAR);
                    float coff = fmodf(g_mus_t * 0.052f, 1.0f);
                    for (int row = 0; row < 16; row++) {
                        float v0 = (float)row / 16.0f, v1 = (float)(row + 1) / 16.0f;
                        float lat0 = (0.5f - v0) * 3.1415926f, lat1 = (0.5f - v1) * 3.1415926f;
                        float y0 = VH * 0.46f - sinf(lat0) * (r + 2.0f), y1 = VH * 0.46f - sinf(lat1) * (r + 2.0f);
                        float r0 = cosf(lat0) * (r + 2.0f), r1 = cosf(lat1) * (r + 2.0f);
                        tiny3d_SetPolygon(TINY3D_TRIANGLE_STRIP);
                        for (int col = 0; col <= 24; col++) {
                            float ang = ((float)col / 24.0f - 0.5f) * 3.1415926f;
                            float s = sinf(ang), c = cosf(ang);
                            float tu = fmodf(coff + (float)col / 48.0f, 1.0f);
                            u8 lv = (u8)(40.0f + 215.0f * clamp01(s * -0.58f + c * 0.78f));
                            u32 vc = rgba32(lv, lv, lv, 190);
                            tiny3d_VertexPos(VW * 0.5f + s * r0, y0, 0); tiny3d_VertexColor(vc); tiny3d_VertexTexture(tu, v0);
                            tiny3d_VertexPos(VW * 0.5f + s * r1, y1, 0); tiny3d_VertexColor(vc); tiny3d_VertexTexture(tu, v1);
                        }
                        tiny3d_End();
                    }
                }
            } else if (g_mus_vis == 1) {
                draw_rect(0, 0, VW, VH, rgba32(28, 12, 32, 255));
                if (g_icons[ICO_CANYON_NM].loaded) {
                    draw_tex(&g_icons[ICO_CANYON_NM], 0, 190, VW, VH - 190, rgba32(255, 175, 110, 90));
                }
                for (int l = 0; l < 4; l++) {
                    float base = 240.0f + l * 48.0f;
                    u32 col = rgba32((u8)(46 + l * 22), (u8)(18 + l * 12), (u8)(36 + l * 10), 220);
                    tiny3d_SetPolygon(TINY3D_TRIANGLE_STRIP);
                    for (int i = 0; i <= 48; i++) {
                        float x = (float)i * (VW / 48.0f);
                        float py = base - fabsf(sinf(x * 0.006f + g_mus_t * (0.4f + l * 0.15f) + l)) * (45.0f + l * 10.0f);
                        tiny3d_VertexPos(x, py, 0); tiny3d_VertexColor(col);
                        tiny3d_VertexPos(x, VH, 0); tiny3d_VertexColor(col);
                    }
                    tiny3d_End();
                }
            } else {
                draw_ps3_bg(dt * 1.8f, 1.0f);
                draw_tex(&g_icons[ICO_LINES_IRID], 0, 0, VW, VH, rgba32(255, 255, 255, 48));
            }
            draw_rect(0, VH - 68, VW, 68, rgba32(0, 0, 0, 155));
            SetFontSize(16, 20);
            SetFontColor(rgba32(255, 255, 255, 255), 0);
            DrawString(28, VH - 56, g_mus_title);
            const char *vn[3] = { "Gaia HD (earth.qrc)", "Canyon (canyon.qrc)", "XMB Ribbons (lines.qrc)" };
            char info[96];
            snprintf(info, sizeof(info), "Visualizer: %s  (Square/Left/Right, O=Back)", vn[g_mus_vis]);
            SetFontSize(12, 16);
            SetFontColor(rgba32(185, 215, 255, 240), 0);
            DrawString(28, VH - 28, info);
        }

        tiny3d_Flip();
    }

    if (g_curl) curl_easy_cleanup(g_curl);
    curl_global_cleanup();
    SND_End();
    netDeinitialize();
    ioPadEnd();
    return 0;
}
