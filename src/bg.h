#ifndef JELLYXMB_BG_H
#define JELLYXMB_BG_H

#include "assets.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    THEME_AUTO_MONTH = 0,
    THEME_JAN_SILVER,
    THEME_FEB_GOLD,
    THEME_MAR_SPRING,
    THEME_APR_SAKURA,
    THEME_MAY_EMERALD,
    THEME_JUN_VIOLET,
    THEME_JUL_CYAN,
    THEME_AUG_ROYAL,
    THEME_SEP_INDIGO,
    THEME_OCT_AMBER,
    THEME_NOV_BRONZE,
    THEME_DEC_CRIMSON,
    THEME_CLASSIC_BLUE,
    THEME_GRAPHITE,
    THEME_COUNT
} XmbThemeMode;

void bg_init(int initial_theme_mode);
void bg_shutdown(void);
void bg_set_theme_mode(int theme_mode);
int  bg_get_theme_mode(void);
void bg_get_accent_rgb(uint8_t *r, uint8_t *g, uint8_t *b);
void bg_update_and_draw(const JellyXMBAssets *assets, float dt, float brightness);
void bg_draw_brand_logo(const JellyXMBAssets *assets, float x, float y, float icon_size, unsigned int font_size, float alpha);
void bg_draw_wrapped_text(vita2d_font *font, int x, int y, int max_w, int line_h, int max_lines, uint32_t color, unsigned int size, const char *text, bool centered);

#endif
