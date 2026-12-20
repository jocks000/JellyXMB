#include "boot.h"
#include "audio.h"
#include "bg.h"
#include "i18n.h"

#include <math.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/libime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>

#define SCREEN_W 960
#define SCREEN_H 544

static const char *kBootWarningText =
    "WARNING: The developer of this client does not condone piracy. "
    "However, you are legally warned that you are about to enjoy this app way too much.";

static float clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static void utf8_to_utf16(const char *src, SceWChar16 *dst, size_t max_chars) {
    size_t out = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p && out + 1 < max_chars) {
        uint32_t cp = 0;
        if (*p < 0x80) {
            cp = *p++;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            cp = ((uint32_t)(p[0] & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
            p += 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
            cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (uint32_t)(p[2] & 0x3F);
            p += 3;
        } else {
            p++;
            continue;
        }
        dst[out++] = (SceWChar16)cp;
    }
    dst[out] = 0;
}

static void utf16_to_utf8(const SceWChar16 *src, char *dst, size_t dst_sz) {
    size_t out = 0;
    while (*src && out + 1 < dst_sz) {
        uint32_t cp = *src++;
        if (cp < 0x80) {
            dst[out++] = (char)cp;
        } else if (cp < 0x800 && out + 2 < dst_sz) {
            dst[out++] = (char)(0xC0 | (cp >> 6));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        } else if (out + 3 < dst_sz) {
            dst[out++] = (char)(0xE0 | (cp >> 12));
            dst[out++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[out++] = (char)(0x80 | (cp & 0x3F));
        } else {
            break;
        }
    }
    dst[out] = '\0';
}

static bool run_os_keyboard(const char *title_utf8, char *buf, size_t buf_sz, bool is_url, bool is_password) {
    const size_t max_len = (buf_sz > 1) ? (buf_sz - 1) : 1;
    SceWChar16 *title_u16 = (SceWChar16 *)calloc(SCE_IME_DIALOG_MAX_TITLE_LENGTH + 1, sizeof(SceWChar16));
    SceWChar16 *init_u16  = (SceWChar16 *)calloc(max_len + 1, sizeof(SceWChar16));
    SceWChar16 *res_u16   = (SceWChar16 *)calloc(max_len + 1, sizeof(SceWChar16));
    if (!title_u16 || !init_u16 || !res_u16) {
        free(title_u16); free(init_u16); free(res_u16);
        return false;
    }

    utf8_to_utf16(title_utf8, title_u16, SCE_IME_DIALOG_MAX_TITLE_LENGTH);
    utf8_to_utf16(buf, init_u16, max_len + 1);

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0;
    param.languagesForced    = SCE_FALSE;
    param.type               = is_url ? SCE_IME_TYPE_URL : (is_password ? SCE_IME_TYPE_BASIC_LATIN : SCE_IME_TYPE_DEFAULT);
    param.option             = 0;
    param.dialogMode         = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    param.textBoxMode        = is_password ? SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD : SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    param.title              = title_u16;
    param.maxTextLength      = (SceUInt32)max_len;
    param.initialText        = init_u16;
    param.inputTextBuffer    = res_u16;

    if (sceImeDialogInit(&param) < 0) {
        free(title_u16); free(init_u16); free(res_u16);
        return false;
    }

    while (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(6, 7, 10, 255));
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
    }

    SceImeDialogResult res;
    memset(&res, 0, sizeof(res));
    sceImeDialogGetResult(&res);
    sceImeDialogTerm();

    bool ok = (res.result == SCE_COMMON_DIALOG_RESULT_OK);
    if (ok) {
        utf16_to_utf8(res_u16, buf, buf_sz);
        size_t sl = strlen(buf);
        while (sl > 0 && (buf[sl - 1] == ' ' || buf[sl - 1] == '\t' || buf[sl - 1] == '\r' || buf[sl - 1] == '\n')) buf[--sl] = '\0';
        if (is_url && buf[0] && strstr(buf, "://") == NULL) {
            char tmp[256];
            snprintf(tmp, sizeof(tmp), "http://%.240s", buf);
            snprintf(buf, buf_sz, "%.*s", (int)(buf_sz - 1), tmp);
        }
        audio_play(XMB_SND_DECIDE);
    } else {
        audio_play(XMB_SND_CANCEL);
    }

    free(title_u16); free(init_u16); free(res_u16);
    return ok;
}

void boot_run_sequence(const JellyXMBAssets *assets) {
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));

    audio_play(XMB_SND_COLDBOOT);

    const float splash_dur = 5.0f;
    float t = 0.0f;
    vita2d_font *fnt = assets->font_regular ? assets->font_regular : assets->font_light;
    const float icon_sz = 58.0f;
    const unsigned int font_sz = 46;
    const int txt_w = fnt ? vita2d_font_text_width(fnt, font_sz, "JellyXMB") : 170;
    const float lx = ((float)SCREEN_W - (icon_sz + icon_sz * 0.24f + (float)txt_w)) * 0.5f;

    while (t < splash_dur) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;
        if (t > 1.6f && (pressed & (SCE_CTRL_CROSS | SCE_CTRL_START))) break;

        float bg_fade    = clamp01(t / 1.1f);
        float logo_in    = clamp01((t - 0.65f) / 1.15f);
        float logo_out   = clamp01((splash_dur - t) / 0.85f);
        float logo_alpha = logo_in * logo_out;
        float ly = ((float)SCREEN_H - icon_sz) * 0.5f - 8.0f + (1.0f - logo_in) * 6.0f;

        vita2d_start_drawing();
        vita2d_clear_screen();
        bg_update_and_draw(assets, 0.016f, bg_fade);
        bg_draw_brand_logo(assets, lx, ly, icon_sz, font_sz, logo_alpha);
        vita2d_end_drawing();
        vita2d_swap_buffers();
        t += 0.016f;
    }

    const float warn_dur = 5.2f;
    t = 0.0f;
    const char *hint = i18n_str(STR_PRESS_X_CONTINUE);
    const int hw = assets->font_light ? vita2d_font_text_width(assets->font_light, 16, hint) : 0;

    while (t < warn_dur) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;
        if (t > 1.2f && (pressed & (SCE_CTRL_CROSS | SCE_CTRL_START))) {
            audio_play(XMB_SND_DECIDE);
            break;
        }

        float a = clamp01(t / 0.65f) * clamp01((warn_dur - t) / 0.65f);

        vita2d_start_drawing();
        vita2d_clear_screen();
        bg_update_and_draw(assets, 0.016f, 0.42f);
        vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 4, 12, 175));

        uint8_t line_a = (uint8_t)(a * 95.0f);
        vita2d_draw_rectangle(140, 174, SCREEN_W - 280, 1, RGBA8(220, 232, 255, line_a));
        vita2d_draw_rectangle(140, 368, SCREEN_W - 280, 1, RGBA8(220, 232, 255, line_a));
        bg_draw_brand_logo(assets, (SCREEN_W - 168) * 0.5f, 118, 28.0f, 24, a * 0.85f);

        if (fnt) {
            bg_draw_wrapped_text(fnt, 150, 224, SCREEN_W - 300, 32, 5, RGBA8(240, 244, 252, (uint8_t)(a * 240.0f)), 20, kBootWarningText, true);
        }

        if (t > 1.2f && assets->font_light) {
            float pulse = 0.55f + 0.45f * sinf(t * 3.5f);
            vita2d_font_draw_text(assets->font_light, (SCREEN_W - hw) / 2, 430, RGBA8(205, 220, 245, (uint8_t)(a * pulse * 210.0f)), 16, hint);
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
        t += 0.016f;
    }

    audio_release_coldboot();
}

