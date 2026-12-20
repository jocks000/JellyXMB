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
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <vita2d.h>

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "qrcodegen.h"
#include "wg_core.h"

unsigned int _newlib_heap_size_user = 32 * 1024 * 1024;
int sceUserMainThreadStackSize = 1 * 1024 * 1024;

#define SCREEN_W        960
#define SCREEN_H        544
#define WEB_PORT        8099
#define VPN_DIR         "ux0:data/VitaVPN"
#define VPN_CFG_PATH    "ux0:data/VitaVPN/config.ini"
#define VPN_ACTION_PATH "ux0:data/VitaVPN/action.txt"
#define PLUGIN_SRC      "app0:/plugin/vitavpn.suprx"
#define PLUGIN_DST      "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC  "app0:/plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST  "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG         "ur0:tai/config.txt"
#define TAI_BAK         "ur0:tai/config.txt.bak"

typedef struct {
    int  enabled;
    int  provider;
    int  bypass_lan;
    int  installed_vpns;
    char pv_ip[48];
    int  pv_port;
    char wg_address[32];
    char wg_pubkey[64];
    char wg_privkey[64];
    char wg_psk[64];
    char ts_ip[48];
    int  ts_port;
    char ts_user[64];
    char custom_ip[48];
    int  custom_port;
    char custom_user[64];
    char custom_pass[64];
} VpnCfg;

static VpnCfg g_cfg;
static char   g_status[224] = "Installez VitaVPN puis configurez 1 seule fois via votre telephone (QR Code).";
static bool   g_err = false;
static bool   g_installed = false;
static int    g_screen = 0;
static void  *g_net_mem = NULL;
static int    g_web_sock = -1;

static char   g_vita_ip[32] = "0.0.0.0";
static char   g_qr_url[128] = "";
static char   g_wg_info[140] = "En attente d'une config WireGuard (.conf) collee depuis votre telephone";
static int    g_phone_saves = 0;

static uint8_t g_qr_buf[qrcodegen_BUFFER_LEN_MAX];
static uint8_t g_qr_tmp[qrcodegen_BUFFER_LEN_MAX];
static bool    g_qr_ready = false;

static char *trim_ws(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = '\0';
    return s;
}

static bool file_exists(const char *path) { SceIoStat st; return sceIoGetstat(path, &st) >= 0; }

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

static void refresh_net_info(void) {
    SceNetCtlInfo info;
    memset(&info, 0, sizeof(info));
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) >= 0 && info.ip_address[0]) {
        snprintf(g_vita_ip, sizeof(g_vita_ip), "%.31s", info.ip_address);
    }
    snprintf(g_qr_url, sizeof(g_qr_url), "http://%s:%d", g_vita_ip, WEB_PORT);
    g_qr_ready = qrcodegen_encodeText(g_qr_url, g_qr_tmp, g_qr_buf,
        qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN, 10, qrcodegen_Mask_AUTO, true);
}

