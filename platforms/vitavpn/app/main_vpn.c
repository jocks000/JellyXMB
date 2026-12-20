#include <psp2/apputil.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <vita2d.h>

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

unsigned int _newlib_heap_size_user = 32 * 1024 * 1024;
int sceUserMainThreadStackSize = 1 * 1024 * 1024;

#define SCREEN_W       960
#define SCREEN_H       544
#define VPN_DIR        "ux0:data/VitaVPN"
#define VPN_CFG_PATH   "ux0:data/VitaVPN/config.ini"
#define PLUGIN_SRC     "app0:/plugin/vitavpn.suprx"
#define PLUGIN_DST     "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC "app0:/plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG        "ur0:tai/config.txt"
#define TAI_BAK        "ur0:tai/config.txt.bak"

static char g_status[192] = "Choisissez le VPN par defaut a installer dans Parametres -> Reseau -> VPN.";
static bool g_err = false;
static bool g_installed = false;
static bool g_done_screen = false;
static char g_chosen_label[64] = "";

static char *trim_ws(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = '\0';
    return s;
}

static bool file_exists(const char *path) {
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

static bool copy_file_bin(const char *src, const char *dst) {
    SceUID in = sceIoOpen(src, SCE_O_RDONLY, 0);
    if (in < 0) return false;
    SceUID out = sceIoOpen(dst, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (out < 0) { sceIoClose(in); return false; }
    uint8_t buf[4096];
    SceSSize rd;
    bool ok = true;
    while ((rd = sceIoRead(in, buf, sizeof(buf))) > 0) {
        if (sceIoWrite(out, buf, (SceSize)rd) != rd) { ok = false; break; }
    }
    sceIoClose(out);
    sceIoClose(in);
    return ok;
}

static char *read_text_file(const char *path) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return NULL;
    SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (sz < 0 || sz > 262144) { sceIoClose(fd); return NULL; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { sceIoClose(fd); return NULL; }
    SceSSize rd = (sz > 0) ? sceIoRead(fd, buf, (SceSize)sz) : 0;
    sceIoClose(fd);
    if (rd < 0) { free(buf); return NULL; }
    buf[rd] = '\0';
    return buf;
}

static bool write_text_file(const char *path, const char *txt) {
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return false;
    size_t n = strlen(txt);
    SceSSize wr = sceIoWrite(fd, txt, (SceSize)n);
    sceIoClose(fd);
    return (wr == (SceSize)n);
}

static void refresh_installed(void) {
    g_installed = false;
    if (!file_exists(PLUGIN_DST) || !file_exists(SET_PLUGIN_DST)) return;
    char *txt = read_text_file(TAI_CFG);
    if (txt) {
        if (strstr(txt, "vitavpn.suprx") != NULL && strstr(txt, "vitavpn_settings.suprx") != NULL) {
            g_installed = true;
        }
        free(txt);
    }
}

static void write_initial_vpn_config(int provider, int installed_vpns) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);

    char ts_ip[48] = "192.168.1.100", ts_port[12] = "1055";
    char pv_ip[48] = "192.168.1.100", pv_port[12] = "8888", pv_u[64] = "", pv_p[64] = "";
    char c_ip[48]  = "192.168.1.100", c_port[12]  = "1080", c_u[64]  = "", c_p[64]  = "";
    int pv_mode = 1, bypass_lan = 1;

    char *old = read_text_file(VPN_CFG_PATH);
    if (old) {
        char *p = old;
        while (*p) {
            char *line = p;
            while (*p && *p != '\n' && *p != '\r') p++;
            if (*p) *p++ = '\0';
            while (*p == '\n' || *p == '\r') p++;
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            if (strcmp(k, "ts_ip") == 0) snprintf(ts_ip, sizeof(ts_ip), "%.47s", v);
            else if (strcmp(k, "ts_port") == 0) snprintf(ts_port, sizeof(ts_port), "%.11s", v);
            else if (strcmp(k, "pv_ip") == 0) snprintf(pv_ip, sizeof(pv_ip), "%.47s", v);
            else if (strcmp(k, "pv_port") == 0) snprintf(pv_port, sizeof(pv_port), "%.11s", v);
            else if (strcmp(k, "pv_mode") == 0) pv_mode = atoi(v);
            else if (strcmp(k, "pv_user") == 0) snprintf(pv_u, sizeof(pv_u), "%.63s", v);
            else if (strcmp(k, "pv_pass") == 0) snprintf(pv_p, sizeof(pv_p), "%.63s", v);
            else if (strcmp(k, "custom_ip") == 0) snprintf(c_ip, sizeof(c_ip), "%.47s", v);
            else if (strcmp(k, "custom_port") == 0) snprintf(c_port, sizeof(c_port), "%.11s", v);
            else if (strcmp(k, "custom_user") == 0) snprintf(c_u, sizeof(c_u), "%.63s", v);
            else if (strcmp(k, "custom_pass") == 0) snprintf(c_p, sizeof(c_p), "%.63s", v);
            else if (strcmp(k, "bypass_lan") == 0) bypass_lan = atoi(v);
        }
        free(old);
    }

    int mode = (provider == 0) ? 0 : ((provider == 1) ? (pv_mode ? 1 : 0) : 0);
    const char *sip   = (provider == 0) ? ts_ip   : ((provider == 1) ? pv_ip   : c_ip);
    const char *sport = (provider == 0) ? ts_port : ((provider == 1) ? pv_port : c_port);
    const char *usr   = (provider == 1) ? pv_u    : ((provider >= 2) ? c_u     : "");
    const char *pwd   = (provider == 1) ? pv_p    : ((provider >= 2) ? c_p     : "");
    const char *pname = (provider == 0) ? "Tailscale" : ((provider == 1) ? "ProtonVPN" : "Custom-SOCKS5");

    char out[1536];
    snprintf(out, sizeof(out),
        "enabled=0\nprovider=%d\nmode=%d\nbypass_lan=%d\ninstalled_vpns=%d\n"
        "server_ip=%s\nserver_port=%s\nusername=%s\npassword=%s\n"
        "ts_ip=%s\nts_port=%s\npv_ip=%s\npv_port=%s\npv_mode=%d\npv_user=%s\npv_pass=%s\n"
        "custom_ip=%s\ncustom_port=%s\ncustom_user=%s\ncustom_pass=%s\nprofile_name=%s\n",
        provider, mode, bypass_lan, installed_vpns,
        sip, sport, usr, pwd,
        ts_ip, ts_port, pv_ip, pv_port, pv_mode, pv_u, pv_p,
        c_ip, c_port, c_u, c_p, pname);
    write_text_file(VPN_CFG_PATH, out);
}

