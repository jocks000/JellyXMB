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

#include "qrcodegen.h"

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
    int  mode;
    int  bypass_lan;
    int  installed_vpns;
    char ts_ip[48];
    int  ts_port;
    char ts_user[64];
    char pv_ip[48];
    int  pv_port;
    int  pv_mode;
    char pv_user[64];
    char pv_pass[64];
    char custom_ip[48];
    int  custom_port;
    char custom_user[64];
    char custom_pass[64];
} VpnCfg;

static VpnCfg g_cfg;
static char   g_status[224] = "Choisissez le VPN a installer ou scannez le QR Code depuis votre telephone.";
static bool   g_err = false;
static bool   g_installed = false;
static int    g_screen = 0;
static void  *g_net_mem = NULL;
static int    g_web_sock = -1;

static char   g_vita_ip[32] = "0.0.0.0";
static char   g_gw_ip[32]   = "192.168.43.1";
static char   g_qr_url[128] = "";
static char   g_detected_info[128] = "Aucun relais detecte - lancez VitaVPN-Phone ou Every Proxy sur votre tel";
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

static void refresh_net_info(void) {
    SceNetCtlInfo info;
    memset(&info, 0, sizeof(info));
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) >= 0 && info.ip_address[0]) {
        snprintf(g_vita_ip, sizeof(g_vita_ip), "%.31s", info.ip_address);
    }
    memset(&info, 0, sizeof(info));
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_DEFAULT_ROUTE, &info) >= 0 && info.default_route[0]) {
        snprintf(g_gw_ip, sizeof(g_gw_ip), "%.31s", info.default_route);
    }
    snprintf(g_qr_url, sizeof(g_qr_url), "http://%s:%d", g_vita_ip, WEB_PORT);
    g_qr_ready = qrcodegen_encodeText(g_qr_url, g_qr_tmp, g_qr_buf,
        qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN, 10, qrcodegen_Mask_AUTO, true);
}

static void cfg_defaults(void) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    g_cfg.provider = 0;
    g_cfg.mode = 0;
    g_cfg.bypass_lan = 1;
    g_cfg.installed_vpns = 3;
    snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%s", g_gw_ip);
    g_cfg.ts_port = 1055;
    snprintf(g_cfg.ts_user, sizeof(g_cfg.ts_user), "Telephone (Sans Fil)");
    snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%s", g_gw_ip);
    g_cfg.pv_port = 1055;
    g_cfg.pv_mode = 0;
    snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%s", g_gw_ip);
    g_cfg.custom_port = 1080;
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    int mode = (g_cfg.provider == 0) ? 0 : ((g_cfg.provider == 1) ? (g_cfg.pv_mode ? 1 : 0) : (g_cfg.provider == 3 ? 1 : (g_cfg.provider == 4 ? 2 : 0)));
    const char *sip = (g_cfg.provider == 0) ? g_cfg.ts_ip : ((g_cfg.provider == 1) ? g_cfg.pv_ip : g_cfg.custom_ip);
    int sport = (g_cfg.provider == 0) ? g_cfg.ts_port : ((g_cfg.provider == 1) ? g_cfg.pv_port : g_cfg.custom_port);
    const char *usr = (g_cfg.provider == 1) ? g_cfg.pv_user : ((g_cfg.provider >= 2) ? g_cfg.custom_user : "");
    const char *pwd = (g_cfg.provider == 1) ? g_cfg.pv_pass : ((g_cfg.provider >= 2) ? g_cfg.custom_pass : "");
    const char *pname = (g_cfg.provider == 0) ? "Tailscale" : ((g_cfg.provider == 1) ? "ProtonVPN" : "Custom");

    char out[1600];
    snprintf(out, sizeof(out),
        "enabled=%d\nprovider=%d\nmode=%d\nbypass_lan=%d\ninstalled_vpns=%d\n"
        "server_ip=%s\nserver_port=%d\nusername=%s\npassword=%s\n"
        "ts_ip=%s\nts_port=%d\nts_user=%s\npv_ip=%s\npv_port=%d\npv_mode=%d\npv_user=%s\npv_pass=%s\n"
        "custom_ip=%s\ncustom_port=%d\ncustom_user=%s\ncustom_pass=%s\nprofile_name=%s\n",
        g_cfg.enabled, g_cfg.provider, mode, g_cfg.bypass_lan, g_cfg.installed_vpns,
        sip, sport, usr, pwd,
        g_cfg.ts_ip, g_cfg.ts_port, g_cfg.ts_user, g_cfg.pv_ip, g_cfg.pv_port, g_cfg.pv_mode, g_cfg.pv_user, g_cfg.pv_pass,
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
        else if (strcmp(k, "ts_ip") == 0) snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%.47s", v);
        else if (strcmp(k, "ts_port") == 0) g_cfg.ts_port = atoi(v);
        else if (strcmp(k, "ts_user") == 0) snprintf(g_cfg.ts_user, sizeof(g_cfg.ts_user), "%.63s", v);
        else if (strcmp(k, "pv_ip") == 0) snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", v);
        else if (strcmp(k, "pv_port") == 0) g_cfg.pv_port = atoi(v);
        else if (strcmp(k, "pv_mode") == 0) g_cfg.pv_mode = atoi(v);
        else if (strcmp(k, "pv_user") == 0) snprintf(g_cfg.pv_user, sizeof(g_cfg.pv_user), "%.63s", v);
        else if (strcmp(k, "pv_pass") == 0) snprintf(g_cfg.pv_pass, sizeof(g_cfg.pv_pass), "%.63s", v);
        else if (strcmp(k, "custom_ip") == 0) snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
        else if (strcmp(k, "custom_port") == 0) g_cfg.custom_port = atoi(v);
        else if (strcmp(k, "custom_user") == 0) snprintf(g_cfg.custom_user, sizeof(g_cfg.custom_user), "%.63s", v);
        else if (strcmp(k, "custom_pass") == 0) snprintf(g_cfg.custom_pass, sizeof(g_cfg.custom_pass), "%.63s", v);
    }
    free(txt);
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