static void cfg_defaults(void) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    g_cfg.provider = 0;
    g_cfg.bypass_lan = 1;
    g_cfg.installed_vpns = 3;
    snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "185.159.157.1");
    g_cfg.pv_port = 51820;
    snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "10.2.0.2");
    snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "192.168.1.100");
    g_cfg.ts_port = 1055;
    snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "192.168.1.100");
    g_cfg.custom_port = 1080;
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    int mode = (g_cfg.provider == 0) ? 2 : ((g_cfg.provider == 3) ? 1 : 0);
    const char *sip = (g_cfg.provider == 0) ? g_cfg.pv_ip : ((g_cfg.provider == 1) ? g_cfg.ts_ip : g_cfg.custom_ip);
    int sport = (g_cfg.provider == 0) ? g_cfg.pv_port : ((g_cfg.provider == 1) ? g_cfg.ts_port : g_cfg.custom_port);
    const char *usr = (g_cfg.provider >= 2) ? g_cfg.custom_user : "";
    const char *pwd = (g_cfg.provider >= 2) ? g_cfg.custom_pass : "";
    const char *pname = (g_cfg.provider == 0) ? "ProtonVPN-WireGuard" : ((g_cfg.provider == 1) ? "Tailscale" : "Custom");

    char out[1800];
    snprintf(out, sizeof(out),
        "enabled=%d\nprovider=%d\nmode=%d\nbypass_lan=%d\ninstalled_vpns=%d\n"
        "server_ip=%s\nserver_port=%d\nusername=%s\npassword=%s\n"
        "pv_ip=%s\npv_port=%d\nwg_address=%s\nwg_pubkey=%s\nwg_privkey=%s\nwg_psk=%s\n"
        "ts_ip=%s\nts_port=%d\nts_user=%s\n"
        "custom_ip=%s\ncustom_port=%d\ncustom_user=%s\ncustom_pass=%s\nprofile_name=%s\n",
        g_cfg.enabled, g_cfg.provider, mode, g_cfg.bypass_lan, g_cfg.installed_vpns,
        sip, sport, usr, pwd,
        g_cfg.pv_ip, g_cfg.pv_port, g_cfg.wg_address, g_cfg.wg_pubkey, g_cfg.wg_privkey, g_cfg.wg_psk,
        g_cfg.ts_ip, g_cfg.ts_port, g_cfg.ts_user,
        g_cfg.custom_ip, g_cfg.custom_port, g_cfg.custom_user, g_cfg.custom_pass, pname);
    write_text_file(VPN_CFG_PATH, out);
}

static void cfg_load(void) {
    cfg_defaults();
    char *txt = read_text_file(VPN_CFG_PATH);
    if (!txt) { cfg_save(); return; }
    char *p = txt;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (strcmp(k, "enabled") == 0) g_cfg.enabled = atoi(v);
        else if (strcmp(k, "provider") == 0) g_cfg.provider = atoi(v);
        else if (strcmp(k, "bypass_lan") == 0) g_cfg.bypass_lan = atoi(v);
        else if (strcmp(k, "installed_vpns") == 0) g_cfg.installed_vpns = atoi(v);
        else if (strcmp(k, "pv_ip") == 0) snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", v);
        else if (strcmp(k, "pv_port") == 0) g_cfg.pv_port = atoi(v);
        else if (strcmp(k, "wg_address") == 0) snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "%.31s", v);
        else if (strcmp(k, "wg_pubkey") == 0) snprintf(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), "%.63s", v);
        else if (strcmp(k, "wg_privkey") == 0) snprintf(g_cfg.wg_privkey, sizeof(g_cfg.wg_privkey), "%.63s", v);
        else if (strcmp(k, "wg_psk") == 0) snprintf(g_cfg.wg_psk, sizeof(g_cfg.wg_psk), "%.63s", v);
        else if (strcmp(k, "ts_ip") == 0) snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%.47s", v);
        else if (strcmp(k, "ts_port") == 0) g_cfg.ts_port = atoi(v);
        else if (strcmp(k, "ts_user") == 0) snprintf(g_cfg.ts_user, sizeof(g_cfg.ts_user), "%.63s", v);
        else if (strcmp(k, "custom_ip") == 0) snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
        else if (strcmp(k, "custom_port") == 0) g_cfg.custom_port = atoi(v);
        else if (strcmp(k, "custom_user") == 0) snprintf(g_cfg.custom_user, sizeof(g_cfg.custom_user), "%.63s", v);
        else if (strcmp(k, "custom_pass") == 0) snprintf(g_cfg.custom_pass, sizeof(g_cfg.custom_pass), "%.63s", v);
    }
    free(txt);
    if (g_cfg.wg_privkey[0] && g_cfg.wg_pubkey[0]) {
        snprintf(g_wg_info, sizeof(g_wg_info), "WireGuard pret : %s:%d (tunnel %s) - CARRE pour tester", g_cfg.pv_ip, g_cfg.pv_port, g_cfg.wg_address);
    }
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