static void install_with_choice(int provider, int installed_vpns, const char *label) {
    sceIoMkdir("ur0:tai", 0777);
    if (!copy_file_bin(PLUGIN_SRC, PLUGIN_DST) || !copy_file_bin(SET_PLUGIN_SRC, SET_PLUGIN_DST)) {
        g_err = true;
        snprintf(g_status, sizeof(g_status), "Erreur copie dans ur0:tai/ (activez Unsafe Homebrew dans HENkaku).");
        return;
    }
    if (file_exists(TAI_CFG) && !file_exists(TAI_BAK)) {
        copy_file_bin(TAI_CFG, TAI_BAK);
    }
    char *txt = read_text_file(TAI_CFG);
    size_t cap = (txt ? strlen(txt) : 0) + 512;
    char *out = (char *)calloc(1, cap);
    if (!out) { free(txt); return; }

    bool ins_all = false, ins_set = false;
    if (txt) {
        char *p = txt;
        while (*p) {
            char *line = p;
            while (*p && *p != '\n') p++;
            bool had_nl = (*p == '\n');
            if (had_nl) *p++ = '\0';
            if (strstr(line, "vitavpn.suprx") != NULL || strstr(line, "vitavpn_settings.suprx") != NULL) continue;
            strcat(out, line);
            if (had_nl) strcat(out, "\n");
            char cmp[32];
            snprintf(cmp, sizeof(cmp), "%s", line);
            trim_ws(cmp);
            if (!ins_all && strcasecmp(cmp, "*ALL") == 0) {
                strcat(out, PLUGIN_DST "\n");
                ins_all = true;
            }
            if (!ins_set && strcasecmp(cmp, "*NPXS10015") == 0) {
                strcat(out, SET_PLUGIN_DST "\n");
                ins_set = true;
            }
        }
        free(txt);
    }
    if (!ins_all) {
        if (out[0] && out[strlen(out) - 1] != '\n') strcat(out, "\n");
        strcat(out, "*ALL\n" PLUGIN_DST "\n");
    }
    if (!ins_set) {
        if (out[0] && out[strlen(out) - 1] != '\n') strcat(out, "\n");
        strcat(out, "*NPXS10015\n" SET_PLUGIN_DST "\n");
    }
    bool ok = write_text_file(TAI_CFG, out);
    free(out);
    write_initial_vpn_config(provider, installed_vpns);
    refresh_installed();
    if (ok && g_installed) {
        g_err = false;
        snprintf(g_chosen_label, sizeof(g_chosen_label), "%.63s", label);
        snprintf(g_status, sizeof(g_status), "VitaVPN installe (%s) ! Redemarrez puis ouvrez Parametres -> Reseau -> VPN.", label);
        g_done_screen = true;
    } else {
        g_err = true;
        snprintf(g_status, sizeof(g_status), "Erreur lors de l'ecriture dans ur0:tai/config.txt.");
    }
}