void boot_run_gameboot(const JellyXMBAssets *assets, const char *title, bool direct_play) {
    SceCtrlData pad, old_pad;
    sceCtrlPeekBufferPositive(0, &old_pad, 1);

    vita2d_texture *logo_tex = assets_load_image_file("app0:/assets/icons/ui/gameboot_logo.png");
    if (logo_tex) {
        vita2d_texture_set_filters(logo_tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    }
    const float logo_w = logo_tex ? (float)vita2d_texture_get_width(logo_tex) : 420.0f;
    const float logo_h = logo_tex ? (float)vita2d_texture_get_height(logo_tex) : 90.0f;

    char clean_title[72];
    if (title && title[0]) {
        snprintf(clean_title, sizeof(clean_title), "%.68s", title);
    } else {
        clean_title[0] = '\0';
    }
    const char *mode_txt = direct_play ? "720p  |  Direct Play" : "720p  |  Transcode";

    vita2d_font *fnt_light = assets->font_light ? assets->font_light : assets->font_regular;
    const int title_w = (fnt_light && clean_title[0]) ? vita2d_font_text_width(fnt_light, 19, clean_title) : 0;
    const int mode_w  = fnt_light ? vita2d_font_text_width(fnt_light, 13, mode_txt) : 0;

    audio_play_oneshot_file("app0:/assets/sounds/gameboot.wav");

    const float total_dur = 2.22f;
    float t = 0.0f;

    while (t < total_dur) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;
        if (t > 0.35f && (pressed & SCE_CTRL_START)) break;

        vita2d_start_drawing();
        vita2d_clear_screen();

        if (t < 0.50f) {
            float u = t / 0.50f;
            float inv = 1.0f - u;
            bg_update_and_draw(assets, 0.048f, inv * inv);
            vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, (uint8_t)(u * u * 255.0f)));

            float flash = sinf(u * 3.14159265f);
            float streak_h = 2.0f + flash * 14.0f;
            float streak_w = (float)SCREEN_W * (0.25f + u * 0.95f);
            float sx = ((float)SCREEN_W - streak_w) * 0.5f;
            vita2d_draw_rectangle(sx, (float)SCREEN_H * 0.5f - streak_h * 0.5f, streak_w, streak_h,
                                  RGBA8(210, 228, 255, (uint8_t)(flash * 52.0f)));
            vita2d_draw_rectangle(sx, (float)SCREEN_H * 0.5f - 1.0f, streak_w, 2.0f,
                                  RGBA8(245, 250, 255, (uint8_t)(flash * 140.0f)));
            vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(225, 238, 255, (uint8_t)(flash * flash * 42.0f)));
        } else {
            vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 255));

            float scale = 1.0f;
            float alpha = 0.0f;
            float txt_alpha = 0.0f;

            if (t < 1.363f) {
                float u = (t - 0.500f) / 0.863f;
                float inv = 1.0f - u;
                float ease = 1.0f - inv * inv * inv;
                scale = 0.938f + 0.062f * ease;
                alpha = ease;
                txt_alpha = clamp01((t - 0.650f) / 0.600f);
            } else if (t < 1.720f) {
                scale = 1.0f;
                alpha = 1.0f;
                txt_alpha = 1.0f;
            } else if (t < 1.894f) {
                float u = (t - 1.720f) / 0.174f;
                float ease = u * u;
                scale = 1.0f + 0.284f * ease;
                alpha = 1.0f - ease;
                txt_alpha = 1.0f - ease;
            }

            if (alpha > 0.004f) {
                float cx = (float)SCREEN_W * 0.5f;
                float cy = (float)SCREEN_H * 0.5f - 18.0f;
                float aura_w = 560.0f * scale;
                float aura_h = 136.0f * scale;
                vita2d_texture *spark = assets->icons[ICON_PARTICLE_SPARK];
                if (spark) {
                    float sp_w = (float)vita2d_texture_get_width(spark);
                    float sp_h = (float)vita2d_texture_get_height(spark);
                    vita2d_draw_texture_tint_scale(
                        spark,
                        cx - aura_w * 0.5f,
                        cy - aura_h * 0.5f,
                        aura_w / sp_w,
                        aura_h / sp_h,
                        RGBA8(165, 205, 255, (uint8_t)(alpha * 38.0f))
                    );
                }

                uint8_t a8 = (uint8_t)(alpha * 255.0f);
                if (logo_tex) {
                    float dw = logo_w * scale;
                    float dh = logo_h * scale;
                    vita2d_draw_texture_tint_scale(
                        logo_tex,
                        cx - dw * 0.5f,
                        cy - dh * 0.5f,
                        scale,
                        scale,
                        RGBA8(255, 255, 255, a8)
                    );
                } else {
                    bg_draw_brand_logo(assets, cx - 140.0f, cy - 28.0f, 56.0f, 44, alpha);
                }

                if (fnt_light && txt_alpha > 0.01f) {
                    float line_w = 240.0f * (0.75f + 0.25f * txt_alpha) * scale;
                    vita2d_draw_rectangle(cx - line_w * 0.5f, cy + 56.0f, line_w, 1.0f,
                                          RGBA8(215, 230, 255, (uint8_t)(txt_alpha * 78.0f)));
                    if (clean_title[0]) {
                        vita2d_font_draw_text(fnt_light, (SCREEN_W - title_w) / 2, (int)(cy + 84.0f),
                                              RGBA8(226, 234, 246, (uint8_t)(txt_alpha * 195.0f)), 19, clean_title);
                    }
                    vita2d_font_draw_text(fnt_light, (SCREEN_W - mode_w) / 2, (int)(cy + 108.0f),
                                          RGBA8(165, 185, 215, (uint8_t)(txt_alpha * 125.0f)), 13, mode_txt);
                }
            }
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
        t += 0.016f;
    }

    if (logo_tex) {
        vita2d_wait_rendering_done();
        vita2d_free_texture(logo_tex);
    }
}

