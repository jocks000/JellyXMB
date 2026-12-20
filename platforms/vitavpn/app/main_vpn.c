#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <vita2d.h>

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "qrcodegen.h"

unsigned int _newlib_heap_size_user = 32 * 1024 * 1024;
int sceUserMainThreadStackSize = 1 * 1024 * 1024;

#define SCREEN_W        960
#define SCREEN_H        544
#define VPN_DIR         "ux0:data/VitaVPN"
#define VPN_CFG_PATH    "ux0:data/VitaVPN/config.ini"
#define VPN_ACTION_PATH "ux0:data/VitaVPN/action.txt"
#define PLUGIN_SRC      "app0:/plugin/vitavpn.suprx"
#define PLUGIN_DST      "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC  "app0:/plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST  "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG         "ur0:tai/config.txt"
#define TAI_BAK         "ur0:tai/config.txt.bak"

static char  g_status[224] = "Choisissez le VPN a installer dans Parametres -> Reseau -> VPN.";
static bool  g_err = false;
static bool  g_installed = false;
static int   g_screen = 0;
static char  g_chosen_label[64] = "";
static void *g_net_mem = NULL;

static char  g_bridge_ip[48] = "192.168.1.100";
static int   g_bridge_socks = 1055;
static int   g_bridge_api = 10551;
static bool  g_bridge_found = false;
static bool  g_ts_logged_in = false;
static char  g_ts_user[96] = "";
static char  g_ts_ip[32] = "";
static int   g_ts_peers = 0;
static char  g_oauth_url[256] = "https://login.tailscale.com/start";
static uint8_t g_qr_buf[qrcodegen_BUFFER_LEN_MAX];
static uint8_t g_qr_tmp[qrcodegen_BUFFER_LEN_MAX];
static bool  g_qr_ready = false;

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
    return (wr >= 0 && (size_t)wr == n);
}

static void encode_qr(const char *url) {
    if (!url || !url[0]) { g_qr_ready = false; return; }
    g_qr_ready = qrcodegen_encodeText(url, g_qr_tmp, g_qr_buf,
        qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN, 12, qrcodegen_Mask_AUTO, true);
}

static void refresh_installed(void) {
    g_installed = false;
    if (!file_exists(PLUGIN_DST) || !file_exists(SET_PLUGIN_DST)) return;
    char *txt = read_text_file(TAI_CFG);
    if (txt) {
        if (strstr(txt, "vitavpn.suprx") != NULL && strstr(txt, "vitavpn_settings.suprx") != NULL) g_installed = true;
        free(txt);
    }
}