static void uninstall_all(void) {
    sceIoRemove(PLUGIN_DST);
    sceIoRemove(SET_PLUGIN_DST);
    char *txt = read_text_file(TAI_CFG);
    if (txt) {
        char *out = (char *)calloc(1, strlen(txt) + 64);
        if (out) {
            char *p = txt;
            while (*p) {
                char *line = p;
                while (*p && *p != '\n') p++;
                bool had_nl = (*p == '\n');
                if (had_nl) *p++ = '\0';
                if (strstr(line, "vitavpn.suprx") == NULL && strstr(line, "vitavpn_settings.suprx") == NULL) {
                    strcat(out, line);
                    if (had_nl) strcat(out, "\n");
                }
            }
            write_text_file(TAI_CFG, out);
            free(out);
        }
        free(txt);
    }
    refresh_installed();
    g_err = false;
    snprintf(g_status, sizeof(g_status), "VitaVPN desinstalle proprement de ur0:tai/. Appuyez sur START pour redemarrer.");
}

int main(void) {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    SceAppUtilInitParam app_init;
    SceAppUtilBootParam app_boot;
    memset(&app_init, 0, sizeof(app_init));
    memset(&app_boot, 0, sizeof(app_boot));
    sceAppUtilInit(&app_init, &app_boot);

    vita2d_init_advanced(2 * 1024 * 1024);
    vita2d_set_clear_color(RGBA8(7, 14, 28, 255));
    vita2d_set_vblank_wait(1);

    vita2d_font *fnt_reg  = vita2d_load_font_file("app0:/assets/fonts/xmb_regular.ttf");
    vita2d_font *fnt_bold = vita2d_load_font_file("app0:/assets/fonts/xmb_bold.ttf");
    if (!fnt_bold) fnt_bold = fnt_reg;

    refresh_installed();

    int sel = 0;
    const int kRows = 5;
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    float t = 0.0f;
    bool running = true;

    const char *titles[5] = {
        "Tailscale",
        "ProtonVPN",
        "Tailscale + ProtonVPN (Recommande)",
        "VPN Personnalise (SOCKS5 / HTTP / WireGuard)",
        "Desinstaller VitaVPN"
    };
    const char *descs[5] = {
        "Installe VitaVPN et selectionne Tailscale dans Parametres -> Reseau -> VPN",
        "Installe VitaVPN et selectionne ProtonVPN dans Parametres -> Reseau -> VPN",
        "Installe les deux profils pour basculer librement dans Parametres -> Reseau -> VPN",
        "Installe VitaVPN en mode serveur personnalise (Options avancees)",
        "Retire vitavpn.suprx et le menu Parametres -> Reseau -> VPN de ur0:tai/"
    };

    while (running) {
        t += 0.016f;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        if (!g_done_screen) {
            if (pressed & SCE_CTRL_UP)   sel = (sel + kRows - 1) % kRows;
            if (pressed & SCE_CTRL_DOWN) sel = (sel + 1) % kRows;
            if (pressed & SCE_CTRL_CROSS) {
                if (sel == 0) install_with_choice(0, 1, "Tailscale");
                else if (sel == 1) install_with_choice(1, 2, "ProtonVPN");
                else if (sel == 2) install_with_choice(0, 3, "Tailscale + ProtonVPN");
                else if (sel == 3) install_with_choice(2, 4, "Custom VPN");
                else if (sel == 4) uninstall_all();
            }
            if (pressed & SCE_CTRL_CIRCLE) running = false;
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
        } else {
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
            if (pressed & SCE_CTRL_CIRCLE) running = false;
            if (pressed & SCE_CTRL_CROSS) g_done_screen = false;
        }

        vita2d_start_drawing();
        vita2d_clear_screen();

        for (int y = 0; y < SCREEN_H; y += 8) {
            float p = (float)y / (float)SCREEN_H;
            vita2d_draw_rectangle(0, (float)y, SCREEN_W, 8,
                RGBA8((uint8_t)(12 - p * 6), (uint8_t)(24 - p * 12), (uint8_t)(52 - p * 24), 255));
        }

        vita2d_draw_rectangle(0, 0, SCREEN_W, 72, RGBA8(10, 22, 46, 240));
        vita2d_draw_rectangle(0, 72, SCREEN_W, 2, RGBA8(92, 185, 255, 175));
        if (fnt_bold) vita2d_font_draw_text(fnt_bold, 32, 40, RGBA8(245, 250, 255, 255), 26, "VitaVPN  -  Installateur");
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, 60, RGBA8(165, 205, 245, 235), 14,
                "Toute la configuration se fait ensuite dans Parametres -> Reseau -> VPN");
            vita2d_font_draw_text(fnt_bold, 740, 44,
                g_installed ? RGBA8(120, 245, 165, 255) : RGBA8(255, 205, 120, 255), 16,
                g_installed ? "Statut: INSTALLE" : "Statut: NON INSTALLE");
        }

        if (!g_done_screen) {
            if (fnt_bold) vita2d_font_draw_text(fnt_bold, 34, 108, RGBA8(150, 215, 255, 255), 19, "Quel VPN voulez-vous installer ?");
            float pulse = 0.5f + 0.5f * sinf(t * 3.0f);
            for (int i = 0; i < kRows; i++) {
                int y = 124 + i * 64;
                bool active = (i == sel);
                uint32_t bg = active ? RGBA8(56, 128, 228, (uint8_t)(145 + pulse * 35)) : RGBA8(14, 26, 52, 190);
                vita2d_draw_rectangle(32, (float)y, SCREEN_W - 64, 54, bg);
                if (active) vita2d_draw_rectangle(32, (float)y, 6, 54, RGBA8(130, 225, 255, 255));
                if (fnt_bold) vita2d_font_draw_text(fnt_bold, 52, y + 24, RGBA8(255, 255, 255, 255), 18, titles[i]);
                if (fnt_reg)  vita2d_font_draw_text(fnt_reg,  52, y + 44, RGBA8(195, 220, 248, 235), 14, descs[i]);
            }
        } else {
            vita2d_draw_rectangle(48, 120, SCREEN_W - 96, 300, RGBA8(12, 26, 54, 230));
            vita2d_draw_rectangle(48, 120, SCREEN_W - 96, 4, RGBA8(95, 235, 165, 240));
            if (fnt_bold) {
                vita2d_font_draw_text(fnt_bold, 76, 168, RGBA8(120, 250, 175, 255), 24, "Installation terminee !");
                vita2d_font_draw_textf(fnt_bold, 76, 208, RGBA8(255, 255, 255, 255), 18, "VPN configure : %s", g_chosen_label);
            }
            if (fnt_reg) {
                vita2d_font_draw_text(fnt_reg, 76, 250, RGBA8(210, 232, 255, 245), 16, "1. Appuyez sur START pour redemarrer votre PS Vita.");
                vita2d_font_draw_text(fnt_reg, 76, 282, RGBA8(210, 232, 255, 245), 16, "2. Ouvrez l'app officielle Parametres -> Reseau -> VPN.");
                vita2d_font_draw_text(fnt_reg, 76, 314, RGBA8(210, 232, 255, 245), 16, "3. Choisissez votre VPN et configurez Tailscale, ProtonVPN ou Options avancees !");
                vita2d_font_draw_text(fnt_reg, 76, 360, RGBA8(150, 200, 245, 220), 14, "Vous pouvez meme supprimer cette bulle d'installateur apres l'installation.");
            }
        }

        vita2d_draw_rectangle(32, 456, SCREEN_W - 64, 40, RGBA8(12, 22, 42, 235));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 46, 481, g_err ? RGBA8(255, 130, 130, 255) : RGBA8(145, 240, 185, 255), 15, g_status);
        }

        vita2d_draw_rectangle(0, SCREEN_H - 36, SCREEN_W, 36, RGBA8(0, 0, 0, 195));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, SCREEN_H - 12, RGBA8(225, 238, 255, 245), 15,
                g_done_screen
                    ? "START: Redemarrer la PS Vita    X: Revenir au choix    O: Quitter"
                    : "D-Pad: Choisir    X: Installer / Desinstaller    START: Redemarrer    O: Quitter");
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    vita2d_wait_rendering_done();
    sceDisplayWaitVblankStart();
    if (fnt_bold && fnt_bold != fnt_reg) vita2d_free_font(fnt_bold);
    if (fnt_reg) vita2d_free_font(fnt_reg);
    vita2d_wait_rendering_done();
    vita2d_fini();
    sceAppUtilShutdown();
    sceKernelExitProcess(0);
    return 0;
}