static uint64_t get_unix_sec(void) {
    SceDateTime dt;
    memset(&dt, 0, sizeof(dt));
    if (sceRtcGetCurrentClockUtc(&dt) >= 0) {
        uint32_t y = dt.year, m = dt.month, d = dt.day;
        if (m <= 2) { y--; m += 12; }
        uint32_t days = 365u * y + y / 4u - y / 100u + y / 400u + (153u * m - 457u) / 5u + d - 306u;
        uint32_t ed = (days > 719468u) ? (days - 719468u) : 0u;
        return (uint64_t)ed * 86400ULL + (uint64_t)dt.hour * 3600ULL + (uint64_t)dt.minute * 60ULL + (uint64_t)dt.second;
    }
    return 1760000000ULL;
}

static void test_standalone_wireguard(void) {
    uint8_t priv[32], pub[32], psk[32];
    if (wg_b64_decode(g_cfg.wg_privkey, priv, 32) != 32 || wg_b64_decode(g_cfg.wg_pubkey, pub, 32) != 32) {
        g_err = true;
        snprintf(g_status, sizeof(g_status), "Collez d'abord votre .conf ProtonVPN / WireGuard via le QR Code !");
        return;
    }
    int has_psk = (g_cfg.wg_psk[0] && wg_b64_decode(g_cfg.wg_psk, psk, 32) == 32);

    SceNetSockaddrIn ep;
    memset(&ep, 0, sizeof(ep));
    ep.sin_len = sizeof(ep);
    ep.sin_family = SCE_NET_AF_INET;
    ep.sin_port = sceNetHtons((uint16_t)g_cfg.pv_port);
    if (sceNetInetPton(SCE_NET_AF_INET, g_cfg.pv_ip, &ep.sin_addr) != 1) {
        g_err = true;
        snprintf(g_status, sizeof(g_status), "IP Endpoint WireGuard invalide: %s", g_cfg.pv_ip);
        return;
    }

    int s = sceNetSocket("wg_tst", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
    if (s < 0) { g_err = true; snprintf(g_status, sizeof(g_status), "Erreur socket UDP"); return; }
    int tmo = 2500000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));

    WgSession wg;
    wg_session_init(&wg, priv, pub, has_psk ? psk : NULL);
    uint8_t r32[32], init148[148], resp[256];
    uint64_t t0 = sceKernelGetProcessTimeWide();
    uint32_t seed = (uint32_t)(t0 ^ 0xA511E9B3u);
    for (int i = 0; i < 32; i++) { seed = seed * 1664525u + 1013904223u; r32[i] = (uint8_t)(seed >> 24); }
    uint32_t lidx = ((uint32_t)r32[0] << 24) | ((uint32_t)r32[1] << 16) | ((uint32_t)r32[2] << 8) | r32[3];
    wg_build_initiation(&wg, init148, r32, lidx, get_unix_sec(), ((uint32_t)t0 & 0xFFFFFu) * 900u);

    sceNetSendto(s, init148, 148, 0, (const SceNetSockaddr *)&ep, sizeof(ep));
    SceNetSockaddrIn from;
    unsigned int flen = sizeof(from);
    int rr = sceNetRecvfrom(s, resp, sizeof(resp), 0, (SceNetSockaddr *)&from, &flen);
    uint64_t ms = (sceKernelGetProcessTimeWide() - t0) / 1000ULL;
    sceNetSocketClose(s);

    if (rr == 92 && wg_consume_response(&wg, resp) == 0) {
        g_cfg.enabled = 1;
        g_cfg.provider = 0;
        cfg_save();
        g_err = false;
        snprintf(g_wg_info, sizeof(g_wg_info), "HANDSHAKE WIREGUARD OK (%llu ms) -> %s:%d (100%% autonome !)", (unsigned long long)ms, g_cfg.pv_ip, g_cfg.pv_port);
        snprintf(g_status, sizeof(g_status), "ProtonVPN / WireGuard connecte directement sans PC ni tel (%llu ms) !", (unsigned long long)ms);
    } else {
        g_err = true;
        snprintf(g_wg_info, sizeof(g_wg_info), "Pas de reponse WireGuard de %s:%d (verifiez .conf / cles)", g_cfg.pv_ip, g_cfg.pv_port);
        snprintf(g_status, sizeof(g_status), "Handshake WireGuard echoue (recu=%d B). Verifiez PrivateKey/PublicKey/Endpoint.", rr);
    }
}