static bool probe_tcp_port(const char *ip, int port) {
    int s = sceNetSocket("vp_prb", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0) return false;
    int tmo = 650000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)port);
    if (sceNetInetPton(SCE_NET_AF_INET, ip, &sa.sin_addr) != 1) { sceNetSocketClose(s); return false; }
    int rc = sceNetConnect(s, (const SceNetSockaddr *)&sa, sizeof(sa));
    sceNetSocketClose(s);
    return (rc >= 0);
}

static void auto_detect_phone_relay(void) {
    refresh_net_info();
    int s = sceNetSocket("vp_disc", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
    if (s >= 0) {
        int bc = 1;
        sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &bc, sizeof(bc));
        int tmo = 1200000;
        sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
        SceNetSockaddrIn dst;
        memset(&dst, 0, sizeof(dst));
        dst.sin_len = sizeof(dst);
        dst.sin_family = SCE_NET_AF_INET;
        dst.sin_port = sceNetHtons(10550);
        dst.sin_addr.s_addr = 0xFFFFFFFFu;
        const char *msg = "VITAVPN_DISCOVER";
        sceNetSendto(s, msg, (unsigned)strlen(msg), 0, (const SceNetSockaddr *)&dst, sizeof(dst));
        char rep[96] = {0};
        SceNetSockaddrIn from;
        unsigned int flen = sizeof(from);
        int n = sceNetRecvfrom(s, rep, sizeof(rep) - 1, 0, (SceNetSockaddr *)&from, &flen);
        sceNetSocketClose(s);
        if (n > 0 && strncmp(rep, "VITASCALE_OK:", 13) == 0) {
            char ip_s[32] = {0};
            sceNetInetNtop(SCE_NET_AF_INET, &from.sin_addr, ip_s, sizeof(ip_s));
            int sp = 1055;
            sscanf(rep + 13, "%d", &sp);
            snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%s", ip_s);
            g_cfg.ts_port = sp;
            snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%s", ip_s);
            g_cfg.pv_port = sp;
            g_cfg.pv_mode = 0;
            g_cfg.enabled = 1;
            cfg_save();
            snprintf(g_detected_info, sizeof(g_detected_info), "Relais VitaVPN detecte : %s:%d (SOCKS5 actif !)", ip_s, sp);
            g_err = false;
            snprintf(g_status, sizeof(g_status), "Connecte automatiquement au relais sans fil %s:%d !", ip_s, sp);
            return;
        }
    }

    const int ports[4] = { 1055, 1080, 8888, 8080 };
    const int modes[4] = { 0, 0, 1, 1 };
    for (int i = 0; i < 4; i++) {
        if (probe_tcp_port(g_gw_ip, ports[i])) {
            snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%s", g_gw_ip);
            g_cfg.ts_port = ports[i];
            snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%s", g_gw_ip);
            g_cfg.pv_port = ports[i];
            g_cfg.pv_mode = modes[i];
            g_cfg.enabled = 1;
            cfg_save();
            snprintf(g_detected_info, sizeof(g_detected_info), "Hotspot Telephone detecte : %s:%d (%s)", g_gw_ip, ports[i], modes[i] ? "HTTP" : "SOCKS5");
            g_err = false;
            snprintf(g_status, sizeof(g_status), "Telephone detecte sur %s:%d ! VPN active.", g_gw_ip, ports[i]);
            return;
        }
    }
    snprintf(g_detected_info, sizeof(g_detected_info), "Passerelle Wi-Fi: %s (lancez VitaVPN-Phone.apk sur votre tel)", g_gw_ip);
    g_err = false;
    snprintf(g_status, sizeof(g_status), "Scannez le QR Code ci-contre avec votre telephone pour tout configurer !");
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

static void parse_query_param(const char *qs, const char *key, char *out, size_t out_sz) {
    out[0] = '\0';
    size_t kl = strlen(key);
    const char *p = qs;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
            const char *v = p + kl + 1;
            const char *amp = strchr(v, '&');
            char tmp[128];
            size_t vl = amp ? (size_t)(amp - v) : strlen(v);
            if (vl >= sizeof(tmp)) vl = sizeof(tmp) - 1;
            memcpy(tmp, v, vl);
            tmp[vl] = '\0';
            url_decode(tmp, out, out_sz);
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
    if (g_web_sock >= 0) {
        sceNetSocketClose(g_web_sock);
        g_web_sock = -1;
    }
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

    char req[1536] = {0};
    int r = sceNetRecv(c, req, sizeof(req) - 1, 0);
    if (r <= 0) { sceNetSocketClose(c); return; }

    char phone_ip[32] = {0};
    sceNetInetNtop(SCE_NET_AF_INET, &cli.sin_addr, phone_ip, sizeof(phone_ip));

    char *sp1 = strchr(req, ' ');
    char *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;
    if (sp1 && sp2) {
        *sp2 = '\0';
        const char *url = sp1 + 1;
        const char *qs = strchr(url, '?');
        if (strncmp(url, "/usephone", 9) == 0) {
            snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%.47s", phone_ip);
            snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", phone_ip);
            g_cfg.ts_port = 1055;
            g_cfg.pv_port = 1055;
            g_cfg.pv_mode = 0;
            g_cfg.enabled = 1;
            snprintf(g_cfg.ts_user, sizeof(g_cfg.ts_user), "Telephone (%s)", phone_ip);
            cfg_save();
            g_phone_saves++;
            snprintf(g_detected_info, sizeof(g_detected_info), "Telephone configure en 1 clic : %s:1055 !", phone_ip);
            snprintf(g_status, sizeof(g_status), "Configuration recue depuis votre telephone (%s) !", phone_ip);
        } else if (strncmp(url, "/save", 5) == 0 && qs) {
            char v[64];
            qs++;
            parse_query_param(qs, "en", v, sizeof(v)); if (v[0]) g_cfg.enabled = atoi(v);
            parse_query_param(qs, "prov", v, sizeof(v)); if (v[0]) g_cfg.provider = atoi(v);
            parse_query_param(qs, "ip", v, sizeof(v));
            if (v[0]) {
                if (g_cfg.provider == 0) snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%.47s", v);
                else if (g_cfg.provider == 1) snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", v);
                else snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
            }
            parse_query_param(qs, "port", v, sizeof(v));
            if (v[0]) {
                int pv = atoi(v);
                if (pv > 0 && pv <= 65535) {
                    if (g_cfg.provider == 0) g_cfg.ts_port = pv;
                    else if (g_cfg.provider == 1) g_cfg.pv_port = pv;
                    else g_cfg.custom_port = pv;
                }
            }
            parse_query_param(qs, "pmode", v, sizeof(v)); if (v[0]) g_cfg.pv_mode = atoi(v);
            parse_query_param(qs, "lan", v, sizeof(v)); if (v[0]) g_cfg.bypass_lan = atoi(v);
            parse_query_param(qs, "usr", v, sizeof(v));
            if (g_cfg.provider == 0 && v[0]) snprintf(g_cfg.ts_user, sizeof(g_cfg.ts_user), "%.63s", v);
            else if (g_cfg.provider == 1) snprintf(g_cfg.pv_user, sizeof(g_cfg.pv_user), "%.63s", v);
            else snprintf(g_cfg.custom_user, sizeof(g_cfg.custom_user), "%.63s", v);
            parse_query_param(qs, "pwd", v, sizeof(v));
            if (g_cfg.provider == 1) snprintf(g_cfg.pv_pass, sizeof(g_cfg.pv_pass), "%.63s", v);
            else if (g_cfg.provider >= 2) snprintf(g_cfg.custom_pass, sizeof(g_cfg.custom_pass), "%.63s", v);
            cfg_save();
            g_phone_saves++;
            snprintf(g_status, sizeof(g_status), "Configuration sauvegardee depuis votre telephone (%s) !", phone_ip);
        }
    }

    const char *cur_ip = (g_cfg.provider == 0) ? g_cfg.ts_ip : ((g_cfg.provider == 1) ? g_cfg.pv_ip : g_cfg.custom_ip);
    int cur_port = (g_cfg.provider == 0) ? g_cfg.ts_port : ((g_cfg.provider == 1) ? g_cfg.pv_port : g_cfg.custom_port);

    char html[3800];
    int hl = snprintf(html, sizeof(html),
        "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>VitaVPN Mobile</title><style>"
        "body{font-family:system-ui,sans-serif;background:#0b1324;color:#eef5ff;margin:0;padding:16px}"
        ".card{background:#13203d;border:1px solid #2a4678;border-radius:14px;padding:16px;max-width:460px;margin:0 auto 14px}"
        "h2{margin:0 0 8px;color:#7cc8ff}label{display:block;font-size:13px;color:#9fc0e8;margin:10px 0 4px}"
        "input,select{width:100%%;box-sizing:border-box;padding:11px;border-radius:9px;border:1px solid #355896;background:#0a1222;color:#fff;font-size:15px}"
        ".btn{display:block;width:100%%;padding:12px;border:none;border-radius:10px;font-size:15px;font-weight:700;margin-top:12px;text-align:center;text-decoration:none;cursor:pointer}"
        ".b1{background:#2d8cff;color:#fff}.b2{background:#1ea87c;color:#fff}.b3{background:#6d4aff;color:#fff}"
        ".ok{background:#12382b;border:1px solid #26c48a;padding:10px;border-radius:9px;font-size:13px;margin-bottom:10px}"
        "</style></head><body>"
        "<div class='card'><h2>VitaVPN - Controle Telephone</h2>"
        "<div class='ok'>PS Vita: %s | Telephone: %s | VPN: <b>%s</b></div>"
        "<a class='btn b2' href='/usephone'>1-Clic : Utiliser ce telephone (%s:1055)</a>"
        "<a class='btn b3' href='https://login.tailscale.com/start' target='_blank'>Connexion Tailscale (Google / GitHub / Apple)</a>"
        "<a class='btn' style='background:#3c2a75;color:#fff' href='https://account.protonvpn.com' target='_blank'>Compte ProtonVPN</a>"
        "</div><div class='card'><form method='GET' action='/save'>"
        "<label>Activer le VPN</label><select name='en'><option value='1'%s>ON (Actif)</option><option value='0'%s>OFF (Direct)</option></select>"
        "<label>Choisir VPN</label><select name='prov'>"
        "<option value='0'%s>Tailscale</option><option value='1'%s>ProtonVPN</option>"
        "<option value='2'%s>Custom SOCKS5</option><option value='3'%s>Custom HTTP</option></select>"
        "<label>IP Passerelle (Telephone / Serveur)</label><input name='ip' value='%s'>"
        "<label>Port (1055 VitaVPN-Phone / 8080 Every Proxy / 8888)</label><input name='port' value='%d'>"
        "<label>Protocole ProtonVPN</label><select name='pmode'><option value='0'%s>SOCKS5 (VitaVPN-Phone)</option><option value='1'%s>HTTP CONNECT</option></select>"
        "<label>Ignorer reseau local (LAN)</label><select name='lan'><option value='1'%s>Oui</option><option value='0'%s>Non</option></select>"
        "<label>Compte / Utilisateur (optionnel)</label><input name='usr' value='%s'>"
        "<label>Mot de passe (optionnel)</label><input name='pwd' type='password' value=''>"
        "<button class='btn b1' type='submit'>Enregistrer sur la PS Vita</button>"
        "</form></div></body></html>",
        g_vita_ip, phone_ip, g_cfg.enabled ? "ACTIF" : "OFF", phone_ip,
        g_cfg.enabled ? " selected" : "", !g_cfg.enabled ? " selected" : "",
        g_cfg.provider == 0 ? " selected" : "", g_cfg.provider == 1 ? " selected" : "",
        g_cfg.provider == 2 ? " selected" : "", g_cfg.provider == 3 ? " selected" : "",
        cur_ip, cur_port,
        g_cfg.pv_mode == 0 ? " selected" : "", g_cfg.pv_mode == 1 ? " selected" : "",
        g_cfg.bypass_lan ? " selected" : "", !g_cfg.bypass_lan ? " selected" : "",
        g_cfg.provider == 0 ? g_cfg.ts_user : (g_cfg.provider == 1 ? g_cfg.pv_user : g_cfg.custom_user));

    char hdr[256];
    int hdl = snprintf(hdr, sizeof(hdr),
        "HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", hl);
    sceNetSend(c, hdr, (unsigned)hdl, 0);
    sceNetSend(c, html, (unsigned)hl, 0);
    sceNetSocketClose(c);
}

static void install_with_choice(int provider, int installed_vpns) {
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
    g_cfg.installed_vpns = installed_vpns;
    cfg_save();
    refresh_installed();
    if (ok && g_installed) {
        g_err = false;
        g_screen = 1;
        start_web_portal();
        auto_detect_phone_relay();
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
        if (strncmp(act, "phone_pv", 8) == 0) g_cfg.provider = 1;
        else if (strncmp(act, "phone_ts", 8) == 0) g_cfg.provider = 0;
        cfg_save();
        g_screen = 1;
        start_web_portal();
        auto_detect_phone_relay();
        free(act);
    }

    int sel = 0;
    const int kRows = 5;
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    float t = 0.0f;
    bool running = true;

    const char *titles[5] = {
        "Tailscale  (Sans Fil via Telephone / Google)",
        "ProtonVPN  (Sans Fil via Telephone)",
        "Tailscale + ProtonVPN  (Recommande)",
        "Configurer depuis mon telephone (Portail QR Sans Fil)",
        "Desinstaller VitaVPN"
    };
    const char *descs[5] = {
        "Installe VitaVPN + Parametres -> Reseau -> VPN (Tailscale actif)",
        "Installe VitaVPN + Parametres -> Reseau -> VPN (ProtonVPN actif)",
        "Installe les deux VPN pour basculer dans Parametres -> Reseau -> VPN",
        "Ouvre le QR Code mobile http://<vita>:8099 + detection auto du telephone",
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
                if (sel == 0) install_with_choice(0, 1);
                else if (sel == 1) install_with_choice(1, 2);
                else if (sel == 2) install_with_choice(0, 3);
                else if (sel == 3) { g_screen = 1; start_web_portal(); auto_detect_phone_relay(); }
                else if (sel == 4) uninstall_all();
            }
            if (pressed & SCE_CTRL_CIRCLE) running = false;
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
        } else {
            if (pressed & SCE_CTRL_SQUARE) auto_detect_phone_relay();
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
                g_screen == 1 ? "VitaVPN  -  Configuration Sans Fil (Telephone)" : "VitaVPN  -  Installateur");
        }
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, 60, RGBA8(165, 205, 245, 235), 14,
                "100% Sans Fil avec votre telephone + Parametres -> Reseau -> VPN");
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
                vita2d_font_draw_text(fnt_bold, 378, 138, RGBA8(120, 245, 175, 255), 20, "Scannez avec votre telephone (Zero PC !)");
                vita2d_font_draw_text(fnt_bold, 378, 170, RGBA8(155, 220, 255, 255), 17, g_qr_url);
            }
            if (fnt_reg) {
                vita2d_font_draw_text(fnt_reg, 378, 206, RGBA8(225, 238, 255, 245), 15, "1. Connectez la Vita au partage Wi-Fi de votre telephone.");
                vita2d_font_draw_text(fnt_reg, 378, 232, RGBA8(225, 238, 255, 245), 15, "2. Sur le tel: lancez Tailscale (Google) ou ProtonVPN + VitaVPN-Phone.");
                vita2d_font_draw_text(fnt_reg, 378, 258, RGBA8(225, 238, 255, 245), 15, "3. Scannez ce QR Code (ou appuyez sur CARRE pour auto-detecter) !");
                vita2d_draw_rectangle(378, 276, 518, 56, RGBA8(8, 16, 34, 230));
                vita2d_font_draw_text(fnt_bold, 392, 299, RGBA8(140, 240, 185, 255), 14, g_detected_info);
                vita2d_font_draw_textf(fnt_reg, 392, 321, RGBA8(185, 215, 248, 240), 13,
                    "VPN actif: %s (%s) | Synchros tel: %d",
                    g_cfg.provider == 0 ? "Tailscale" : (g_cfg.provider == 1 ? "ProtonVPN" : "Custom"),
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
                    ? "CARRE: Auto-detecter le telephone    START: Redemarrer la Vita    O: Retour"
                    : "D-Pad: Choisir    X: Installer / Portail Telephone    START: Redemarrer    O: Quitter");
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