static void save_vpn_config(int provider, int installed_vpns, int enabled_override, const char *ts_ip_ov, int ts_port_ov, const char *ts_user_ov) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);

    char ts_ip[48] = "192.168.1.100", ts_port[12] = "1055", ts_user[64] = "(non connecte)";
    char pv_ip[48] = "192.168.1.100", pv_port[12] = "8888", pv_u[64] = "", pv_p[64] = "";
    char c_ip[48]  = "192.168.1.100", c_port[12]  = "1080", c_u[64]  = "", c_p[64]  = "";
    int pv_mode = 1, bypass_lan = 1, en = 0;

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
            if (strcmp(k, "enabled") == 0) en = atoi(v);
            else if (strcmp(k, "ts_ip") == 0) snprintf(ts_ip, sizeof(ts_ip), "%.47s", v);
            else if (strcmp(k, "ts_port") == 0) snprintf(ts_port, sizeof(ts_port), "%.11s", v);
            else if (strcmp(k, "ts_user") == 0) snprintf(ts_user, sizeof(ts_user), "%.63s", v);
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

    if (enabled_override >= 0) en = enabled_override;
    if (ts_ip_ov && ts_ip_ov[0]) snprintf(ts_ip, sizeof(ts_ip), "%.47s", ts_ip_ov);
    if (ts_port_ov > 0) snprintf(ts_port, sizeof(ts_port), "%d", ts_port_ov);
    if (ts_user_ov && ts_user_ov[0]) snprintf(ts_user, sizeof(ts_user), "%.63s", ts_user_ov);
    snprintf(g_bridge_ip, sizeof(g_bridge_ip), "%.47s", ts_ip);

    int mode = (provider == 0) ? 0 : ((provider == 1) ? (pv_mode ? 1 : 0) : 0);
    const char *sip   = (provider == 0) ? ts_ip   : ((provider == 1) ? pv_ip   : c_ip);
    const char *sport = (provider == 0) ? ts_port : ((provider == 1) ? pv_port : c_port);
    const char *usr   = (provider == 1) ? pv_u    : ((provider >= 2) ? c_u     : "");
    const char *pwd   = (provider == 1) ? pv_p    : ((provider >= 2) ? c_p     : "");
    const char *pname = (provider == 0) ? "Tailscale" : ((provider == 1) ? "ProtonVPN" : "Custom-SOCKS5");

    char out[1600];
    snprintf(out, sizeof(out),
        "enabled=%d\nprovider=%d\nmode=%d\nbypass_lan=%d\ninstalled_vpns=%d\n"
        "server_ip=%s\nserver_port=%s\nusername=%s\npassword=%s\n"
        "ts_ip=%s\nts_port=%s\nts_user=%s\npv_ip=%s\npv_port=%s\npv_mode=%d\npv_user=%s\npv_pass=%s\n"
        "custom_ip=%s\ncustom_port=%s\ncustom_user=%s\ncustom_pass=%s\nprofile_name=%s\n",
        en, provider, mode, bypass_lan, installed_vpns,
        sip, sport, usr, pwd,
        ts_ip, ts_port, ts_user, pv_ip, pv_port, pv_mode, pv_u, pv_p,
        c_ip, c_port, c_u, c_p, pname);
    write_text_file(VPN_CFG_PATH, out);
}

static bool bridge_http_get(const char *ip, int port, const char *path, char *body_out, size_t body_sz) {
    body_out[0] = '\0';
    int s = sceNetSocket("ts_http", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0) return false;
    int tmo = 2500000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)port);
    if (sceNetInetPton(SCE_NET_AF_INET, ip, &sa.sin_addr) != 1) { sceNetSocketClose(s); return false; }
    if (sceNetConnect(s, (const SceNetSockaddr *)&sa, sizeof(sa)) < 0) { sceNetSocketClose(s); return false; }

    char req[256];
    snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", path, ip);
    if (sceNetSend(s, req, (unsigned)strlen(req), 0) <= 0) { sceNetSocketClose(s); return false; }

    char raw[4096];
    size_t tot = 0;
    while (tot + 1 < sizeof(raw)) {
        int r = sceNetRecv(s, raw + tot, (unsigned)(sizeof(raw) - 1 - tot), 0);
        if (r <= 0) break;
        tot += (size_t)r;
    }
    raw[tot] = '\0';
    sceNetSocketClose(s);

    char *hdr_end = strstr(raw, "\r\n\r\n");
    if (!hdr_end) return false;
    snprintf(body_out, body_sz, "%s", hdr_end + 4);
    return true;
}

static bool discover_bridge(void) {
    int s = sceNetSocket("vpn_disc", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
    if (s < 0) return false;
    int bc = 1;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &bc, sizeof(bc));
    int tmo = 1600000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));

    SceNetSockaddrIn dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_len = sizeof(dst);
    dst.sin_family = SCE_NET_AF_INET;
    dst.sin_port = sceNetHtons(10550);
    dst.sin_addr.s_addr = 0xFFFFFFFFu;
    const char *msg = "VITAVPN_DISCOVER";
    sceNetSendto(s, msg, (unsigned)strlen(msg), 0, (const SceNetSockaddr *)&dst, sizeof(dst));

    char rep[128];
    memset(rep, 0, sizeof(rep));
    SceNetSockaddrIn from;
    unsigned int flen = sizeof(from);
    int n = sceNetRecvfrom(s, rep, sizeof(rep) - 1, 0, (SceNetSockaddr *)&from, &flen);
    sceNetSocketClose(s);
    if (n > 0 && strncmp(rep, "VITASCALE_OK:", 13) == 0) {
        sceNetInetNtop(SCE_NET_AF_INET, &from.sin_addr, g_bridge_ip, sizeof(g_bridge_ip));
        sscanf(rep + 13, "%d:%d", &g_bridge_socks, &g_bridge_api);
        g_bridge_found = true;
        return true;
    }
    return false;
}

