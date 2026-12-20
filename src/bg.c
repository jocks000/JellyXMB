#include "bg.h"

#include <math.h>
#include <psp2/rtc.h>
#include <stdint.h>
#include <string.h>

#define SCREEN_W      960
#define SCREEN_H      544
#define PARTICLE_MAX  56
#define GRAD_TEX_W    8
#define GRAD_TEX_H    256
#define WAVE_SEGS     80

typedef struct {
    float top_r, top_g, top_b;
    float bot_r, bot_g, bot_b;
    float wave_r, wave_g, wave_b;
} ThemePalette;

static const ThemePalette kPalettes[THEME_COUNT] = {
    [THEME_AUTO_MONTH]   = {  20,  68, 142,   8,  24,  66, 155, 208, 255 },
    [THEME_JAN_SILVER]   = { 112, 122, 134,  48,  54,  64, 220, 230, 245 },
    [THEME_FEB_GOLD]     = { 154, 132,  32,  76,  60,  12, 255, 232, 140 },
    [THEME_MAR_SPRING]   = {  58, 138,  48,  22,  68,  24, 175, 245, 165 },
    [THEME_APR_SAKURA]   = { 166,  72, 114,  82,  26,  56, 255, 190, 220 },
    [THEME_MAY_EMERALD]  = {  22, 126,  78,   8,  56,  38, 145, 245, 200 },
    [THEME_JUN_VIOLET]   = {  98,  58, 154,  42,  20,  78, 210, 175, 255 },
    [THEME_JUL_CYAN]     = {  24, 136, 166,   8,  60,  86, 155, 238, 255 },
    [THEME_AUG_ROYAL]    = {  22,  76, 168,   8,  30,  86, 155, 205, 255 },
    [THEME_SEP_INDIGO]   = {  68,  52, 148,  28,  18,  74, 185, 172, 255 },
    [THEME_OCT_AMBER]    = { 168, 114,  28,  84,  48,  10, 255, 215, 135 },
    [THEME_NOV_BRONZE]   = { 118,  74,  44,  54,  30,  16, 235, 190, 155 },
    [THEME_DEC_CRIMSON]  = { 148,  26,  38,  68,   8,  16, 255, 160, 172 },
    [THEME_CLASSIC_BLUE] = {  20,  68, 142,   8,  24,  66, 155, 208, 255 },
    [THEME_GRAPHITE]     = {  46,  50,  58,  16,  18,  22, 195, 205, 220 },
};

static const float kBayer4[4][4] = {
    {  0.0f / 16.0f - 0.5f,  8.0f / 16.0f - 0.5f,  2.0f / 16.0f - 0.5f, 10.0f / 16.0f - 0.5f },
    { 12.0f / 16.0f - 0.5f,  4.0f / 16.0f - 0.5f, 14.0f / 16.0f - 0.5f,  6.0f / 16.0f - 0.5f },
    {  3.0f / 16.0f - 0.5f, 11.0f / 16.0f - 0.5f,  1.0f / 16.0f - 0.5f,  9.0f / 16.0f - 0.5f },
    { 15.0f / 16.0f - 0.5f,  7.0f / 16.0f - 0.5f, 13.0f / 16.0f - 0.5f,  5.0f / 16.0f - 0.5f },
};

typedef struct {
    float x, y;
    float vx, vy;
    float size;
    float base_alpha;
    float phase;
    float pulse_speed;
    int   depth;
} XmbParticle;

static XmbParticle     g_particles[PARTICLE_MAX];
static float           g_wave_time = 0.0f;
static uint32_t        g_rng_state = 0x56495441u;
static bool            g_bg_inited = false;
static int             g_theme_mode = THEME_AUTO_MONTH;
static ThemePalette    g_cur_pal;
static ThemePalette    g_tgt_pal;
static vita2d_texture *g_grad_tex = NULL;
static bool            g_grad_dirty = true;
static float           g_last_bright = -1.0f;
static int             g_rtc_refresh = 0;