static bool parse_wg_conf_text(char *txt) {
    bool got_priv = false, got_pub = false, got_ep = false;
    char *p = txt;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        char *t = trim_ws(line);
        if (!t[0] || t[0] == '#' || t[0] == '[') continue;
        char *eq = strchr(t, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = trim_ws(t), *v = trim_ws(eq + 1);
        if (strcasecmp(k, "PrivateKey") == 0) { snprintf(g_cfg.wg_privkey, sizeof(g_cfg.wg_privkey), "%.63s", v); got_priv = true; }
        else if (strcasecmp(k, "PublicKey") == 0) { snprintf(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), "%.63s", v); got_pub = true; }
        else if (strcasecmp(k, "PresharedKey") == 0) { snprintf(g_cfg.wg_psk, sizeof(g_cfg.wg_psk), "%.63s", v); }
        else if (strcasecmp(k, "Address") == 0) {
            char *sl = strchr(v, '/'); if (sl) *sl = '\0';
            char *cm = strchr(v, ','); if (cm) *cm = '\0';
            snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "%.31s", trim_ws(v));
        } else if (strcasecmp(k, "Endpoint") == 0) {
            char *col = strrchr(v, ':');
            if (col) {
                *col = '\0';
                snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", trim_ws(v));
                g_cfg.pv_port = atoi(col + 1);
                if (g_cfg.pv_port <= 0) g_cfg.pv_port = 51820;
            } else {
                snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", trim_ws(v));
                g_cfg.pv_port = 51820;
            }
            got_ep = true;
        }
    }
    return (got_priv && got_pub && got_ep);
}

static void url_decode(const char *src, char *dst, size_t dst_sz) {
    size_t di = 0;
    for (size_t i = 0; src[i] && di + 1 < dst_sz; i++) {
        if (src[i] == '+') dst[di++] = ' ';
        else if (src[i] == '%' && src[i + 1] && src[i + 2]) {
            char hx[3] = { src[i + 1], src[i + 2], 0 };
            dst[di++] = (char)strtol(hx, NULL, 16);
            i += 2;
        } else dst[di++] = src[i];
    }
    dst[di] = '\0';
}

static void parse_form_param(const char *qs, const char *key, char *out, size_t out_sz) {
    out[0] = '\0';
    size_t kl = strlen(key);
    const char *p = qs;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
            const char *v = p + kl + 1;
            const char *amp = strchr(v, '&');
            size_t vl = amp ? (size_t)(amp - v) : strlen(v);
            char *tmp = (char *)malloc(vl + 1);
            if (!tmp) return;
            memcpy(tmp, v, vl);
            tmp[vl] = '\0';
            url_decode(tmp, out, out_sz);
            free(tmp);
            return;
        }
        const char *next = strchr(p, '&');
        p = next ? next + 1 : NULL;
    }
}

static void start_web_portal(void) {
    if (g_web_sock >= 0) return;
    int s = sceNetSocket("vpn_web", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0) return;
    int yes = 1;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &yes, sizeof(yes));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &yes, sizeof(yes));
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons(WEB_PORT);
    sa.sin_addr.s_addr = 0;
    if (sceNetBind(s, (const SceNetSockaddr *)&sa, sizeof(sa)) < 0 || sceNetListen(s, 4) < 0) {
        sceNetSocketClose(s);
        return;
    }
    g_web_sock = s;
}