static void poll_tailscale_oauth(bool force_login) {
    if (!g_bridge_found) discover_bridge();
    char body[2048];
    const char *path = force_login ? "/tailscale/login?force=1" : "/tailscale/login";
    if (!bridge_http_get(g_bridge_ip, g_bridge_api, path, body, sizeof(body))) {
        g_bridge_found = false;
        g_ts_logged_in = false;
        snprintf(g_oauth_url, sizeof(g_oauth_url), "https://login.tailscale.com/start");
        encode_qr(g_oauth_url);
        g_err = false;
        snprintf(g_status, sizeof(g_status), "Lancez start_tailscale_bridge.ps1 sur PC puis appuyez sur X pour synchroniser !");
        return;
    }
    g_bridge_found = true;
    cJSON *root = cJSON_Parse(body);
    if (!root) return;
    const cJSON *li = cJSON_GetObjectItemCaseSensitive(root, "logged_in");
    const cJSON *us = cJSON_GetObjectItemCaseSensitive(root, "user");
    const cJSON *ip = cJSON_GetObjectItemCaseSensitive(root, "ip");
    const cJSON *au = cJSON_GetObjectItemCaseSensitive(root, "auth_url");
    const cJSON *pc = cJSON_GetObjectItemCaseSensitive(root, "peer_count");

    g_ts_logged_in = (cJSON_IsBool(li) && cJSON_IsTrue(li));
    if (cJSON_IsString(us) && us->valuestring[0]) snprintf(g_ts_user, sizeof(g_ts_user), "%.95s", us->valuestring);
    if (cJSON_IsString(ip) && ip->valuestring[0]) snprintf(g_ts_ip, sizeof(g_ts_ip), "%.31s", ip->valuestring);
    g_ts_peers = cJSON_IsNumber(pc) ? pc->valueint : 0;

    if (cJSON_IsString(au) && au->valuestring[0]) {
        snprintf(g_oauth_url, sizeof(g_oauth_url), "%.255s", au->valuestring);
        encode_qr(g_oauth_url);
        g_err = false;
        snprintf(g_status, sizeof(g_status), "Scannez le QR Code avec votre telephone pour vous connecter (Google / GitHub / Apple) !");
    } else if (g_ts_logged_in) {
        snprintf(g_oauth_url, sizeof(g_oauth_url), "https://login.tailscale.com/admin/machines");
        encode_qr(g_oauth_url);
        save_vpn_config(0, 3, 1, g_bridge_ip, g_bridge_socks, g_ts_user);
        g_err = false;
        snprintf(g_status, sizeof(g_status), "Tailscale connecte (%s) ! Sauvegarde dans Parametres -> Reseau -> VPN.", g_ts_user);
    } else {
        snprintf(g_oauth_url, sizeof(g_oauth_url), "https://login.tailscale.com/start");
        encode_qr(g_oauth_url);
    }
    cJSON_Delete(root);
}