static float rand_f01(void) {
    g_rng_state = g_rng_state * 1664525u + 1013904223u;
    return (float)((g_rng_state >> 8) & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

static uint8_t clamp_u8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return (uint8_t)(v + 0.5f);
}

static ThemePalette resolve_target_palette(int mode) {
    if (mode == THEME_AUTO_MONTH) {
        SceDateTime dt;
        sceRtcGetCurrentClockLocalTime(&dt);
        int m = (dt.month >= 1 && dt.month <= 12) ? dt.month : 8;
        ThemePalette p = kPalettes[m];
        if (dt.hour >= 21 || dt.hour < 6) {
            p.top_r *= 0.72f; p.top_g *= 0.72f; p.top_b *= 0.72f;
            p.bot_r *= 0.65f; p.bot_g *= 0.65f; p.bot_b *= 0.65f;
        }
        return p;
    }
    if (mode >= 1 && mode < THEME_COUNT) return kPalettes[mode];
    return kPalettes[THEME_CLASSIC_BLUE];
}

static void spawn_particle(XmbParticle *p, bool random_x) {
    int d = (int)(rand_f01() * 3.0f);
    p->depth       = (d > 2) ? 2 : d;
    float depth_k  = 0.45f + p->depth * 0.35f;
    p->x           = random_x ? (rand_f01() * (float)SCREEN_W) : (-18.0f - rand_f01() * 40.0f);
    p->y           = 30.0f + rand_f01() * (float)(SCREEN_H - 60);
    p->vx          = (9.0f + rand_f01() * 18.0f) * depth_k;
    p->vy          = (-6.0f - rand_f01() * 10.0f) * depth_k;
    p->size        = (0.28f + rand_f01() * 0.58f) * depth_k;
    p->base_alpha  = (0.22f + rand_f01() * 0.50f) * (0.65f + p->depth * 0.18f);
    p->phase       = rand_f01() * 6.283185f;
    p->pulse_speed = 1.1f + rand_f01() * 2.1f;
}

static void rebuild_gradient_tex(float brightness) {
    if (!g_grad_tex) return;
    uint32_t *pix = (uint32_t *)vita2d_texture_get_datap(g_grad_tex);
    unsigned int stride = vita2d_texture_get_stride(g_grad_tex) >> 2;
    const float inv_h = 1.0f / (float)(GRAD_TEX_H - 1);
    for (int y = 0; y < GRAD_TEX_H; y++) {
        float k = (float)y * inv_h;
        float r0 = (g_cur_pal.top_r + (g_cur_pal.bot_r - g_cur_pal.top_r) * k) * brightness;
        float g0 = (g_cur_pal.top_g + (g_cur_pal.bot_g - g_cur_pal.top_g) * k) * brightness;
        float b0 = (g_cur_pal.top_b + (g_cur_pal.bot_b - g_cur_pal.top_b) * k) * brightness;
        uint32_t *row = pix + y * stride;
        for (int x = 0; x < GRAD_TEX_W; x++) {
            float d = kBayer4[y & 3][x & 3];
            row[x] = RGBA8(clamp_u8(r0 + d), clamp_u8(g0 + d), clamp_u8(b0 + d), 255);
        }
    }
    g_grad_dirty  = false;
    g_last_bright = brightness;
}

void bg_init(int initial_theme_mode) {
    g_theme_mode = (initial_theme_mode >= 0 && initial_theme_mode < THEME_COUNT) ? initial_theme_mode : THEME_AUTO_MONTH;
    g_tgt_pal    = resolve_target_palette(g_theme_mode);
    g_cur_pal    = g_tgt_pal;
    g_grad_dirty = true;
    g_rtc_refresh = 0;

    if (!g_grad_tex) {
        g_grad_tex = vita2d_create_empty_texture_format(GRAD_TEX_W, GRAD_TEX_H, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
        if (g_grad_tex) {
            vita2d_texture_set_filters(g_grad_tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        }
    }

    if (g_bg_inited) return;
    g_wave_time = 0.0f;
    for (int i = 0; i < PARTICLE_MAX; i++) spawn_particle(&g_particles[i], true);
    g_bg_inited = true;
}

void bg_shutdown(void) {
    if (g_grad_tex) {
        vita2d_wait_rendering_done();
        vita2d_free_texture(g_grad_tex);
        g_grad_tex = NULL;
    }
    g_bg_inited = false;
}

void bg_set_theme_mode(int theme_mode) {
    if (theme_mode >= 0 && theme_mode < THEME_COUNT) {
        g_theme_mode = theme_mode;
        g_tgt_pal    = resolve_target_palette(g_theme_mode);
        g_grad_dirty = true;
    }
}

int bg_get_theme_mode(void) {
    return g_theme_mode;
}

void bg_get_accent_rgb(uint8_t *r, uint8_t *g, uint8_t *b) {
    if (r) *r = (uint8_t)g_cur_pal.wave_r;
    if (g) *g = (uint8_t)g_cur_pal.wave_g;
    if (b) *b = (uint8_t)g_cur_pal.wave_b;
}

void bg_update_and_draw(const VitaFinAssets *assets, float dt, float brightness) {
    if (!g_bg_inited) bg_init(THEME_AUTO_MONTH);
    if (brightness < 0.0f) brightness = 0.0f;
    if (brightness > 1.0f) brightness = 1.0f;

    g_wave_time += dt;

    if (g_theme_mode == THEME_AUTO_MONTH && (++g_rtc_refresh >= 3600)) {
        g_rtc_refresh = 0;
        g_tgt_pal = resolve_target_palette(g_theme_mode);
    }

    float diff = fabsf(g_cur_pal.top_r - g_tgt_pal.top_r) + fabsf(g_cur_pal.top_g - g_tgt_pal.top_g) +
                 fabsf(g_cur_pal.top_b - g_tgt_pal.top_b) + fabsf(g_cur_pal.bot_r - g_tgt_pal.bot_r);
    if (diff > 0.25f) {
        float lk = dt * 4.5f;
        if (lk > 1.0f) lk = 1.0f;
        g_cur_pal.top_r  += (g_tgt_pal.top_r  - g_cur_pal.top_r)  * lk;
        g_cur_pal.top_g  += (g_tgt_pal.top_g  - g_cur_pal.top_g)  * lk;
        g_cur_pal.top_b  += (g_tgt_pal.top_b  - g_cur_pal.top_b)  * lk;
        g_cur_pal.bot_r  += (g_tgt_pal.bot_r  - g_cur_pal.bot_r)  * lk;
        g_cur_pal.bot_g  += (g_tgt_pal.bot_g  - g_cur_pal.bot_g)  * lk;
        g_cur_pal.bot_b  += (g_tgt_pal.bot_b  - g_cur_pal.bot_b)  * lk;
        g_cur_pal.wave_r += (g_tgt_pal.wave_r - g_cur_pal.wave_r) * lk;
        g_cur_pal.wave_g += (g_tgt_pal.wave_g - g_cur_pal.wave_g) * lk;
        g_cur_pal.wave_b += (g_tgt_pal.wave_b - g_cur_pal.wave_b) * lk;
        g_grad_dirty = true;
    }

    if (g_grad_dirty || fabsf(brightness - g_last_bright) > 0.005f) {
        rebuild_gradient_tex(brightness);
    }

    if (g_grad_tex) {
        vita2d_draw_texture_scale(g_grad_tex, 0.0f, 0.0f, (float)SCREEN_W / (float)GRAD_TEX_W, (float)SCREEN_H / (float)GRAD_TEX_H);
    }

    uint8_t wr = (uint8_t)g_cur_pal.wave_r;
    uint8_t wg = (uint8_t)g_cur_pal.wave_g;
    uint8_t wb = (uint8_t)g_cur_pal.wave_b;

    const float step_x = (float)SCREEN_W / (float)WAVE_SEGS;
    const size_t vcount = (WAVE_SEGS + 1) * 2;
    const uint32_t col_zero = RGBA8(wr, wg, wb, 0);

    for (int layer = 0; layer < 3; layer++) {
        vita2d_color_vertex *v_top = (vita2d_color_vertex *)vita2d_pool_memalign(
            (unsigned int)(vcount * sizeof(vita2d_color_vertex)), sizeof(vita2d_color_vertex));
        vita2d_color_vertex *v_bot = (vita2d_color_vertex *)vita2d_pool_memalign(
            (unsigned int)(vcount * sizeof(vita2d_color_vertex)), sizeof(vita2d_color_vertex));
        if (!v_top || !v_bot) break;

        float amp      = 28.0f + layer * 13.0f;
        float freq     = 0.0038f + layer * 0.0010f;
        float speed    = 0.60f + layer * 0.20f;
        float base_y   = 256.0f + layer * 26.0f;
        float top_fade = 8.0f + layer * 3.0f;
        float bot_fade = 52.0f + layer * 16.0f;
        uint32_t col_ridge = RGBA8(wr, wg, wb, (uint8_t)((38 - layer * 8) * brightness));

        float a1 = g_wave_time * speed + layer * 1.1f;
        float s1 = sinf(a1), c1 = cosf(a1);
        float ds1 = sinf(freq * step_x), dc1 = cosf(freq * step_x);

        float a2 = -g_wave_time * 0.36f + layer * 0.7f;
        float s2 = sinf(a2), c2 = cosf(a2);
        float ds2 = sinf(0.0021f * step_x), dc2 = cosf(0.0021f * step_x);

        for (int i = 0; i <= WAVE_SEGS; i++) {
            float x = (float)i * step_x;
            float y_ridge = base_y + s1 * amp + c2 * 15.0f;
            float h_bot = bot_fade + s2 * 14.0f;

            v_top[i * 2].x = x;
            v_top[i * 2].y = y_ridge - top_fade;
            v_top[i * 2].z = 0.5f;
            v_top[i * 2].color = col_zero;

            v_top[i * 2 + 1].x = x;
            v_top[i * 2 + 1].y = y_ridge;
            v_top[i * 2 + 1].z = 0.5f;
            v_top[i * 2 + 1].color = col_ridge;

            v_bot[i * 2].x = x;
            v_bot[i * 2].y = y_ridge;
            v_bot[i * 2].z = 0.5f;
            v_bot[i * 2].color = col_ridge;

            v_bot[i * 2 + 1].x = x;
            v_bot[i * 2 + 1].y = y_ridge + h_bot;
            v_bot[i * 2 + 1].z = 0.5f;
            v_bot[i * 2 + 1].color = col_zero;

            float ns1 = s1 * dc1 + c1 * ds1;
            float nc1 = c1 * dc1 - s1 * ds1;
            s1 = ns1; c1 = nc1;

            float ns2 = s2 * dc2 + c2 * ds2;
            float nc2 = c2 * dc2 - s2 * ds2;
            s2 = ns2; c2 = nc2;
        }

        vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v_top, vcount);
        vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v_bot, vcount);
    }

    vita2d_texture *spark = assets ? assets->icons[ICON_PARTICLE_SPARK] : NULL;
    uint8_t pr = (uint8_t)(210 + (wr * 45) / 255);
    uint8_t pg = (uint8_t)(210 + (wg * 45) / 255);
    uint8_t pb = (uint8_t)(210 + (wb * 45) / 255);

    for (int i = 0; i < PARTICLE_MAX; i++) {
        XmbParticle *p = &g_particles[i];
        p->x += p->vx * dt;
        p->y += (p->vy + sinf(g_wave_time * 0.9f + p->phase) * 5.0f) * dt;

        if (p->x > SCREEN_W + 24.0f || p->y < -24.0f) {
            spawn_particle(p, false);
            if (p->y < -24.0f) {
                p->x = rand_f01() * (float)SCREEN_W;
                p->y = (float)SCREEN_H + 16.0f;
            }
        }

        float twinkle = 0.52f + 0.48f * sinf(g_wave_time * p->pulse_speed + p->phase);
        uint8_t a = (uint8_t)(p->base_alpha * twinkle * brightness * 255.0f);
        if (a < 4) continue;

        uint32_t tint = RGBA8(pr, pg, pb, a);
        if (spark) {
            float s = p->size;
            float half = 16.0f * s;
            vita2d_draw_texture_tint_scale(spark, p->x - half, p->y - half, s, s, tint);
        } else {
            vita2d_draw_fill_circle(p->x, p->y, 2.0f + p->size * 2.5f, tint);
        }
    }
}

void bg_draw_brand_logo(const VitaFinAssets *assets, float x, float y, float icon_size, unsigned int font_size, float alpha) {
    if (!assets || alpha <= 0.01f) return;
    if (alpha > 1.0f) alpha = 1.0f;

    uint8_t ico_a = (uint8_t)(alpha * 212.0f);
    uint8_t txt_a = (uint8_t)(alpha * 208.0f);

    vita2d_texture *logo = assets->icons[ICON_JELLYFIN_LOGO];
    float text_x = x;
    if (logo) {
        float scale = icon_size / (float)vita2d_texture_get_width(logo);
        vita2d_draw_texture_tint_scale(logo, x, y, scale, scale, RGBA8(245, 250, 255, ico_a));
        text_x = x + icon_size + (icon_size * 0.24f);
    }

    vita2d_font *fnt = assets->font_regular ? assets->font_regular : assets->font_light;
    if (fnt) {
        vita2d_font_draw_text(fnt, (int)text_x, (int)(y + icon_size * 0.78f), RGBA8(245, 250, 255, txt_a), font_size, "VitaFin");
    }
}

void bg_draw_wrapped_text(vita2d_font *font, int x, int y, int max_w, int line_h, int max_lines, uint32_t color, unsigned int size, const char *text, bool centered) {
    if (!font || !text || !text[0]) return;

    char line[256];
    const char *p = text;
    int drawn = 0;

    while (*p && drawn < max_lines) {
        while (*p == ' ' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;

        size_t len = 0;
        size_t last_space = 0;
        const char *scan = p;

        while (*scan && *scan != '\n' && *scan != '\r' && len < sizeof(line) - 4) {
            line[len] = *scan;
            line[len + 1] = '\0';
            if (*scan == ' ') last_space = len;
            if (vita2d_font_text_width(font, size, line) > max_w) {
                if (last_space > 0) len = last_space;
                else if (len > 0)   len--;
                break;
            }
            len++;
            scan++;
        }

        if (len == 0) break;
        line[len] = '\0';
        p += len;
        if (drawn == max_lines - 1 && *p && len > 3) {
            memcpy(line + len - 3, "...", 4);
        }

        int draw_x = x;
        if (centered) {
            draw_x = x + (max_w - vita2d_font_text_width(font, size, line)) / 2;
        }
        vita2d_font_draw_text(font, draw_x, y + drawn * line_h, color, size, line);
        drawn++;
    }
}