static void stop_web_portal(void) {
    if (g_web_sock >= 0) { sceNetSocketClose(g_web_sock); g_web_sock = -1; }
}

static void poll_web_portal(void) {
    if (g_web_sock < 0) return;
    SceNetSockaddrIn cli;
    unsigned int clen = sizeof(cli);
    int c = sceNetAccept(g_web_sock, (SceNetSockaddr *)&cli, &clen);
    if (c < 0) return;

    int no = 0;
    sceNetSetsockopt(c, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &no, sizeof(no));
    int tmo = 1500000;
    sceNetSetsockopt(c, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));

    char req[4096];
    memset(req, 0, sizeof(req));
    size_t tot = 0;
    while (tot + 1 < sizeof(req)) {
        int r = sceNetRecv(c, req + tot, (unsigned)(sizeof(req) - 1 - tot), 0);
        if (r <= 0) break;
        tot += (size_t)r;
        req[tot] = '\0';
        char *body = strstr(req, "\r\n\r\n");
        if (body) {
            if (strncmp(req, "GET ", 4) == 0) break;
            char *cl = strstr(req, "Content-Length:");
            if (!cl) cl = strstr(req, "content-length:");
            if (cl) {
                int need = atoi(cl + 15);
                if ((int)strlen(body + 4) >= need) break;
            } else break;
        }
    }
    if (tot == 0) { sceNetSocketClose(c); return; }

    char msg_banner[160] = "";
    char *body = strstr(req, "\r\n\r\n");
    if (strncmp(req, "POST /importwg", 14) == 0 && body) {
        char conf_txt[2048];
        parse_form_param(body + 4, "conf", conf_txt, sizeof(conf_txt));
        if (parse_wg_conf_text(conf_txt)) {
            g_cfg.provider = 0;
            g_cfg.enabled = 1;
            cfg_save();
            g_phone_saves++;
            snprintf(g_wg_info, sizeof(g_wg_info), "WireGuard importe : %s:%d (tunnel %s) - CARRE pour tester !", g_cfg.pv_ip, g_cfg.pv_port, g_cfg.wg_address);
            snprintf(g_status, sizeof(g_status), "Config ProtonVPN/WireGuard recue ! Votre Vita est maintenant 100%% autonome !");
            snprintf(msg_banner, sizeof(msg_banner), "Config WireGuard installee (%s:%d) ! Vous pouvez fermer votre telephone.", g_cfg.pv_ip, g_cfg.pv_port);
        } else {
            snprintf(msg_banner, sizeof(msg_banner), "Erreur: le texte doit contenir PrivateKey, PublicKey et Endpoint.");
        }
    } else if (strncmp(req, "GET /save?", 10) == 0) {
        char *sp = strchr(req + 10, ' ');
        if (sp) *sp = '\0';
        char v[64];
        const char *qs = req + 10;
        parse_form_param(qs, "en", v, sizeof(v)); if (v[0]) g_cfg.enabled = atoi(v);
        parse_form_param(qs, "prov", v, sizeof(v)); if (v[0]) g_cfg.provider = atoi(v);
        parse_form_param(qs, "lan", v, sizeof(v)); if (v[0]) g_cfg.bypass_lan = atoi(v);
        parse_form_param(qs, "ip", v, sizeof(v));
        if (v[0]) {
            if (g_cfg.provider == 0) snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", v);
            else if (g_cfg.provider == 1) snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%.47s", v);
            else snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
        }
        parse_form_param(qs, "port", v, sizeof(v));
        if (v[0]) {
            int pv = atoi(v);
            if (pv > 0 && pv <= 65535) {
                if (g_cfg.provider == 0) g_cfg.pv_port = pv;
                else if (g_cfg.provider == 1) g_cfg.ts_port = pv;
                else g_cfg.custom_port = pv;
            }
        }
        cfg_save();
        g_phone_saves++;
        snprintf(msg_banner, sizeof(msg_banner), "Reglages sauvegardes sur la PS Vita !");
    }

    char html[3800];
    int hl = snprintf(html, sizeof(html),
        "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>VitaVPN Setup</title><style>"
        "body{font-family:system-ui,sans-serif;background:#0b1324;color:#eef5ff;margin:0;padding:16px}"
        ".card{background:#13203d;border:1px solid #2a4678;border-radius:14px;padding:16px;max-width:480px;margin:0 auto 14px}"
        "h2{margin:0 0 8px;color:#7cc8ff}label{display:block;font-size:13px;color:#9fc0e8;margin:10px 0 4px}"
        "input,select,textarea{width:100%%;box-sizing:border-box;padding:10px;border-radius:9px;border:1px solid #355896;background:#0a1222;color:#fff;font-size:14px}"
        "textarea{height:150px;font-family:monospace;font-size:12px}"
        ".btn{display:block;width:100%%;padding:12px;border:none;border-radius:10px;font-size:15px;font-weight:700;margin-top:12px;text-align:center;text-decoration:none;cursor:pointer}"
        ".b1{background:#6d4aff;color:#fff}.b2{background:#1ea87c;color:#fff}.b3{background:#2d8cff;color:#fff}"
        ".ok{background:#12382b;border:1px solid #26c48a;padding:10px;border-radius:9px;font-size:13px;margin-bottom:10px}"
        "</style></head><body>"
        "<div class='card'><h2>VitaVPN - Configuration 100%% Autonome</h2>"
        "%s%s%s"
        "<p style='font-size:13px;color:#b8d4f4'>Une fois la config WireGuard collee ci-dessous, votre PS Vita se connecte <b>directement toute seule</b> (sans PC ni telephone) !</p>"
        "<a class='btn b1' href='https://account.protonvpn.com/downloads' target='_blank'>1. Telecharger un .conf WireGuard sur ProtonVPN</a>"
        "<form method='POST' action='/importwg'>"
        "<label>2. Collez le contenu du fichier .conf ProtonVPN / WireGuard :</label>"
        "<textarea name='conf' placeholder='[Interface]\nPrivateKey = ...\nAddress = 10.2.0.2/32\n\n[Peer]\nPublicKey = ...\nEndpoint = 185.x.x.x:51820'></textarea>"
        "<button class='btn b2' type='submit'>3. Installer sur la PS Vita (100%% Autonome)</button>"
        "</form></div>"
        "<div class='card'><h2>Reglages Rapides</h2><form method='GET' action='/save'>"
        "<label>Activer le VPN</label><select name='en'><option value='1'%s>ON (Actif)</option><option value='0'%s>OFF</option></select>"
        "<label>VPN Actif</label><select name='prov'>"
        "<option value='0'%s>ProtonVPN / WireGuard (Autonome)</option>"
        "<option value='1'%s>Tailscale</option>"
        "<option value='2'%s>Custom SOCKS5</option><option value='3'%s>Custom HTTP</option></select>"
        "<label>IP Serveur / Endpoint</label><input name='ip' value='%s'>"
        "<label>Port</label><input name='port' value='%d'>"
        "<label>Ignorer reseau local (LAN)</label><select name='lan'><option value='1'%s>Oui</option><option value='0'%s>Non</option></select>"
        "<button class='btn b3' type='submit'>Enregistrer</button></form></div></body></html>",
        msg_banner[0] ? "<div class='ok'>" : "", msg_banner, msg_banner[0] ? "</div>" : "",
        g_cfg.enabled ? " selected" : "", !g_cfg.enabled ? " selected" : "",
        g_cfg.provider == 0 ? " selected" : "", g_cfg.provider == 1 ? " selected" : "",
        g_cfg.provider == 2 ? " selected" : "", g_cfg.provider == 3 ? " selected" : "",
        g_cfg.provider == 0 ? g_cfg.pv_ip : (g_cfg.provider == 1 ? g_cfg.ts_ip : g_cfg.custom_ip),
        g_cfg.provider == 0 ? g_cfg.pv_port : (g_cfg.provider == 1 ? g_cfg.ts_port : g_cfg.custom_port),
        g_cfg.bypass_lan ? " selected" : "", !g_cfg.bypass_lan ? " selected" : "");

    char hdr[256];
    int hdl = snprintf(hdr, sizeof(hdr),
        "HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", hl);
    sceNetSend(c, hdr, (unsigned)hdl, 0);
    sceNetSend(c, html, (unsigned)hl, 0);
    sceNetSocketClose(c);
}