static void install_with_choice(int provider, int installed_vpns, const char *label) {
    sceIoMkdir("ur0:tai", 0777);
    if (!copy_file_bin(PLUGIN_SRC, PLUGIN_DST) || !copy_file_bin(SET_PLUGIN_SRC, SET_PLUGIN_DST)) {
        g_err = true;
        snprintf(g_status, sizeof(g_status), "Erreur copie dans ur0:tai/ (activez Unsafe Homebrew dans HENkaku).");
        return;
    }
    if (file_exists(TAI_CFG) && !file_exists(TAI_BAK)) copy_file_bin(TAI_CFG, TAI_BAK);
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
    save_vpn_config(provider, installed_vpns, -1, NULL, 0, NULL);
    refresh_installed();
    if (ok && g_installed) {
        g_err = false;
        snprintf(g_chosen_label, sizeof(g_chosen_label), "%.63s", label);
        if (provider == 0) {
            g_screen = 2;
            poll_tailscale_oauth(false);
        } else {
            g_screen = 1;
            snprintf(g_status, sizeof(g_status), "VitaVPN installe (%s) ! Redemarrez puis ouvrez Parametres -> Reseau -> VPN.", label);
        }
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
    snprintf(g_status, sizeof(g_status), "VitaVPN desinstalle de ur0:tai/. Appuyez sur START pour redemarrer.");
}

static void draw_qr_card(float x, float y, float box_sz) {
    vita2d_draw_rectangle(x, y, box_sz, box_sz, RGBA8(255, 255, 255, 255));
    if (!g_qr_ready) return;
    int sz = qrcodegen_getSize(g_qr_buf);
    float pad = 14.0f;
    float cell = (box_sz - pad * 2.0f) / (float)sz;
    if (cell < 2.0f) cell = 2.0f;
    float ox = x + (box_sz - cell * (float)sz) * 0.5f;
    float oy = y + (box_sz - cell * (float)sz) * 0.5f;
    for (int r = 0; r < sz; r++) {
        for (int c = 0; c < sz; c++) {
            if (qrcodegen_getModule(g_qr_buf, c, r)) {
                vita2d_draw_rectangle(ox + c * cell, oy + r * cell, cell + 0.35f, cell + 0.35f, RGBA8(10, 14, 24, 255));
            }
        }
    }
}

int main(void) {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    SceAppUtilInitParam app_init;
    SceAppUtilBootParam app_boot;
    memset(&app_init, 0, sizeof(app_init));
    memset(&app_boot, 0, sizeof(app_boot));
    sceAppUtilInit(&app_init, &app_boot);

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    g_net_mem = malloc(512 * 1024);
    if (g_net_mem) {
        SceNetInitParam np = { g_net_mem, 512 * 1024, 0 };
        sceNetInit(&np);
        sceNetCtlInit();
    }

    vita2d_init_advanced(2 * 1024 * 1024);
    vita2d_set_clear_color(RGBA8(7, 14, 28, 255));
    vita2d_set_vblank_wait(1);

    vita2d_font *fnt_reg  = vita2d_load_font_file("app0:/assets/fonts/xmb_regular.ttf");
    vita2d_font *fnt_bold = vita2d_load_font_file("app0:/assets/fonts/xmb_bold.ttf");
    if (!fnt_bold) fnt_bold = fnt_reg;

    refresh_installed();
    encode_qr(g_oauth_url);

    char *act = read_text_file(VPN_ACTION_PATH);
    if (act) {
        if (strncmp(act, "ts_oauth", 8) == 0) {
            sceIoRemove(VPN_ACTION_PATH);
            g_screen = 2;
            poll_tailscale_oauth(false);
        }
        free(act);
    }

    int sel = 0;
    const int kRows = 5;
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    float t = 0.0f;
    uint64_t last_poll = sceKernelGetProcessTimeWide();
    bool running = true;

    const char *titles[5] = {
        "Tailscale  (Connexion Google / GitHub / Apple)",
        "ProtonVPN",
        "Tailscale + ProtonVPN  (Recommande)",
        "VPN Personnalise  (SOCKS5 / HTTP / WireGuard)",
        "Desinstaller VitaVPN"
    };
    const char *descs[5] = {
        "Installe VitaVPN, connecte votre compte Tailscale (Google/etc.) et ajoute Parametres -> Reseau -> VPN",
        "Installe VitaVPN et selectionne ProtonVPN dans Parametres -> Reseau -> VPN",
        "Installe les deux VPN + connexion Tailscale (bascule libre dans Parametres -> Reseau -> VPN)",
        "Installe VitaVPN en mode serveur personnalise (Options avancees)",
        "Retire vitavpn.suprx et le menu Parametres -> Reseau -> VPN de ur0:tai/"
    };

    while (running) {
        t += 0.016f;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        if (g_screen == 0) {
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
        } else if (g_screen == 1) {
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
            if (pressed & SCE_CTRL_CIRCLE) running = false;
            if (pressed & SCE_CTRL_CROSS) g_screen = 0;
        } else if (g_screen == 2) {
            uint64_t now = sceKernelGetProcessTimeWide();
            if (g_bridge_found && !g_ts_logged_in && (now - last_poll) > 2500000ULL) {
                last_poll = now;
                poll_tailscale_oauth(false);
            }
            if (pressed & SCE_CTRL_CROSS) {
                poll_tailscale_oauth(false);
                last_poll = sceKernelGetProcessTimeWide();
            }
            if (pressed & SCE_CTRL_SQUARE) {
                poll_tailscale_oauth(true);
                last_poll = sceKernelGetProcessTimeWide();
            }
            if (pressed & SCE_CTRL_TRIANGLE) {
                sceAppMgrLaunchAppByUri(0x20000, g_oauth_url);
            }
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
            if (pressed & SCE_CTRL_CIRCLE) g_screen = 0;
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
        if (fnt_bold) {
            vita2d_font_draw_text(fnt_bold, 32, 40, RGBA8(245, 250, 255, 255), 25,
                g_screen == 2 ? "Tailscale  -  Connexion Google / GitHub / Apple" : "VitaVPN  -  Installateur");
        }
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, 60, RGBA8(165, 205, 245, 235), 14,
                "Configuration native dans Parametres -> Reseau -> VPN");
            vita2d_font_draw_text(fnt_bold, 740, 44,
                g_installed ? RGBA8(120, 245, 165, 255) : RGBA8(255, 205, 120, 255), 16,
                g_installed ? "Statut: INSTALLE" : "Statut: NON INSTALLE");
        }

        if (g_screen == 0) {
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
        } else if (g_screen == 1) {
            vita2d_draw_rectangle(48, 120, SCREEN_W - 96, 300, RGBA8(12, 26, 54, 230));
            vita2d_draw_rectangle(48, 120, SCREEN_W - 96, 4, RGBA8(95, 235, 165, 240));
            if (fnt_bold) {
                vita2d_font_draw_text(fnt_bold, 76, 168, RGBA8(120, 250, 175, 255), 24, "Installation terminee !");
                vita2d_font_draw_textf(fnt_bold, 76, 208, RGBA8(255, 255, 255, 255), 18, "VPN configure : %s", g_chosen_label);
            }
            if (fnt_reg) {
                vita2d_font_draw_text(fnt_reg, 76, 250, RGBA8(210, 232, 255, 245), 16, "1. Appuyez sur START pour redemarrer votre PS Vita.");
                vita2d_font_draw_text(fnt_reg, 76, 282, RGBA8(210, 232, 255, 245), 16, "2. Ouvrez Parametres -> Reseau -> VPN.");
                vita2d_font_draw_text(fnt_reg, 76, 314, RGBA8(210, 232, 255, 245), 16, "3. Choisissez votre VPN et configurez Tailscale, ProtonVPN ou Options avancees !");
            }
        } else {
            draw_qr_card(44.0f, 108.0f, 290.0f);
            vita2d_draw_rectangle(360, 108, 556, 290, RGBA8(14, 26, 54, 220));
            vita2d_draw_rectangle(360, 108, 556, 4, g_ts_logged_in ? RGBA8(80, 240, 160, 240) : RGBA8(100, 175, 255, 220));

            if (fnt_bold) {
                vita2d_font_draw_text(fnt_bold, 382, 146, g_ts_logged_in ? RGBA8(120, 250, 175, 255) : RGBA8(255, 255, 255, 255), 21,
                    g_ts_logged_in ? "Connecte a Tailscale !" : "Connectez-vous avec votre compte");
            }
            if (fnt_reg) {
                vita2d_draw_rectangle(382, 162, 512, 30, RGBA8(24, 46, 86, 220));
                vita2d_font_draw_text(fnt_bold, 396, 182, RGBA8(150, 225, 255, 255), 14,
                    "Google   |   Microsoft   |   GitHub   |   Apple   |   Passkey");
                if (g_ts_logged_in) {
                    vita2d_font_draw_textf(fnt_bold, 382, 224, RGBA8(255, 255, 255, 255), 16, "Compte : %s", g_ts_user);
                    vita2d_font_draw_textf(fnt_reg,  382, 252, RGBA8(150, 235, 255, 245), 15, "IP Tailscale : %s  (%d appareils)", g_ts_ip, g_ts_peers);
                    vita2d_font_draw_textf(fnt_reg,  382, 278, RGBA8(180, 215, 248, 240), 15, "Bridge PC : %s:%d (actif)", g_bridge_ip, g_bridge_socks);
                    vita2d_font_draw_text(fnt_reg,   382, 316, RGBA8(145, 245, 185, 240), 15, "Appuyez sur START pour redemarrer et utiliser Tailscale !");
                    vita2d_font_draw_text(fnt_reg,   382, 344, RGBA8(190, 215, 245, 230), 14, "CARRE : Changer de compte (nouveau QR Google/GitHub/Apple)");
                } else {
                    vita2d_font_draw_text(fnt_reg, 382, 222, RGBA8(220, 236, 255, 245), 15, "1. Scannez ce QR Code avec votre telephone (ou PC).");
                    vita2d_font_draw_text(fnt_reg, 382, 248, RGBA8(220, 236, 255, 245), 15, "2. Cliquez sur 'Sign in with Google' (ou GitHub / Apple).");
                    vita2d_font_draw_text(fnt_reg, 382, 274, RGBA8(220, 236, 255, 245), 15, "3. La Vita detecte automatiquement la connexion !");
                    vita2d_font_draw_textf(fnt_reg, 382, 312, RGBA8(145, 215, 255, 230), 13, "URL: %.58s", g_oauth_url);
                    vita2d_font_draw_text(fnt_reg, 382, 342, RGBA8(170, 200, 235, 220), 13, "Sur PC: platforms\\vitavpn\\bridge\\start_tailscale_bridge.ps1");
                }
            }
        }

        vita2d_draw_rectangle(32, 456, SCREEN_W - 64, 40, RGBA8(12, 22, 42, 235));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 46, 481, g_err ? RGBA8(255, 130, 130, 255) : RGBA8(145, 240, 185, 255), 15, g_status);
        }

        vita2d_draw_rectangle(0, SCREEN_H - 36, SCREEN_W, 36, RGBA8(0, 0, 0, 195));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, SCREEN_H - 12, RGBA8(225, 238, 255, 245), 14,
                g_screen == 2
                    ? "X: Actualiser   CARRE: Nouveau QR Google/OAuth   TRIANGLE: Navigateur   START: Redemarrer   O: Retour"
                    : (g_screen == 1
                        ? "START: Redemarrer la PS Vita    X: Revenir au choix    O: Quitter"
                        : "D-Pad: Choisir    X: Installer / Desinstaller    START: Redemarrer    O: Quitter"));
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    vita2d_wait_rendering_done();
    sceDisplayWaitVblankStart();
    if (fnt_bold && fnt_bold != fnt_reg) vita2d_free_font(fnt_bold);
    if (fnt_reg) vita2d_free_font(fnt_reg);
    vita2d_wait_rendering_done();
    if (g_net_mem) { sceNetCtlTerm(); sceNetTerm(); free(g_net_mem); }
    vita2d_fini();
    sceAppUtilShutdown();
    sceKernelExitProcess(0);
    return 0;
}