bool boot_run_recovery_setup(JellyXMBConfig *cfg, const JellyXMBAssets *assets, JellyfinStatus *status, bool is_first_boot) {
    const int kMenuCount = 6;
    int selected = 0;
    char feedback[256] = "";
    bool feedback_err  = false;

    SceCtrlData pad, old_pad;
    sceCtrlPeekBufferPositive(0, &old_pad, 1);

    while (1) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        if (pressed & SCE_CTRL_UP) {
            selected = (selected + kMenuCount - 1) % kMenuCount;
            audio_play(XMB_SND_CURSOR);
        } else if (pressed & SCE_CTRL_DOWN) {
            selected = (selected + 1) % kMenuCount;
            audio_play(XMB_SND_CURSOR);
        } else if (selected == 3 && (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))) {
            int cur = (int)i18n_get_lang();
            cur = (pressed & SCE_CTRL_RIGHT) ? ((cur + 1) % LANG_COUNT) : ((cur + LANG_COUNT - 1) % LANG_COUNT);
            i18n_set_lang((JellyXMBLang)cur);
            snprintf(cfg->language, sizeof(cfg->language), "%s", i18n_lang_to_code((JellyXMBLang)cur));
            config_save(cfg);
            audio_play(XMB_SND_CURSOR);
        } else if (!is_first_boot && (pressed & SCE_CTRL_CIRCLE)) {
            audio_play(XMB_SND_CANCEL);
            return false;
        } else if (pressed & SCE_CTRL_CROSS) {
            audio_play(XMB_SND_DECIDE);
            if (selected == 0) {
                if (run_os_keyboard(i18n_str(STR_IME_TITLE_SERVER), cfg->server_url, sizeof(cfg->server_url), true, false)) {
                    cfg->access_token[0] = '\0';
                    cfg->user_id[0]      = '\0';
                }
                sceCtrlPeekBufferPositive(0, &old_pad, 1);
            } else if (selected == 1) {
                if (run_os_keyboard(i18n_str(STR_IME_TITLE_USER), cfg->username, sizeof(cfg->username), false, false)) {
                    cfg->access_token[0] = '\0';
                    cfg->user_id[0]      = '\0';
                }
                sceCtrlPeekBufferPositive(0, &old_pad, 1);
            } else if (selected == 2) {
                if (run_os_keyboard(i18n_str(STR_IME_TITLE_PASS), cfg->password, sizeof(cfg->password), false, true)) {
                    cfg->access_token[0] = '\0';
                    cfg->user_id[0]      = '\0';
                }
                sceCtrlPeekBufferPositive(0, &old_pad, 1);
            } else if (selected == 3) {
                JellyXMBLang next = (JellyXMBLang)(((int)i18n_get_lang() + 1) % LANG_COUNT);
                i18n_set_lang(next);
                snprintf(cfg->language, sizeof(cfg->language), "%s", i18n_lang_to_code(next));
                config_save(cfg);
            } else if (selected == 4) {
                vita2d_start_drawing();
                vita2d_clear_screen();
                vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(6, 7, 10, 255));
                if (assets->font_regular) {
                    const char *msg = i18n_str(STR_REC_CONNECTING);
                    int w = vita2d_font_text_width(assets->font_regular, 22, msg);
                    vita2d_font_draw_text(assets->font_regular, (SCREEN_W - w) / 2, SCREEN_H / 2, RGBA8(235, 240, 255, 240), 22, msg);
                }
                vita2d_end_drawing();
                vita2d_swap_buffers();

                if (!jellyfin_ping(cfg, status)) {
                    audio_play(XMB_SND_SYSTEM_NG);
                    snprintf(feedback, sizeof(feedback), i18n_str(STR_REC_ERR_CONNECT), status->last_error);
                    feedback_err = true;
                } else if (!jellyfin_authenticate(cfg, status)) {
                    audio_play(XMB_SND_SYSTEM_NG);
                    snprintf(feedback, sizeof(feedback), i18n_str(STR_REC_ERR_AUTH), status->server_name, status->last_error);
                    feedback_err = true;
                } else {
                    cfg->first_boot_done = true;
                    config_save(cfg);
                    audio_play(XMB_SND_SYSTEM_OK);
                    return true;
                }
            } else if (selected == 5) {
                cfg->first_boot_done = true;
                config_save(cfg);
                audio_play(XMB_SND_CATEGORY_DECIDE);
                return true;
            }
        }

        vita2d_start_drawing();
        vita2d_clear_screen();

        vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(6, 7, 10, 255));
        vita2d_draw_rectangle(56, 78, SCREEN_W - 112, 1, RGBA8(200, 210, 230, 125));
        vita2d_draw_rectangle(56, SCREEN_H - 54, SCREEN_W - 112, 1, RGBA8(200, 210, 230, 125));

        bg_draw_brand_logo(assets, 60, 24, 34.0f, 26, 0.92f);
        if (assets->font_light) {
            const char *mode_txt = i18n_str(is_first_boot ? STR_REC_TITLE_FIRST : STR_REC_TITLE_EDIT);
            int mw = vita2d_font_text_width(assets->font_light, 17, mode_txt);
            vita2d_font_draw_text(assets->font_light, SCREEN_W - 60 - mw, 52, RGBA8(190, 200, 220, 210), 17, mode_txt);
        }

        if (assets->font_regular) {
            vita2d_font_draw_text(assets->font_regular, 84, 114, RGBA8(195, 205, 225, 225), 16, i18n_str(STR_REC_SUBTITLE));
        }

        char masked_pw[32];
        size_t pwlen = strlen(cfg->password);
        if (pwlen == 0) {
            snprintf(masked_pw, sizeof(masked_pw), "%s", i18n_str(STR_REC_EMPTY));
        } else {
            if (pwlen > 16) pwlen = 16;
            memset(masked_pw, '*', pwlen);
            masked_pw[pwlen] = '\0';
        }

        char lang_val[32];
        snprintf(lang_val, sizeof(lang_val), "< %s >", i18n_lang_display_name(i18n_get_lang()));

        const char *labels[6] = {
            i18n_str(STR_REC_OPT_SERVER),
            i18n_str(STR_REC_OPT_USER),
            i18n_str(STR_REC_OPT_PASS),
            i18n_str(STR_REC_OPT_LANG),
            i18n_str(STR_REC_OPT_CONNECT),
            i18n_str(STR_REC_OPT_OFFLINE)
        };
        const char *values[6] = {
            cfg->server_url,
            cfg->username[0] ? cfg->username : i18n_str(STR_REC_UNSET),
            masked_pw,
            lang_val,
            "",
            ""
        };

        for (int i = 0; i < kMenuCount; i++) {
            float y = 158.0f + i * 46.0f;
            bool sel = (i == selected);

            if (sel) {
                vita2d_draw_rectangle(74, y - 24, SCREEN_W - 148, 38, RGBA8(255, 255, 255, 28));
                vita2d_draw_rectangle(74, y - 24, 4, 38, RGBA8(220, 235, 255, 230));
            }

            vita2d_font *f = sel && assets->font_bold ? assets->font_bold : assets->font_regular;
            if (f) {
                uint32_t col = sel ? RGBA8(255, 255, 255, 255) : RGBA8(185, 192, 205, 210);
                vita2d_font_draw_text(f, 92, (int)y, col, sel ? 20 : 18, labels[i]);
            }

            if (values[i][0] && assets->font_light) {
                char val_trunc[48];
                snprintf(val_trunc, sizeof(val_trunc), "%.44s%s", values[i], strlen(values[i]) > 44 ? "..." : "");
                int vw = vita2d_font_text_width(assets->font_light, 17, val_trunc);
                uint32_t vcol = sel ? RGBA8(170, 215, 255, 250) : RGBA8(140, 150, 170, 190);
                vita2d_font_draw_text(assets->font_light, SCREEN_W - 92 - vw, (int)y, vcol, 17, val_trunc);
            }
        }

        if (feedback[0] && assets->font_regular) {
            uint32_t fc = feedback_err ? RGBA8(255, 135, 135, 245) : RGBA8(150, 245, 180, 245);
            bg_draw_wrapped_text(assets->font_regular, 84, 444, SCREEN_W - 168, 22, 2, fc, 16, feedback, false);
        }

        int hx = 60;
        if (assets->icons[ICON_BTN_CROSS]) vita2d_draw_texture_scale(assets->icons[ICON_BTN_CROSS], hx, SCREEN_H - 40, 0.85f, 0.85f);
        if (assets->font_regular) {
            vita2d_font_draw_text(assets->font_regular, hx + 28, SCREEN_H - 22, RGBA8(225, 232, 245, 225), 16, i18n_str(STR_REC_HINT_CONFIRM));
        }
        if (!is_first_boot) {
            if (assets->icons[ICON_BTN_CIRCLE]) vita2d_draw_texture_scale(assets->icons[ICON_BTN_CIRCLE], hx + 225, SCREEN_H - 40, 0.85f, 0.85f);
            if (assets->font_regular) {
                vita2d_font_draw_text(assets->font_regular, hx + 253, SCREEN_H - 22, RGBA8(225, 232, 245, 225), 16, i18n_str(STR_REC_HINT_BACK));
            }
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }
}