static void install_with_choice(int provider) {
    sceIoMkdir("ur0:tai", 0777);
    if (!copy_file_bin(PLUGIN_SRC, PLUGIN_DST) || !copy_file_bin(SET_PLUGIN_SRC, SET_PLUGIN_DST)) {
        g_err = true;
        snprintf(g_status, sizeof(g_status), "Erreur copie ur0:tai/ (activez Unsafe Homebrew dans HENkaku).");
        return;
    }
    if (file_exists(TAI_CFG) && !file_exists(TAI_BAK)) copy_file_bin(TAI_CFG, TAI_BAK);
    char *txt = read_text_file(TAI_CFG);
    char *out = (char *)calloc(1, (txt ? strlen(txt) : 0) + 512);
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
            if (!ins_all && strcasecmp(cmp, "*ALL") == 0) { strcat(out, PLUGIN_DST "\n"); ins_all = true; }
            if (!ins_set && strcasecmp(cmp, "*NPXS10015") == 0) { strcat(out, SET_PLUGIN_DST "\n"); ins_set = true; }
        }
        free(txt);
    }
    if (!ins_all) { if (out[0] && out[strlen(out) - 1] != '\n') strcat(out, "\n"); strcat(out, "*ALL\n" PLUGIN_DST "\n"); }
    if (!ins_set) { if (out[0] && out[strlen(out) - 1] != '\n') strcat(out, "\n"); strcat(out, "*NPXS10015\n" SET_PLUGIN_DST "\n"); }
    bool ok = write_text_file(TAI_CFG, out);
    free(out);

    g_cfg.provider = provider;
    cfg_save();
    refresh_installed();
    if (ok && g_installed) {
        g_err = false;
        g_screen = 1;
        start_web_portal();
        snprintf(g_status, sizeof(g_status), "VitaVPN installe ! Scannez le QR Code 1 fois avec votre tel pour coller votre .conf.");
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

    refresh_net_info();
    cfg_load();
    refresh_installed();

    char *act = read_text_file(VPN_ACTION_PATH);
    if (act) {
        sceIoRemove(VPN_ACTION_PATH);
        g_screen = 1;
        start_web_portal();
        free(act);
    }

    int sel = 0;
    const int kRows = 5;
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    float t = 0.0f;
    bool running = true;

    const char *titles[5] = {
        "ProtonVPN / WireGuard  (100% Autonome sur la Vita !)",
        "Tailscale",
        "ProtonVPN + Tailscale  (Recommande)",
        "Configurer via Telephone (Portail QR - 1 seule fois)",
        "Desinstaller VitaVPN"
    };
    const char *descs[5] = {
        "Moteur WireGuard natif dans vitavpn.suprx : ZERO PC, ZERO telephone requis apres setup !",
        "Installe VitaVPN + Parametres -> Reseau -> VPN (profil Tailscale)",
        "Installe les deux profils pour basculer dans Parametres -> Reseau -> VPN",
        "Ouvre http://<vita>:8099 pour coller votre .conf WireGuard depuis votre tel",
        "Retire vitavpn.suprx et le menu Parametres -> Reseau -> VPN"
    };

    while (running) {
        t += 0.016f;
        if (g_screen == 1) poll_web_portal();

        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        if (g_screen == 0) {
            if (pressed & SCE_CTRL_UP)   sel = (sel + kRows - 1) % kRows;
            if (pressed & SCE_CTRL_DOWN) sel = (sel + 1) % kRows;
            if (pressed & SCE_CTRL_CROSS) {
                if (sel == 0) install_with_choice(0);
                else if (sel == 1) install_with_choice(1);
                else if (sel == 2) install_with_choice(0);
                else if (sel == 3) { g_screen = 1; start_web_portal(); }
                else if (sel == 4) uninstall_all();
            }
            if (pressed & SCE_CTRL_CIRCLE) running = false;
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
        } else {
            if (pressed & SCE_CTRL_SQUARE) test_standalone_wireguard();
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
                g_screen == 1 ? "VitaVPN  -  Configuration Unique (QR)" : "VitaVPN  -  VPN 100% Autonome PS Vita");
        }
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, 60, RGBA8(165, 205, 245, 235), 14,
                "WireGuard natif embarque : aucun PC ni telephone necessaire une fois configure !");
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
        } else {
            draw_qr_card(42.0f, 102.0f, 292.0f);
            vita2d_draw_rectangle(356, 102, 562, 292, RGBA8(14, 26, 54, 225));
            vita2d_draw_rectangle(356, 102, 562, 4, g_cfg.enabled ? RGBA8(80, 240, 160, 240) : RGBA8(100, 175, 255, 225));
            if (fnt_bold) {
                vita2d_font_draw_text(fnt_bold, 378, 138, RGBA8(120, 245, 175, 255), 20, "Setup unique depuis votre telephone");
                vita2d_font_draw_text(fnt_bold, 378, 170, RGBA8(155, 220, 255, 255), 17, g_qr_url);
            }
            if (fnt_reg) {
                vita2d_font_draw_text(fnt_reg, 378, 206, RGBA8(225, 238, 255, 245), 15, "1. Scannez ce QR Code avec votre tel (meme Wi-Fi).");
                vita2d_font_draw_text(fnt_reg, 378, 232, RGBA8(225, 238, 255, 245), 15, "2. Collez votre .conf WireGuard (ProtonVPN, Mullvad, etc.).");
                vita2d_font_draw_text(fnt_reg, 378, 258, RGBA8(225, 238, 255, 245), 15, "3. Fermez votre tel ! Appuyez sur CARRE pour tester le handshake.");
                vita2d_draw_rectangle(378, 276, 518, 58, RGBA8(8, 16, 34, 230));
                vita2d_font_draw_text(fnt_bold, 392, 299, RGBA8(140, 240, 185, 255), 14, g_wg_info);
                vita2d_font_draw_textf(fnt_reg, 392, 323, RGBA8(185, 215, 248, 240), 13,
                    "VPN: %s (%s) | Imports tel: %d",
                    g_cfg.provider == 0 ? "ProtonVPN/WireGuard Autonome" : (g_cfg.provider == 1 ? "Tailscale" : "Custom"),
                    g_cfg.enabled ? "ON" : "OFF", g_phone_saves);
                vita2d_font_draw_text(fnt_bold, 378, 368, RGBA8(150, 215, 255, 255), 15, "START : Redemarrer -> Parametres -> Reseau -> VPN");
            }
        }

        vita2d_draw_rectangle(32, 456, SCREEN_W - 64, 40, RGBA8(12, 22, 42, 235));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 46, 481, g_err ? RGBA8(255, 130, 130, 255) : RGBA8(145, 240, 185, 255), 15, g_status);
        }

        vita2d_draw_rectangle(0, SCREEN_H - 36, SCREEN_W, 36, RGBA8(0, 0, 0, 195));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, SCREEN_H - 12, RGBA8(225, 238, 255, 245), 15,
                g_screen == 1
                    ? "CARRE: Tester Handshake WireGuard (Autonome)    START: Redemarrer    O: Retour"
                    : "D-Pad: Choisir    X: Installer / Portail QR    START: Redemarrer    O: Quitter");
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    stop_web_portal();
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
