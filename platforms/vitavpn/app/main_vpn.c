#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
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
#include "ts_core.h"
#include "ts_derp.h"
#include "wg_core.h"
#include "vitavpn/i18n.h"
#include "vitavpn/errors.h"

unsigned int _newlib_heap_size_user = 32 * 1024 * 1024;
int sceUserMainThreadStackSize = 1 * 1024 * 1024;

#define SCREEN_W         960
#define SCREEN_H         544
#define WEB_PORT         8099
#define VPN_DIR          "ux0:data/VitaVPN"
#define VPN_CFG_PATH     "ux0:data/VitaVPN/config.ini"
#define VPN_ACTION_PATH  "ux0:data/VitaVPN/action.txt"
#define VPN_TS_KEYS_PATH "ux0:data/VitaVPN/tailscale_keys.ini"
#define VPN_TS_PEERS_PATH "ux0:data/VitaVPN/tailscale_peers.ini"
#define PLUGIN_SRC       "app0:/plugin/vitavpn.suprx"
#define PLUGIN_DST       "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC   "app0:/plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST   "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG          "ur0:tai/config.txt"
#define TAI_BAK          "ur0:tai/config.txt.bak"
#define TS_CTRL_KEY_HEX  "7d2792f9c98d753d2042471536801949104c247f95eac770f8fb321595e2173b"
#define MAX_UI_PEERS     16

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
    char ts_self_ip[32];
    int  ts_use_proxy;
    char custom_ip[48];
    int  custom_port;
    char custom_user[64];
    char custom_pass[64];
} VpnCfg;

typedef struct {
    char name[40];
    char ts_ip[24];
    char pub_hex[65];
    char ep1[32];
    char ep2[32];
    int  derp;
    int  is_exit;
    char derp_ip[24];
    char derp_host[40];
} UiTsPeer;

static VpnCfg g_cfg;
static char   g_status[240] = "";
static bool   g_err = false;
static bool   g_installed = false;
static int    g_screen = 0;
static void  *g_net_mem = NULL;
static int    g_web_sock = -1;

static char   g_vita_ip[32] = "0.0.0.0";
static char   g_qr_url[128] = "";
static char   g_wg_info[144] = "";
static int    g_phone_saves = 0;

static uint8_t g_qr_buf[qrcodegen_BUFFER_LEN_MAX];
static uint8_t g_qr_tmp[qrcodegen_BUFFER_LEN_MAX];
static bool    g_qr_ready = false;

static uint8_t       g_ts_qr_buf[qrcodegen_BUFFER_LEN_MAX];
static uint8_t       g_ts_qr_tmp[qrcodegen_BUFFER_LEN_MAX];
static volatile int  g_ts_qr_ready = 0;
static volatile int  g_ts_state = 0;
static volatile int  g_ts_cancel = 0;
static volatile int  g_ts_running = 0;
static volatile int  g_ts_sock = -1;
static volatile int  g_ts_max_wait_iters = 0;
static SceUID        g_ts_thid = -1;
static char          g_ts_auth_url[160] = "";
static char          g_ts_msg[180] = "";
static UiTsPeer      g_ts_peers[MAX_UI_PEERS];
static int           g_ts_peer_cnt = 0;
static int           g_ts_peer_sel = 0;

static const char *tr4(const char *en, const char *fr, const char *pt, const char *es) {
    switch (vvpn_i18n_get_lang()) {
        case VVPN_LANG_FR: return fr;
        case VVPN_LANG_PT: return pt;
        case VVPN_LANG_ES: return es;
        default:           return en;
    }
}

static void init_default_ui_strings(void) {
    snprintf(g_status, sizeof(g_status), "%s", tr4(
        "Install VitaVPN: 100% standalone Tailscale (Google/GitHub) & ProtonVPN on PS Vita!",
        "Installez VitaVPN : Tailscale (Google/GitHub) et ProtonVPN 100% autonomes sur la Vita !",
        "Instale VitaVPN: Tailscale (Google/GitHub) e ProtonVPN 100% autonomos na PS Vita!",
        "Instala VitaVPN: Tailscale (Google/GitHub) y ProtonVPN 100% autonomos en PS Vita!"));
    snprintf(g_wg_info, sizeof(g_wg_info), "%s", tr4(
        "Waiting for WireGuard (.conf) pasted from your phone",
        "En attente d'une config WireGuard (.conf) collee depuis votre telephone",
        "A aguardar configuracao WireGuard (.conf) enviada do telemovel",
        "Esperando configuracion WireGuard (.conf) pegada desde tu movil"));
    snprintf(g_ts_msg, sizeof(g_ts_msg), "%s", tr4(
        "Press TRIANGLE to sign in to Tailscale (Google / GitHub / Apple)",
        "Appuyez sur TRIANGLE pour connecter Tailscale (Google / GitHub / Apple)",
        "Prima TRIANGULO para entrar no Tailscale (Google / GitHub / Apple)",
        "Pulsa TRIANGULO para iniciar Tailscale (Google / GitHub / Apple)"));
}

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

static void make_rand32(uint8_t out[32], uint32_t salt) {
    uint64_t t = sceKernelGetProcessTimeWide();
    uint32_t seed = (uint32_t)(t ^ (t >> 32) ^ salt ^ (uint32_t)(uintptr_t)out);
    for (int i = 0; i < 32; i++) {
        seed = seed * 1664525u + 1013904223u;
        out[i] = (uint8_t)((seed >> 24) ^ (uint8_t)(t >> (i & 31)));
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
    g_cfg.provider = 1;
    g_cfg.bypass_lan = 1;
    g_cfg.installed_vpns = 3;
    snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "185.159.157.1");
    g_cfg.pv_port = 51820;
    snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "10.2.0.2");
    snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "192.168.1.100");
    g_cfg.ts_port = 1055;
    g_cfg.ts_use_proxy = 0;
    snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "192.168.1.100");
    g_cfg.custom_port = 1080;
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    int mode = (g_cfg.provider == 0) ? 2 : ((g_cfg.provider == 1) ? (g_cfg.ts_use_proxy ? 0 : 3) : ((g_cfg.provider == 3) ? 1 : 0));
    const char *sip = (g_cfg.provider == 0) ? g_cfg.pv_ip : ((g_cfg.provider == 1) ? g_cfg.ts_ip : g_cfg.custom_ip);
    int sport = (g_cfg.provider == 0) ? g_cfg.pv_port : ((g_cfg.provider == 1) ? g_cfg.ts_port : g_cfg.custom_port);
    const char *usr = (g_cfg.provider >= 2) ? g_cfg.custom_user : "";
    const char *pwd = (g_cfg.provider >= 2) ? g_cfg.custom_pass : "";
    const char *pname = (g_cfg.provider == 0) ? "ProtonVPN-WireGuard" : ((g_cfg.provider == 1) ? (g_cfg.ts_use_proxy ? "Tailscale-Proxy" : "Tailscale-Autonome") : "Custom");

    char out[2048];
    snprintf(out, sizeof(out),
        "enabled=%d\nprovider=%d\nmode=%d\nbypass_lan=%d\ninstalled_vpns=%d\n"
        "server_ip=%s\nserver_port=%d\nusername=%s\npassword=%s\n"
        "pv_ip=%s\npv_port=%d\nwg_address=%s\nwg_pubkey=%s\nwg_privkey=%s\nwg_psk=%s\n"
        "ts_ip=%s\nts_port=%d\nts_user=%s\nts_self_ip=%s\nts_use_proxy=%d\n"
        "custom_ip=%s\ncustom_port=%d\ncustom_user=%s\ncustom_pass=%s\nprofile_name=%s\n",
        g_cfg.enabled, g_cfg.provider, mode, g_cfg.bypass_lan, g_cfg.installed_vpns,
        sip, sport, usr, pwd,
        g_cfg.pv_ip, g_cfg.pv_port, g_cfg.wg_address, g_cfg.wg_pubkey, g_cfg.wg_privkey, g_cfg.wg_psk,
        g_cfg.ts_ip, g_cfg.ts_port, g_cfg.ts_user, g_cfg.ts_self_ip, g_cfg.ts_use_proxy,
        g_cfg.custom_ip, g_cfg.custom_port, g_cfg.custom_user, g_cfg.custom_pass, pname);
    write_text_file(VPN_CFG_PATH, out);
}

static void load_saved_ts_peers(void) {
    g_ts_peer_cnt = 0;
    char *txt = read_text_file(VPN_TS_PEERS_PATH);
    if (!txt) return;
    char *p = txt;
    while (*p && g_ts_peer_cnt < MAX_UI_PEERS) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        if (!line[0] || line[0] == '#') continue;
        char *f[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        int fi = 0;
        f[fi++] = line;
        for (char *q = line; *q && fi < 9; q++) {
            if (*q == '|') { *q = '\0'; f[fi++] = q + 1; }
        }
        if (fi < 4) continue;
        UiTsPeer *u = &g_ts_peers[g_ts_peer_cnt++];
        memset(u, 0, sizeof(*u));
        snprintf(u->ts_ip, sizeof(u->ts_ip), "%.23s", f[0]);
        snprintf(u->pub_hex, sizeof(u->pub_hex), "%.64s", f[1]);
        snprintf(u->ep1, sizeof(u->ep1), "%.31s", f[2]);
        snprintf(u->ep2, sizeof(u->ep2), "%.31s", f[3]);
        if (fi >= 5) u->derp = atoi(f[4]);
        if (fi >= 6) u->is_exit = atoi(f[5]);
        if (fi >= 7 && f[6][0]) snprintf(u->name, sizeof(u->name), "%.39s", f[6]);
        else snprintf(u->name, sizeof(u->name), "peer-%d", g_ts_peer_cnt);
        if (fi >= 9 && f[7][0] && f[8][0]) {
            snprintf(u->derp_ip, sizeof(u->derp_ip), "%.23s", f[7]);
            snprintf(u->derp_host, sizeof(u->derp_host), "%.39s", f[8]);
        } else {
            snprintf(u->derp_ip, sizeof(u->derp_ip), "176.58.90.147");
            snprintf(u->derp_host, sizeof(u->derp_host), "derp18b.tailscale.com");
        }
    }
    free(txt);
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
        else if (strcmp(k, "ts_self_ip") == 0) snprintf(g_cfg.ts_self_ip, sizeof(g_cfg.ts_self_ip), "%.31s", v);
        else if (strcmp(k, "ts_use_proxy") == 0) g_cfg.ts_use_proxy = atoi(v);
        else if (strcmp(k, "custom_ip") == 0) snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
        else if (strcmp(k, "custom_port") == 0) g_cfg.custom_port = atoi(v);
        else if (strcmp(k, "custom_user") == 0) snprintf(g_cfg.custom_user, sizeof(g_cfg.custom_user), "%.63s", v);
        else if (strcmp(k, "custom_pass") == 0) snprintf(g_cfg.custom_pass, sizeof(g_cfg.custom_pass), "%.63s", v);
    }
    free(txt);
    if (g_cfg.wg_privkey[0] && g_cfg.wg_pubkey[0]) {
        snprintf(g_wg_info, sizeof(g_wg_info), "WireGuard pret : %s:%d (tunnel %s) - CARRE pour tester", g_cfg.pv_ip, g_cfg.pv_port, g_cfg.wg_address);
    }
    load_saved_ts_peers();
    if (g_cfg.ts_self_ip[0] && g_ts_peer_cnt > 0) {
        g_ts_state = 3;
        snprintf(g_ts_msg, sizeof(g_ts_msg), tr4(
            "Connected: %s (%s) - %d Tailnet device(s)",
            "Connecte : %s (%s) - %d appareil(s) Tailnet",
            "Ligado: %s (%s) - %d dispositivo(s) Tailnet",
            "Conectado: %s (%s) - %d dispositivo(s) Tailnet"),
            g_cfg.ts_user[0] ? g_cfg.ts_user : "Tailscale", g_cfg.ts_self_ip, g_ts_peer_cnt);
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

static int resolve_host_ipv4(const char *host, SceNetInAddr *out) {
    if (sceNetInetPton(SCE_NET_AF_INET, host, out) == 1) return 0;
    int rid = sceNetResolverCreate("ts_dns", NULL, 0);
    if (rid < 0) return -1;
    int r = sceNetResolverStartNtoa(rid, host, out, 0, 0, 0);
    sceNetResolverDestroy(rid);
    return (r >= 0) ? 0 : -1;
}

static int ts_load_or_create_keys(uint8_t mach_priv[32], uint8_t node_priv[32]) {
    int got_m = 0, got_n = 0;
    char *txt = read_text_file(VPN_TS_KEYS_PATH);
    if (txt) {
        char *p = txt;
        while (*p) {
            char *line = p;
            while (*p && *p != '\n' && *p != '\r') p++;
            if (*p) *p++ = '\0';
            while (*p == '\n' || *p == '\r') p++;
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = '\0';
            if (strcmp(line, "mach_priv") == 0 && ts_hex_decode(eq + 1, mach_priv, 32) == 0) got_m = 1;
            else if (strcmp(line, "node_priv") == 0 && ts_hex_decode(eq + 1, node_priv, 32) == 0) got_n = 1;
        }
        free(txt);
    }
    if (!got_m) make_rand32(mach_priv, 0x11223344u);
    if (!got_n) make_rand32(node_priv, 0x55667788u);
    if (!got_m || !got_n) {
        sceIoMkdir("ux0:data", 0777);
        sceIoMkdir(VPN_DIR, 0777);
        char mh[65], nh[65], out[320];
        ts_hex_encode(mh, mach_priv, 32);
        ts_hex_encode(nh, node_priv, 32);
        snprintf(out, sizeof(out), "mach_priv=%s\nnode_priv=%s\nself_ip=%s\nlogin=%s\n", mh, nh, g_cfg.ts_self_ip, g_cfg.ts_user);
        write_text_file(VPN_TS_KEYS_PATH, out);
    }
    return 0;
}

static void ts_save_keys(const uint8_t mach_priv[32], const uint8_t node_priv[32], const char *self_ip, const char *login) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    char mh[65], nh[65], out[360];
    ts_hex_encode(mh, mach_priv, 32);
    ts_hex_encode(nh, node_priv, 32);
    snprintf(out, sizeof(out), "mach_priv=%s\nnode_priv=%s\nself_ip=%s\nlogin=%s\n", mh, nh, self_ip ? self_ip : "", login ? login : "");
    write_text_file(VPN_TS_KEYS_PATH, out);
}

static void discover_stun_endpoint(char *out_ep, size_t out_sz) {
    out_ep[0] = '\0';
    SceNetInAddr dst;
    if (resolve_host_ipv4("derp10.tailscale.com", &dst) < 0 &&
        resolve_host_ipv4("derp1.tailscale.com", &dst) < 0) return;

    int s = sceNetSocket("ts_stun", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
    if (s < 0) return;
    int tmo = 800000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    SceNetSockaddrIn la;
    memset(&la, 0, sizeof(la));
    la.sin_len = sizeof(la);
    la.sin_family = SCE_NET_AF_INET;
    la.sin_port = sceNetHtons(41641);
    sceNetBind(s, (const SceNetSockaddr *)&la, sizeof(la));

    uint8_t req[20] = { 0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42,
                        0x56, 0x49, 0x54, 0x41, 0x56, 0x50, 0x4E, 0x31, 0x01, 0x02, 0x03, 0x04 };
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons(3478);
    sa.sin_addr = dst;
    sceNetSendto(s, req, 20, 0, (const SceNetSockaddr *)&sa, sizeof(sa));

    uint8_t resp[256];
    SceNetSockaddrIn from;
    unsigned int flen = sizeof(from);
    int r = sceNetRecvfrom(s, resp, sizeof(resp), 0, (SceNetSockaddr *)&from, &flen);
    sceNetSocketClose(s);
    if (r < 28 || resp[0] != 0x01 || resp[1] != 0x01) return;

    int off = 20;
    while (off + 4 <= r) {
        uint16_t atype = (uint16_t)(((uint16_t)resp[off] << 8) | resp[off + 1]);
        uint16_t alen  = (uint16_t)(((uint16_t)resp[off + 2] << 8) | resp[off + 3]);
        off += 4;
        if (off + alen > r) break;
        if (atype == 0x0020 && alen >= 8 && resp[off + 1] == 0x01) {
            uint16_t xport = (uint16_t)((((uint16_t)resp[off + 2] << 8) | resp[off + 3]) ^ 0x2112u);
            uint8_t a = resp[off + 4] ^ 0x21u;
            uint8_t b = resp[off + 5] ^ 0x12u;
            uint8_t c = resp[off + 6] ^ 0xA4u;
            uint8_t d = resp[off + 7] ^ 0x42u;
            snprintf(out_ep, out_sz, "%u.%u.%u.%u:%u", a, b, c, d, xport);
            return;
        }
        off += (alen + 3) & ~3;
    }
}

static int vita_ts_read(void *ctx, uint8_t *buf, size_t len) {
    int s = *(int *)ctx;
    int wait_iters = 0;
    while (!g_ts_cancel) {
        int r = sceNetRecv(s, buf, (unsigned int)len, 0);
        if (r > 0) return r;
        if (r == 0) return 0;
        if (r == (int)SCE_NET_ERROR_EAGAIN || r == (int)SCE_NET_ERROR_ETIMEDOUT || r == (int)SCE_NET_ERROR_EINTR) {
            if (g_ts_max_wait_iters > 0 && ++wait_iters >= g_ts_max_wait_iters) return -1;
            continue;
        }
        return -1;
    }
    return -1;
}

static int vita_ts_write(void *ctx, const uint8_t *buf, size_t len) {
    int s = *(int *)ctx;
    if (g_ts_cancel) return -1;
    return sceNetSend(s, buf, (unsigned int)len, 0);
}

static bool is_ipv4_endpoint(const char *ep) {
    if (!ep || ep[0] == '[') return false;
    int dots = 0;
    for (const char *p = ep; *p && *p != ':'; p++) {
        if (*p == '.') dots++;
        else if (*p < '0' || *p > '9') return false;
    }
    return (dots == 3 && strchr(ep, ':') != NULL);
}

static bool is_private_ep(const char *ep) {
    return (strncmp(ep, "192.168.", 8) == 0 || strncmp(ep, "10.", 3) == 0 || strncmp(ep, "172.", 4) == 0);
}

static void strip_cidr(const char *in, char *out, size_t sz) {
    snprintf(out, sz, "%s", in ? in : "");
    char *sl = strchr(out, '/');
    if (sl) *sl = '\0';
}

static int parse_and_save_map_response(char *raw, int raw_len, const uint8_t mach_priv[32], const uint8_t node_priv[32]) {
    if (!raw || raw_len < 10) return -1;
    const char *jtxt = raw;
    if (raw_len > 4 && raw[0] != '{' && raw[4] == '{') {
        uint32_t flen = ((uint32_t)(uint8_t)raw[0]) | ((uint32_t)(uint8_t)raw[1] << 8) |
                        ((uint32_t)(uint8_t)raw[2] << 16) | ((uint32_t)(uint8_t)raw[3] << 24);
        if ((int)(4 + flen) <= raw_len) raw[4 + flen] = '\0';
        jtxt = raw + 4;
    } else {
        const char *brace = strchr(raw, '{');
        if (brace) jtxt = brace;
    }

    cJSON *root = cJSON_Parse(jtxt);
    if (!root) return -2;

    cJSON *node = cJSON_GetObjectItemCaseSensitive(root, "Node");
    if (node) {
        cJSON *addrs = cJSON_GetObjectItemCaseSensitive(node, "Addresses");
        if (cJSON_IsArray(addrs) && cJSON_GetArraySize(addrs) > 0) {
            cJSON *a0 = cJSON_GetArrayItem(addrs, 0);
            if (cJSON_IsString(a0)) strip_cidr(a0->valuestring, g_cfg.ts_self_ip, sizeof(g_cfg.ts_self_ip));
        }
    }

    cJSON *dmap = cJSON_GetObjectItemCaseSensitive(root, "DERPMap");
    cJSON *dregs = dmap ? cJSON_GetObjectItemCaseSensitive(dmap, "Regions") : NULL;

    char *pout = (char *)calloc(1, 8192);
    int pcnt = 0;
    cJSON *peers = cJSON_GetObjectItemCaseSensitive(root, "Peers");
    if (pout && cJSON_IsArray(peers)) {
        int n = cJSON_GetArraySize(peers);
        for (int i = 0; i < n && pcnt < MAX_UI_PEERS; i++) {
            cJSON *pr = cJSON_GetArrayItem(peers, i);
            cJSON *key = cJSON_GetObjectItemCaseSensitive(pr, "Key");
            cJSON *addrs = cJSON_GetObjectItemCaseSensitive(pr, "Addresses");
            if (!cJSON_IsString(key) || !cJSON_IsArray(addrs) || cJSON_GetArraySize(addrs) == 0) continue;

            const char *kstr = key->valuestring;
            if (strncmp(kstr, "nodekey:", 8) == 0) kstr += 8;
            if (strlen(kstr) < 64) continue;

            char ip4[24] = "";
            int ac = cJSON_GetArraySize(addrs);
            for (int a = 0; a < ac; a++) {
                cJSON *ai = cJSON_GetArrayItem(addrs, a);
                if (cJSON_IsString(ai) && strchr(ai->valuestring, '.') != NULL) {
                    strip_cidr(ai->valuestring, ip4, sizeof(ip4));
                    break;
                }
            }
            if (!ip4[0]) continue;

            char ep_lan[32] = "", ep_wan[32] = "";
            cJSON *eps = cJSON_GetObjectItemCaseSensitive(pr, "Endpoints");
            if (cJSON_IsArray(eps)) {
                int ec = cJSON_GetArraySize(eps);
                for (int e = 0; e < ec; e++) {
                    cJSON *ei = cJSON_GetArrayItem(eps, e);
                    if (!cJSON_IsString(ei) || !is_ipv4_endpoint(ei->valuestring)) continue;
                    if (is_private_ep(ei->valuestring)) {
                        if (!ep_lan[0]) snprintf(ep_lan, sizeof(ep_lan), "%.31s", ei->valuestring);
                    } else {
                        if (!ep_wan[0]) snprintf(ep_wan, sizeof(ep_wan), "%.31s", ei->valuestring);
                    }
                }
            }
            const char *ep1 = ep_lan[0] ? ep_lan : ep_wan;
            const char *ep2 = (ep_lan[0] && ep_wan[0]) ? ep_wan : "";

            int derp = 0;
            cJSON *hd = cJSON_GetObjectItemCaseSensitive(pr, "HomeDERP");
            if (cJSON_IsNumber(hd) && hd->valueint > 0) {
                derp = hd->valueint;
            } else {
                cJSON *dj = cJSON_GetObjectItemCaseSensitive(pr, "DERP");
                if (cJSON_IsString(dj)) {
                    const char *col = strrchr(dj->valuestring, ':');
                    if (col) derp = atoi(col + 1);
                }
            }
            char dip[24] = "176.58.90.147", dhost[40] = "derp18b.tailscale.com";
            if (dregs && derp > 0) {
                char rkey[16];
                snprintf(rkey, sizeof(rkey), "%d", derp);
                cJSON *reg = cJSON_GetObjectItemCaseSensitive(dregs, rkey);
                cJSON *nodes = reg ? cJSON_GetObjectItemCaseSensitive(reg, "Nodes") : NULL;
                cJSON *n0 = (cJSON_IsArray(nodes) && cJSON_GetArraySize(nodes) > 0) ? cJSON_GetArrayItem(nodes, 0) : NULL;
                if (n0) {
                    cJSON *ni = cJSON_GetObjectItemCaseSensitive(n0, "IPv4");
                    cJSON *nh = cJSON_GetObjectItemCaseSensitive(n0, "HostName");
                    if (cJSON_IsString(ni) && ni->valuestring[0]) snprintf(dip, sizeof(dip), "%.23s", ni->valuestring);
                    if (cJSON_IsString(nh) && nh->valuestring[0]) snprintf(dhost, sizeof(dhost), "%.39s", nh->valuestring);
                }
            }

            int is_exit = 0;
            cJSON *alw = cJSON_GetObjectItemCaseSensitive(pr, "AllowedIPs");
            if (cJSON_IsArray(alw)) {
                int lc = cJSON_GetArraySize(alw);
                for (int l = 0; l < lc; l++) {
                    cJSON *li = cJSON_GetArrayItem(alw, l);
                    if (cJSON_IsString(li) && strcmp(li->valuestring, "0.0.0.0/0") == 0) is_exit = 1;
                }
            }

            char hname[40] = "";
            cJSON *hi = cJSON_GetObjectItemCaseSensitive(pr, "Hostinfo");
            if (hi) {
                cJSON *hn = cJSON_GetObjectItemCaseSensitive(hi, "Hostname");
                if (cJSON_IsString(hn) && hn->valuestring[0]) snprintf(hname, sizeof(hname), "%.39s", hn->valuestring);
            }
            if (!hname[0]) {
                cJSON *nm = cJSON_GetObjectItemCaseSensitive(pr, "Name");
                if (cJSON_IsString(nm) && nm->valuestring[0]) {
                    snprintf(hname, sizeof(hname), "%.39s", nm->valuestring);
                    char *dot = strchr(hname, '.');
                    if (dot) *dot = '\0';
                }
            }
            if (!hname[0]) snprintf(hname, sizeof(hname), "node-%d", pcnt + 1);

            UiTsPeer *u = &g_ts_peers[pcnt++];
            memset(u, 0, sizeof(*u));
            snprintf(u->name, sizeof(u->name), "%.39s", hname);
            snprintf(u->ts_ip, sizeof(u->ts_ip), "%.23s", ip4);
            snprintf(u->pub_hex, sizeof(u->pub_hex), "%.64s", kstr);
            snprintf(u->ep1, sizeof(u->ep1), "%.31s", ep1);
            snprintf(u->ep2, sizeof(u->ep2), "%.31s", ep2);
            u->derp = derp;
            u->is_exit = is_exit;
            snprintf(u->derp_ip, sizeof(u->derp_ip), "%.23s", dip);
            snprintf(u->derp_host, sizeof(u->derp_host), "%.39s", dhost);

            char line[280];
            snprintf(line, sizeof(line), "%s|%s|%s|%s|%d|%d|%s|%s|%s\n", ip4, u->pub_hex, ep1, ep2, derp, is_exit, hname, dip, dhost);
            if (strlen(pout) + strlen(line) + 1 < 8192) strcat(pout, line);
        }
        write_text_file(VPN_TS_PEERS_PATH, pout);
    }
    if (pout) free(pout);
    cJSON_Delete(root);

    g_ts_peer_cnt = pcnt;
    g_ts_peer_sel = 0;
    ts_save_keys(mach_priv, node_priv, g_cfg.ts_self_ip, g_cfg.ts_user);
    g_cfg.provider = 1;
    g_cfg.ts_use_proxy = 0;
    g_cfg.enabled = 1;
    cfg_save();
    return pcnt;
}

static int ts_auth_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    g_ts_running = 1;
    g_ts_state = 1;
    g_ts_qr_ready = 0;
    g_ts_max_wait_iters = 20;
    g_ts_auth_url[0] = '\0';
    snprintf(g_ts_msg, sizeof(g_ts_msg), "%s", tr4(
        "Encrypted Noise_IK connection to controlplane.tailscale.com...",
        "Connexion chiffree Noise_IK vers controlplane.tailscale.com...",
        "Ligacao cifrada Noise_IK para controlplane.tailscale.com...",
        "Conexion cifrada Noise_IK hacia controlplane.tailscale.com..."));

    uint8_t ctrl_pub[32], mach_priv[32], node_priv[32], node_pub[32], rand32[32], init101[101];
    ts_hex_decode(TS_CTRL_KEY_HEX, ctrl_pub, 32);
    ts_load_or_create_keys(mach_priv, node_priv);
    wg_x25519_base(node_pub, node_priv);
    make_rand32(rand32, 0x99887766u);

    char stun_ep[40] = "";
    discover_stun_endpoint(stun_ep, sizeof(stun_ep));

    SceNetInAddr ctrl_ip;
    if (g_ts_cancel || resolve_host_ipv4("controlplane.tailscale.com", &ctrl_ip) < 0) {
        if (!g_ts_cancel) { g_ts_state = 4; vvpn_err_format(VF_ERR_DNS_FAILED, "controlplane.tailscale.com", g_ts_msg, sizeof(g_ts_msg)); }
        g_ts_running = 0;
        return 0;
    }

    int s = sceNetSocket("ts_ctrl", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0) { g_ts_state = 4; vvpn_err_format(VF_ERR_SOCKET_CREATE, NULL, g_ts_msg, sizeof(g_ts_msg)); g_ts_running = 0; return 0; }
    g_ts_sock = s;
    int tmo = 400000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    int stmo = 5000000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &stmo, sizeof(stmo));

    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons(80);
    sa.sin_addr = ctrl_ip;

    if (sceNetConnect(s, (const SceNetSockaddr *)&sa, sizeof(sa)) < 0) {
        sceNetSocketClose(s); g_ts_sock = -1;
        if (!g_ts_cancel) { g_ts_state = 4; vvpn_err_format(VF_ERR_TCP_CONNECT, "controlplane.tailscale.com:80", g_ts_msg, sizeof(g_ts_msg)); }
        g_ts_running = 0;
        return 0;
    }

    TsNoiseConn *nc = (TsNoiseConn *)calloc(1, sizeof(TsNoiseConn));
    char *resp_buf = (char *)malloc(131072);
    if (!nc || !resp_buf) {
        if (nc) free(nc);
        if (resp_buf) free(resp_buf);
        sceNetSocketClose(s); g_ts_sock = -1; g_ts_state = 4;
        vvpn_err_format(VF_ERR_SYS_OOM, NULL, g_ts_msg, sizeof(g_ts_msg));
        g_ts_running = 0;
        return 0;
    }

    ts_noise_init_handshake(nc, mach_priv, ctrl_pub, rand32, 109, init101);
    char init_b64[200];
    ts_b64_encode(init101, 101, init_b64);

    char upg[512];
    int ul = snprintf(upg, sizeof(upg),
        "POST /ts2021 HTTP/1.1\r\nHost: controlplane.tailscale.com\r\n"
        "Upgrade: tailscale-control-protocol\r\nConnection: upgrade\r\n"
        "X-Tailscale-Handshake: %s\r\n\r\n", init_b64);
    sceNetSend(s, upg, (unsigned int)ul, 0);

    char hdr[1024];
    int hl = 0;
    while (hl < 1023 && !g_ts_cancel) {
        int r = vita_ts_read(&s, (uint8_t *)(hdr + hl), 1);
        if (r <= 0) break;
        hl++;
        if (hl >= 4 && memcmp(hdr + hl - 4, "\r\n\r\n", 4) == 0) break;
    }
    hdr[hl] = '\0';

    if (g_ts_cancel || strstr(hdr, "101") == NULL ||
        ts_noise_finish_handshake(nc, vita_ts_read, vita_ts_write, &s) < 0 ||
        ts_h2_init(nc) < 0) {
        if (!g_ts_cancel) { g_ts_state = 4; vvpn_err_format(VF_ERR_VPN_TS_NOISE, NULL, g_ts_msg, sizeof(g_ts_msg)); }
        free(resp_buf); free(nc); sceNetSocketClose(s); g_ts_sock = -1; g_ts_running = 0;
        return 0;
    }

    char node_hex[65];
    ts_hex_encode(node_hex, node_pub, 32);
    char jreq[640];
    snprintf(jreq, sizeof(jreq),
        "{\"Version\":109,\"NodeKey\":\"nodekey:%s\",\"Hostinfo\":{\"Hostname\":\"psvita\",\"OS\":\"psvita\",\"OSVersion\":\"3.65\"}}",
        node_hex);

    int hst = 0;
    int rl = ts_h2_post_json(nc, "unused", "/machine/register", jreq, resp_buf, 16384, &hst);
    bool authed = false;
    char auth_url[160] = "";

    if (rl > 0 && hst == 200) {
        cJSON *rj = cJSON_Parse(resp_buf);
        if (rj) {
            cJSON *ma = cJSON_GetObjectItemCaseSensitive(rj, "MachineAuthorized");
            cJSON *au = cJSON_GetObjectItemCaseSensitive(rj, "AuthURL");
            cJSON *lg = cJSON_GetObjectItemCaseSensitive(rj, "Login");
            if (cJSON_IsTrue(ma)) authed = true;
            if (cJSON_IsString(au) && au->valuestring[0]) snprintf(auth_url, sizeof(auth_url), "%.159s", au->valuestring);
            if (lg) {
                cJSON *ln = cJSON_GetObjectItemCaseSensitive(lg, "LoginName");
                if (cJSON_IsString(ln) && ln->valuestring[0]) snprintf(g_cfg.ts_user, sizeof(g_cfg.ts_user), "%.63s", ln->valuestring);
            }
            cJSON_Delete(rj);
        }
    }

    if (!authed && auth_url[0] && !g_ts_cancel) {
        snprintf(g_ts_auth_url, sizeof(g_ts_auth_url), "%.159s", auth_url);
        bool okq = qrcodegen_encodeText(g_ts_auth_url, g_ts_qr_tmp, g_ts_qr_buf,
            qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN, 12, qrcodegen_Mask_AUTO, true);
        __sync_synchronize();
        g_ts_qr_ready = okq ? 1 : 0;
        g_ts_state = 2;
        snprintf(g_ts_msg, sizeof(g_ts_msg), "%s", tr4(
            "Scan the official Tailscale QR and sign in (Google/GitHub/Apple)!",
            "Scannez le QR officiel Tailscale et connectez-vous (Google/GitHub/Apple) !",
            "Leia o QR oficial Tailscale e inicie sessao (Google/GitHub/Apple)!",
            "Escanea el QR oficial de Tailscale e inicia sesion (Google/GitHub/Apple)!"));

        snprintf(jreq, sizeof(jreq),
            "{\"Version\":109,\"NodeKey\":\"nodekey:%s\",\"Followup\":\"%s\",\"Hostinfo\":{\"Hostname\":\"psvita\",\"OS\":\"psvita\",\"OSVersion\":\"3.65\"}}",
            node_hex, auth_url);
        g_ts_max_wait_iters = 0;
        rl = ts_h2_post_json(nc, "unused", "/machine/register", jreq, resp_buf, 16384, &hst);
        g_ts_max_wait_iters = 25;
        if (rl > 0 && hst == 200) {
            cJSON *rj = cJSON_Parse(resp_buf);
            if (rj) {
                cJSON *ma = cJSON_GetObjectItemCaseSensitive(rj, "MachineAuthorized");
                cJSON *lg = cJSON_GetObjectItemCaseSensitive(rj, "Login");
                if (cJSON_IsTrue(ma)) authed = true;
                if (lg) {
                    cJSON *ln = cJSON_GetObjectItemCaseSensitive(lg, "LoginName");
                    if (cJSON_IsString(ln) && ln->valuestring[0]) snprintf(g_cfg.ts_user, sizeof(g_cfg.ts_user), "%.63s", ln->valuestring);
                }
                cJSON_Delete(rj);
            }
        }
    }

    if (authed && !g_ts_cancel) {
        snprintf(g_ts_msg, sizeof(g_ts_msg), "%s", tr4(
            "Authorized! Fetching your 100.x IP and Tailnet devices...",
            "Autorise ! Recuperation de votre IP 100.x et de vos appareils Tailnet...",
            "Autorizado! A obter o seu IP 100.x e dispositivos Tailnet...",
            "Autorizado! Obteniendo tu IP 100.x y dispositivos Tailnet..."));
        char ep_json[128];
        if (stun_ep[0]) snprintf(ep_json, sizeof(ep_json), "[\"%s\",\"%s:41641\"]", stun_ep, g_vita_ip);
        else snprintf(ep_json, sizeof(ep_json), "[\"%s:41641\"]", g_vita_ip);

        uint8_t disco_pub[32];
        wg_x25519_base(disco_pub, mach_priv);
        char disco_hex[65];
        ts_hex_encode(disco_hex, disco_pub, 32);

        char mreq[896];
        snprintf(mreq, sizeof(mreq),
            "{\"Version\":109,\"NodeKey\":\"nodekey:%s\",\"DiscoKey\":\"discokey:%s\",\"Stream\":false,\"OmitPeers\":false,\"Compress\":\"\",\"ReadOnly\":false,\"Endpoints\":%s,\"Hostinfo\":{\"Hostname\":\"psvita\",\"OS\":\"psvita\",\"OSVersion\":\"3.65\",\"NetInfo\":{\"PreferredDERP\":18,\"UDP\":true,\"DERPLatency\":{\"18-v4\":0.05}}}}",
            node_hex, disco_hex, ep_json);

        g_ts_max_wait_iters = 25;
        rl = ts_h2_post_json(nc, "unused", "/machine/map", mreq, resp_buf, 131072, &hst);
        int pcnt = (rl > 0 && hst == 200) ? parse_and_save_map_response(resp_buf, rl, mach_priv, node_priv) : -1;
        if (pcnt >= 0) {
            int pref_derp = 18;
            for (int i = 0; i < g_ts_peer_cnt; i++) {
                if (g_ts_peers[i].derp > 0) { pref_derp = g_ts_peers[i].derp; break; }
            }
            snprintf(mreq, sizeof(mreq),
                "{\"Version\":109,\"NodeKey\":\"nodekey:%s\",\"DiscoKey\":\"discokey:%s\",\"Stream\":true,\"KeepAlive\":true,\"OmitPeers\":true,\"Compress\":\"\",\"ReadOnly\":false,\"Endpoints\":%s,\"Hostinfo\":{\"Hostname\":\"psvita\",\"OS\":\"psvita\",\"OSVersion\":\"3.65\",\"NetInfo\":{\"PreferredDERP\":%d,\"UDP\":true,\"DERPLatency\":{\"%d-v4\":0.05}}}}",
                node_hex, disco_hex, ep_json, pref_derp, pref_derp);
            g_ts_max_wait_iters = 4;
            ts_h2_post_map_stream(nc, "unused", "/machine/map", mreq, resp_buf, 16384, &hst);
            g_ts_max_wait_iters = 25;

            g_ts_state = 3;
            g_err = false;
            snprintf(g_ts_msg, sizeof(g_ts_msg), tr4(
                "TAILSCALE ACTIVE: %s (%s) - %d device(s)!",
                "TAILSCALE ACTIF : %s (%s) - %d appareil(s) !",
                "TAILSCALE ATIVO: %s (%s) - %d dispositivo(s)!",
                "TAILSCALE ACTIVO: %s (%s) - %d dispositivo(s)!"),
                g_cfg.ts_user[0] ? g_cfg.ts_user : "psvita", g_cfg.ts_self_ip, pcnt);
            snprintf(g_status, sizeof(g_status), tr4(
                "PS Vita registered on Tailscale (%s)! 100%% standalone, no PC or phone!",
                "PS Vita enregistree sur Tailscale (%s) ! 100%% autonome, sans PC ni tel !",
                "PS Vita registada no Tailscale (%s)! 100%% autonoma, sem PC nem telemovel!",
                "PS Vita registrada en Tailscale (%s)! 100%% autonoma, sin PC ni movil!"), g_cfg.ts_self_ip);
        } else {
            g_ts_state = 4;
            char md[32];
            snprintf(md, sizeof(md), "HTTP %d", hst);
            vvpn_err_format(VF_ERR_VPN_TS_MAP, md, g_ts_msg, sizeof(g_ts_msg));
        }
    } else if (!g_ts_cancel) {
        g_ts_state = 4;
        vvpn_err_format(VF_ERR_VPN_TS_AUTH, NULL, g_ts_msg, sizeof(g_ts_msg));
    }

    free(resp_buf);
    free(nc);
    sceNetSocketClose(s);
    g_ts_sock = -1;
    g_ts_running = 0;
    return 0;
}

static void stop_ts_auth_thread(void) {
    g_ts_cancel = 1;
    int s = g_ts_sock;
    if (s >= 0) { sceNetSocketClose(s); g_ts_sock = -1; }
    if (g_ts_thid >= 0) {
        SceUInt tmo = 1200000;
        sceKernelWaitThreadEnd(g_ts_thid, NULL, &tmo);
        sceKernelDeleteThread(g_ts_thid);
        g_ts_thid = -1;
    }
    g_ts_running = 0;
    g_ts_cancel = 0;
}

static void start_ts_auth_thread(void) {
    stop_ts_auth_thread();
    g_ts_cancel = 0;
    g_ts_thid = sceKernelCreateThread("ts_auth", ts_auth_thread, 0x10000100, 0x40000, 0, 0, NULL);
    if (g_ts_thid >= 0) sceKernelStartThread(g_ts_thid, 0, NULL);
}

static int app_derp_rd(void *ctx, uint8_t *buf, size_t len) { return sceNetRecv(*(int *)ctx, buf, (unsigned int)len, 0); }
static int app_derp_wr(void *ctx, const uint8_t *buf, size_t len) { return sceNetSend(*(int *)ctx, buf, (unsigned int)len, 0); }

static void test_ts_peer_handshake(void) {
    if (g_ts_peer_cnt <= 0 || g_ts_peer_sel < 0 || g_ts_peer_sel >= g_ts_peer_cnt) return;
    UiTsPeer *pr = &g_ts_peers[g_ts_peer_sel];
    uint8_t mach_priv[32], node_priv[32], peer_pub[32];
    ts_load_or_create_keys(mach_priv, node_priv);
    if (ts_hex_decode(pr->pub_hex, peer_pub, 32) < 0) return;

    const char *eps[2] = { pr->ep1, pr->ep2 };
    int s = sceNetSocket("ts_wgt", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
    if (s < 0) return;
    int tmo = 700000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));

    WgSession wg;
    wg_session_init(&wg, node_priv, peer_pub, NULL);
    uint8_t r32[32], init148[148], resp[256];
    make_rand32(r32, 0xAABBCCDDu);
    uint64_t t0 = sceKernelGetProcessTimeWide();
    uint32_t lidx = ((uint32_t)r32[0] << 24) | ((uint32_t)r32[1] << 16) | ((uint32_t)r32[2] << 8) | r32[3];
    wg_build_initiation(&wg, init148, r32, lidx, get_unix_sec(), ((uint32_t)t0 & 0xFFFFFu) * 900u);

    int sent = 0;
    for (int i = 0; i < 2; i++) {
        if (!eps[i][0]) continue;
        char ipb[32];
        snprintf(ipb, sizeof(ipb), "%.31s", eps[i]);
        char *col = strchr(ipb, ':');
        if (!col) continue;
        *col = '\0';
        int pt = atoi(col + 1);
        SceNetSockaddrIn ep;
        memset(&ep, 0, sizeof(ep));
        ep.sin_len = sizeof(ep);
        ep.sin_family = SCE_NET_AF_INET;
        ep.sin_port = sceNetHtons((uint16_t)pt);
        if (sceNetInetPton(SCE_NET_AF_INET, ipb, &ep.sin_addr) == 1) {
            if (sceNetSendto(s, init148, 148, 0, (const SceNetSockaddr *)&ep, sizeof(ep)) == 148) sent++;
        }
    }
    SceNetSockaddrIn from;
    unsigned int flen = sizeof(from);
    int rr = (sent > 0) ? sceNetRecvfrom(s, resp, sizeof(resp), 0, (SceNetSockaddr *)&from, &flen) : -1;
    sceNetSocketClose(s);

    if (rr == 92 && wg_consume_response(&wg, resp) == 0) {
        uint64_t ms = (sceKernelGetProcessTimeWide() - t0) / 1000ULL;
        g_err = false;
        snprintf(g_status, sizeof(g_status), tr4(
            "DIRECT WIREGUARD OK -> %s (%s) in %llu ms! 100%% standalone!",
            "DIRECT WIREGUARD OK -> %s (%s) en %llu ms ! 100%% autonome !",
            "DIRECT WIREGUARD OK -> %s (%s) em %llu ms! 100%% autonomo!",
            "DIRECT WIREGUARD OK -> %s (%s) en %llu ms! 100%% autonomo!"), pr->name, pr->ts_ip, (unsigned long long)ms);
        return;
    }

    const char *dip = pr->derp_ip[0] ? pr->derp_ip : "176.58.90.147";
    const char *dhost = pr->derp_host[0] ? pr->derp_host : "derp18b.tailscale.com";
    int step_tcp = -99, step_derp = -99, step_rx = -99;
    int ds = sceNetSocket("ts_dt", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (ds >= 0) {
        int dtmo = 4000000;
        sceNetSetsockopt(ds, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &dtmo, sizeof(dtmo));
        sceNetSetsockopt(ds, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &dtmo, sizeof(dtmo));
        SceNetSockaddrIn dsa;
        memset(&dsa, 0, sizeof(dsa));
        dsa.sin_len = sizeof(dsa);
        dsa.sin_family = SCE_NET_AF_INET;
        dsa.sin_port = sceNetHtons(443);
        if (sceNetInetPton(SCE_NET_AF_INET, dip, &dsa.sin_addr) == 1) {
            step_tcp = sceNetConnect(ds, (const SceNetSockaddr *)&dsa, sizeof(dsa));
            if (step_tcp == 0) {
                TsDerpConn *dc = (TsDerpConn *)calloc(1, sizeof(TsDerpConn));
                if (dc) {
                    uint8_t r88[96];
                    make_rand32(r88, 0x112233u); make_rand32(r88 + 32, 0x445566u); make_rand32(r88 + 64, 0x778899u);
                    step_derp = ts_derp_connect(dc, app_derp_rd, app_derp_wr, &ds, dhost, node_priv, r88);
                    if (step_derp == 0) {
                        wg_session_init(&wg, node_priv, peer_pub, NULL);
                        make_rand32(r32, 0xCCDD0011u);
                        lidx = ((uint32_t)r32[0] << 24) | ((uint32_t)r32[1] << 16) | ((uint32_t)r32[2] << 8) | r32[3];
                        wg_build_initiation(&wg, init148, r32, lidx, get_unix_sec(), ((uint32_t)sceKernelGetProcessTimeWide() & 0xFFFFFu) * 900u);
                        if (ts_derp_send_packet(dc, peer_pub, init148, 148) == 0) {
                            uint8_t spub[32];
                            for (int k = 0; k < 6; k++) {
                                step_rx = ts_derp_recv_packet(dc, spub, resp, sizeof(resp));
                                if (step_rx == 92 && wg_consume_response(&wg, resp) == 0) {
                                    uint64_t ms = (sceKernelGetProcessTimeWide() - t0) / 1000ULL;
                                    free(dc); sceNetSocketClose(ds);
                                    g_err = false;
                                    snprintf(g_status, sizeof(g_status), tr4(
                                        "WIREGUARD OVER DERP OK (%s) -> %s (%s) in %llu ms!",
                                        "WIREGUARD OVER DERP OK (%s) -> %s (%s) en %llu ms !",
                                        "WIREGUARD OVER DERP OK (%s) -> %s (%s) em %llu ms!",
                                        "WIREGUARD OVER DERP OK (%s) -> %s (%s) en %llu ms!"), dhost, pr->name, pr->ts_ip, (unsigned long long)ms);
                                    return;
                                }
                                if (step_rx < 0) break;
                            }
                        }
                    }
                    free(dc);
                }
            }
        }
        sceNetSocketClose(ds);
    }

    g_err = true;
    char det[96];
    snprintf(det, sizeof(det), "%s tcp=%d derp=%d rx=%d", dip, step_tcp, step_derp, step_rx);
    vvpn_err_format(VF_ERR_VPN_TS_PEER_UDP, det, g_status, sizeof(g_status));
}

static void test_standalone_wireguard(void) {
    uint8_t priv[32], pub[32], psk[32];
    if (wg_b64_decode(g_cfg.wg_privkey, priv, 32) != 32 || wg_b64_decode(g_cfg.wg_pubkey, pub, 32) != 32) {
        g_err = true;
        vvpn_err_format(VF_ERR_VPN_WG_CONF, NULL, g_status, sizeof(g_status));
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
        vvpn_err_format(VF_ERR_INVALID_URL, g_cfg.pv_ip, g_status, sizeof(g_status));
        return;
    }

    int s = sceNetSocket("wg_tst", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
    if (s < 0) { g_err = true; vvpn_err_format(VF_ERR_SOCKET_CREATE, NULL, g_status, sizeof(g_status)); return; }
    int tmo = 2500000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));

    WgSession wg;
    wg_session_init(&wg, priv, pub, has_psk ? psk : NULL);
    uint8_t r32[32], init148[148], resp[256];
    uint64_t t0 = sceKernelGetProcessTimeWide();
    make_rand32(r32, 0xA511E9B3u);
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
        snprintf(g_wg_info, sizeof(g_wg_info), tr4(
            "WIREGUARD HANDSHAKE OK (%llu ms) -> %s:%d (100%% standalone!)",
            "HANDSHAKE WIREGUARD OK (%llu ms) -> %s:%d (100%% autonome !)",
            "HANDSHAKE WIREGUARD OK (%llu ms) -> %s:%d (100%% autonomo!)",
            "HANDSHAKE WIREGUARD OK (%llu ms) -> %s:%d (100%% autonomo!)"), (unsigned long long)ms, g_cfg.pv_ip, g_cfg.pv_port);
        snprintf(g_status, sizeof(g_status), tr4(
            "ProtonVPN / WireGuard connected directly without PC or phone (%llu ms)!",
            "ProtonVPN / WireGuard connecte directement sans PC ni tel (%llu ms) !",
            "ProtonVPN / WireGuard ligado diretamente sem PC nem telemovel (%llu ms)!",
            "ProtonVPN / WireGuard conectado directo sin PC ni movil (%llu ms)!"), (unsigned long long)ms);
    } else {
        g_err = true;
        char det[64];
        snprintf(det, sizeof(det), "%s:%d", g_cfg.pv_ip, g_cfg.pv_port);
        vvpn_err_format(VF_ERR_VPN_WG_HANDSHAKE, det, g_wg_info, sizeof(g_wg_info));
        vvpn_err_format(VF_ERR_VPN_WG_HANDSHAKE, det, g_status, sizeof(g_status));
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
            snprintf(g_wg_info, sizeof(g_wg_info), tr4(
                "WireGuard imported: %s:%d (tunnel %s) - Press SQUARE to test!",
                "WireGuard importe : %s:%d (tunnel %s) - CARRE pour tester !",
                "WireGuard importado: %s:%d (tunel %s) - QUADRADO para testar!",
                "WireGuard importado: %s:%d (tunel %s) - CUADRADO para probar!"), g_cfg.pv_ip, g_cfg.pv_port, g_cfg.wg_address);
            snprintf(g_status, sizeof(g_status), "%s", tr4(
                "ProtonVPN/WireGuard config received! Your PS Vita is now 100% standalone!",
                "Config ProtonVPN/WireGuard recue ! Votre Vita est maintenant 100% autonome !",
                "Config ProtonVPN/WireGuard recebida! A PS Vita e agora 100% autonoma!",
                "Config ProtonVPN/WireGuard recibida! Tu PS Vita es ahora 100% autonoma!"));
            snprintf(msg_banner, sizeof(msg_banner), tr4(
                "WireGuard config installed (%s:%d)! You can close your phone now.",
                "Config WireGuard installee (%s:%d) ! Vous pouvez fermer votre telephone.",
                "Config WireGuard instalada (%s:%d)! Ja pode fechar o telemovel.",
                "Config WireGuard instalada (%s:%d)! Ya puedes cerrar el movil."), g_cfg.pv_ip, g_cfg.pv_port);
        } else {
            snprintf(msg_banner, sizeof(msg_banner), "%s", tr4(
                "Error: text must contain PrivateKey, PublicKey and Endpoint.",
                "Erreur: le texte doit contenir PrivateKey, PublicKey et Endpoint.",
                "Erro: o texto deve conter PrivateKey, PublicKey e Endpoint.",
                "Error: el texto debe contener PrivateKey, PublicKey y Endpoint."));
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
        snprintf(msg_banner, sizeof(msg_banner), "%s", tr4(
            "Settings saved on PS Vita!",
            "Reglages sauvegardes sur la PS Vita !",
            "Definicoes guardadas na PS Vita!",
            "Ajustes guardados en PS Vita!"));
    }

    char html[4096];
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
        "<div class='card'><h2>%s</h2>"
        "%s%s%s"
        "<p style='font-size:13px;color:#b8d4f4'>%s</p>"
        "<a class='btn b1' href='https://account.protonvpn.com/downloads' target='_blank'>%s</a>"
        "<form method='POST' action='/importwg'>"
        "<label>%s</label>"
        "<textarea name='conf' placeholder='[Interface]\nPrivateKey = ...\nAddress = 10.2.0.2/32\n\n[Peer]\nPublicKey = ...\nEndpoint = 185.x.x.x:51820'></textarea>"
        "<button class='btn b2' type='submit'>%s</button>"
        "</form></div>"
        "<div class='card'><h2>%s</h2><form method='GET' action='/save'>"
        "<label>%s</label><select name='en'><option value='1'%s>ON</option><option value='0'%s>OFF</option></select>"
        "<label>%s</label><select name='prov'>"
        "<option value='0'%s>%s</option>"
        "<option value='1'%s>%s</option>"
        "<option value='2'%s>Custom SOCKS5</option><option value='3'%s>Custom HTTP</option></select>"
        "<label>%s</label><input name='ip' value='%s'>"
        "<label>%s</label><input name='port' value='%d'>"
        "<label>%s</label><select name='lan'><option value='1'%s>%s</option><option value='0'%s>%s</option></select>"
        "<button class='btn b3' type='submit'>%s</button></form></div></body></html>",
        tr4("VitaVPN - Standalone ProtonVPN / WireGuard", "VitaVPN - ProtonVPN / WireGuard Autonome", "VitaVPN - ProtonVPN / WireGuard Autonomo", "VitaVPN - ProtonVPN / WireGuard Autonomo"),
        msg_banner[0] ? "<div class='ok'>" : "", msg_banner, msg_banner[0] ? "</div>" : "",
        tr4("Once your WireGuard config is pasted below, your PS Vita connects <b>directly on its own</b> (no PC or phone required)!",
            "Une fois la config WireGuard collee ci-dessous, votre PS Vita se connecte <b>directement toute seule</b> (sans PC ni telephone) !",
            "Apos colar a config WireGuard abaixo, a PS Vita liga-se <b>diretamente sozinha</b> (sem PC nem telemovel)!",
            "Al pegar tu config WireGuard abajo, tu PS Vita se conecta <b>directamente sola</b> (sin PC ni movil)!"),
        tr4("1. Download a WireGuard .conf from ProtonVPN", "1. Telecharger un .conf WireGuard sur ProtonVPN", "1. Transferir .conf WireGuard do ProtonVPN", "1. Descargar .conf WireGuard de ProtonVPN"),
        tr4("2. Paste your ProtonVPN / WireGuard .conf content:", "2. Collez le contenu du fichier .conf ProtonVPN / WireGuard :", "2. Cole o conteudo do ficheiro .conf ProtonVPN / WireGuard:", "2. Pega el contenido del archivo .conf ProtonVPN / WireGuard:"),
        tr4("3. Install on PS Vita (100% Standalone)", "3. Installer sur la PS Vita (100% Autonome)", "3. Instalar na PS Vita (100% Autonomo)", "3. Instalar en PS Vita (100% Autonomo)"),
        tr4("Quick Settings", "Reglages Rapides", "Definicoes Rapidas", "Ajustes Rapidos"),
        tr4("Enable VPN", "Activer le VPN", "Ativar VPN", "Activar VPN"),
        g_cfg.enabled ? " selected" : "", !g_cfg.enabled ? " selected" : "",
        tr4("Active VPN", "VPN Actif", "VPN Ativa", "VPN Activa"),
        g_cfg.provider == 0 ? " selected" : "",
        tr4("ProtonVPN / WireGuard (Standalone)", "ProtonVPN / WireGuard (Autonome)", "ProtonVPN / WireGuard (Autonomo)", "ProtonVPN / WireGuard (Autonomo)"),
        g_cfg.provider == 1 ? " selected" : "",
        tr4("Tailscale (Standalone)", "Tailscale (Autonome)", "Tailscale (Autonomo)", "Tailscale (Autonomo)"),
        g_cfg.provider == 2 ? " selected" : "", g_cfg.provider == 3 ? " selected" : "",
        tr4("Server IP / Endpoint", "IP Serveur / Endpoint", "IP Servidor / Endpoint", "IP Servidor / Endpoint"),
        g_cfg.provider == 0 ? g_cfg.pv_ip : (g_cfg.provider == 1 ? g_cfg.ts_ip : g_cfg.custom_ip),
        tr4("Port", "Port", "Porta", "Puerto"),
        g_cfg.provider == 0 ? g_cfg.pv_port : (g_cfg.provider == 1 ? g_cfg.ts_port : g_cfg.custom_port),
        tr4("Bypass Local Network (LAN)", "Ignorer reseau local (LAN)", "Ignorar rede local (LAN)", "Omitir red local (LAN)"),
        g_cfg.bypass_lan ? " selected" : "", tr4("Yes", "Oui", "Sim", "Si"),
        !g_cfg.bypass_lan ? " selected" : "", tr4("No", "Non", "Nao", "No"),
        tr4("Save", "Enregistrer", "Guardar", "Guardar"));

    char hdr[256];
    int hdl = snprintf(hdr, sizeof(hdr),
        "HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", hl);
    sceNetSend(c, hdr, (unsigned)hdl, 0);
    sceNetSend(c, html, (unsigned)hl, 0);
    sceNetSocketClose(c);
}

static bool install_plugins_core(void) {
    sceIoMkdir("ur0:tai", 0777);
    if (!copy_file_bin(PLUGIN_SRC, PLUGIN_DST) || !copy_file_bin(SET_PLUGIN_SRC, SET_PLUGIN_DST)) {
        g_err = true;
        vvpn_err_format(VF_ERR_SYS_TAI_COPY, "HENkaku Unsafe Homebrew", g_status, sizeof(g_status));
        return false;
    }
    if (file_exists(TAI_CFG) && !file_exists(TAI_BAK)) copy_file_bin(TAI_CFG, TAI_BAK);
    char *txt = read_text_file(TAI_CFG);
    char *out = (char *)calloc(1, (txt ? strlen(txt) : 0) + 512);
    if (!out) { free(txt); return false; }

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
    refresh_installed();
    return (ok && g_installed);
}

static void install_with_choice(int provider, int next_screen) {
    if (!install_plugins_core()) return;
    g_cfg.provider = provider;
    if (provider == 1) g_cfg.ts_use_proxy = 0;
    cfg_save();
    g_err = false;
    g_screen = next_screen;
    if (next_screen == 1) {
        start_web_portal();
        snprintf(g_status, sizeof(g_status), "%s", tr4(
            "VitaVPN installed! Scan the QR Code once with your phone to paste your .conf.",
            "VitaVPN installe ! Scannez le QR Code 1 fois avec votre tel pour coller votre .conf.",
            "VitaVPN instalado! Leia o QR Code 1 vez com o telemovel para colar o seu .conf.",
            "VitaVPN instalado! Escanea el QR 1 vez con tu movil para pegar tu .conf."));
    } else if (next_screen == 2) {
        start_ts_auth_thread();
        snprintf(g_status, sizeof(g_status), "%s", tr4(
            "VitaVPN installed! Direct PS Vita -> Tailscale sign-in (Google/GitHub/Apple)...",
            "VitaVPN installe ! Connexion directe PS Vita -> Tailscale (Google/GitHub/Apple)...",
            "VitaVPN instalado! Ligacao direta PS Vita -> Tailscale (Google/GitHub/Apple)...",
            "VitaVPN instalado! Conexion directa PS Vita -> Tailscale (Google/GitHub/Apple)..."));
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
    snprintf(g_status, sizeof(g_status), "%s", tr4(
        "VitaVPN uninstalled from ur0:tai/. Press START to reboot.",
        "VitaVPN desinstalle de ur0:tai/. Appuyez sur START pour redemarrer.",
        "VitaVPN desinstalado de ur0:tai/. Prima START para reiniciar.",
        "VitaVPN desinstalado de ur0:tai/. Pulsa START para reiniciar."));
}

static void draw_qr_card_buf(const uint8_t *qbuf, bool ready, float x, float y, float box_sz) {
    vita2d_draw_rectangle(x, y, box_sz, box_sz, RGBA8(255, 255, 255, 255));
    if (!ready) return;
    int sz = qrcodegen_getSize(qbuf);
    float pad = 14.0f;
    float cell = (box_sz - pad * 2.0f) / (float)sz;
    if (cell < 2.0f) cell = 2.0f;
    float ox = x + (box_sz - cell * (float)sz) * 0.5f;
    float oy = y + (box_sz - cell * (float)sz) * 0.5f;
    for (int r = 0; r < sz; r++) {
        for (int c = 0; c < sz; c++) {
            if (qrcodegen_getModule(qbuf, c, r)) {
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
    int sys_lang = 1;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys_lang) >= 0) {
        vvpn_i18n_set_lang(vvpn_i18n_from_vita_syslang(sys_lang));
    }
    init_default_ui_strings();

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    g_net_mem = malloc(1024 * 1024);
    if (g_net_mem) {
        SceNetInitParam np = { g_net_mem, 1024 * 1024, 0 };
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
        if (strstr(act, "ts_oauth") != NULL) {
            g_screen = 2;
            start_ts_auth_thread();
        } else {
            g_screen = 1;
            start_web_portal();
        }
        free(act);
    }

    int sel = 0;
    const int kRows = 5;
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    float t = 0.0f;
    bool running = true;

    while (running) {
        t += 0.016f;
        if (g_screen == 1) poll_web_portal();

        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        if (pressed & SCE_CTRL_SELECT) {
            vvpn_i18n_next_lang();
            init_default_ui_strings();
        }

        if (g_screen == 0) {
            if (pressed & SCE_CTRL_UP)   sel = (sel + kRows - 1) % kRows;
            if (pressed & SCE_CTRL_DOWN) sel = (sel + 1) % kRows;
            if (pressed & SCE_CTRL_CROSS) {
                if (sel == 0) install_with_choice(1, 2);
                else if (sel == 1) install_with_choice(0, 1);
                else if (sel == 2) install_with_choice(1, 2);
                else if (sel == 3) { g_screen = 1; start_web_portal(); }
                else if (sel == 4) uninstall_all();
            }
            if (pressed & SCE_CTRL_CIRCLE) running = false;
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
        } else if (g_screen == 1) {
            if (pressed & SCE_CTRL_SQUARE) test_standalone_wireguard();
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
            if (pressed & SCE_CTRL_CIRCLE) g_screen = 0;
        } else {
            if (g_ts_peer_cnt > 0) {
                if (pressed & SCE_CTRL_UP)   g_ts_peer_sel = (g_ts_peer_sel + g_ts_peer_cnt - 1) % g_ts_peer_cnt;
                if (pressed & SCE_CTRL_DOWN) g_ts_peer_sel = (g_ts_peer_sel + 1) % g_ts_peer_cnt;
            }
            if (pressed & SCE_CTRL_TRIANGLE) start_ts_auth_thread();
            if ((pad.buttons & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) == (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER) &&
                (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER))) {
                stop_ts_auth_thread();
                sceIoRemove(VPN_TS_KEYS_PATH);
                sceIoRemove(VPN_TS_PEERS_PATH);
                g_ts_peer_cnt = 0;
                g_cfg.ts_user[0] = '\0';
                g_cfg.ts_self_ip[0] = '\0';
                cfg_save();
                start_ts_auth_thread();
            }
            if (pressed & SCE_CTRL_SQUARE) test_ts_peer_handshake();
            if (pressed & SCE_CTRL_START) scePowerRequestColdReset();
            if (pressed & SCE_CTRL_CIRCLE) { stop_ts_auth_thread(); g_screen = 0; }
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
            const char *hdr_t = (g_screen == 2)
                ? vvpn_tr(VVPN_STR_HDR_TS_OAUTH)
                : ((g_screen == 1) ? vvpn_tr(VVPN_STR_HDR_WG_QR) : vvpn_tr(VVPN_STR_APP_TITLE));
            vita2d_font_draw_text(fnt_bold, 32, 40, RGBA8(245, 250, 255, 255), 24, hdr_t);
        }
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 32, 60, RGBA8(165, 205, 245, 235), 14, vvpn_tr(VVPN_STR_APP_SUBTITLE));
            vita2d_font_draw_text(fnt_bold, 725, 44,
                g_installed ? RGBA8(120, 245, 165, 255) : RGBA8(255, 205, 120, 255), 16,
                g_installed ? vvpn_tr(VVPN_STR_STATUS_INSTALLED) : vvpn_tr(VVPN_STR_STATUS_NOT_INSTALLED));
        }

        if (g_screen == 0) {
            const char *titles[5] = {
                vvpn_tr(VVPN_STR_OPT_TAILSCALE_TITLE),
                vvpn_tr(VVPN_STR_OPT_PROTON_TITLE),
                vvpn_tr(VVPN_STR_OPT_BOTH_TITLE),
                vvpn_tr(VVPN_STR_OPT_QR_TITLE),
                vvpn_tr(VVPN_STR_OPT_UNINSTALL_TITLE)
            };
            const char *descs[5] = {
                vvpn_tr(VVPN_STR_OPT_TAILSCALE_DESC),
                vvpn_tr(VVPN_STR_OPT_PROTON_DESC),
                vvpn_tr(VVPN_STR_OPT_BOTH_DESC),
                vvpn_tr(VVPN_STR_OPT_QR_DESC),
                vvpn_tr(VVPN_STR_OPT_UNINSTALL_DESC)
            };
            if (fnt_bold) vita2d_font_draw_text(fnt_bold, 34, 108, RGBA8(150, 215, 255, 255), 19, vvpn_tr(VVPN_STR_ASK_CHOOSE_VPN));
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
            draw_qr_card_buf(g_qr_buf, g_qr_ready, 42.0f, 102.0f, 292.0f);
            vita2d_draw_rectangle(356, 102, 562, 292, RGBA8(14, 26, 54, 225));
            vita2d_draw_rectangle(356, 102, 562, 4, g_cfg.enabled ? RGBA8(80, 240, 160, 240) : RGBA8(100, 175, 255, 225));
            if (fnt_bold) {
                vita2d_font_draw_text(fnt_bold, 378, 138, RGBA8(120, 245, 175, 255), 20, vvpn_tr(VVPN_STR_WG_SETUP_TITLE));
                vita2d_font_draw_text(fnt_bold, 378, 170, RGBA8(155, 220, 255, 255), 17, g_qr_url);
            }
            if (fnt_reg) {
                vita2d_font_draw_text(fnt_reg, 378, 206, RGBA8(225, 238, 255, 245), 15, vvpn_tr(VVPN_STR_WG_STEP1));
                vita2d_font_draw_text(fnt_reg, 378, 232, RGBA8(225, 238, 255, 245), 15, vvpn_tr(VVPN_STR_WG_STEP2));
                vita2d_font_draw_text(fnt_reg, 378, 258, RGBA8(225, 238, 255, 245), 15, vvpn_tr(VVPN_STR_WG_STEP3));
                vita2d_draw_rectangle(378, 276, 518, 58, RGBA8(8, 16, 34, 230));
                vita2d_font_draw_text(fnt_bold, 392, 299, RGBA8(140, 240, 185, 255), 14, g_wg_info);
                vita2d_font_draw_textf(fnt_reg, 392, 323, RGBA8(185, 215, 248, 240), 13,
                    "VPN: %s (%s) | Imports: %d | %s",
                    g_cfg.provider == 0 ? "ProtonVPN/WireGuard" : (g_cfg.provider == 1 ? "Tailscale" : "Custom"),
                    g_cfg.enabled ? "ON" : "OFF", g_phone_saves, vvpn_tr(VVPN_STR_LANG_NAME));
                vita2d_font_draw_text(fnt_bold, 378, 368, RGBA8(150, 215, 255, 255), 15, vvpn_tr(VVPN_STR_START_REBOOT_HINT));
            }
        } else {
            if (g_ts_state == 2 && g_ts_qr_ready) {
                draw_qr_card_buf(g_ts_qr_buf, true, 42.0f, 100.0f, 296.0f);
                vita2d_draw_rectangle(358, 100, 560, 296, RGBA8(14, 26, 54, 225));
                vita2d_draw_rectangle(358, 100, 560, 4, RGBA8(110, 215, 255, 240));
                if (fnt_bold) {
                    vita2d_font_draw_text(fnt_bold, 380, 136, RGBA8(120, 245, 175, 255), 20, vvpn_tr(VVPN_STR_TS_QR_TITLE));
                    vita2d_font_draw_text(fnt_bold, 380, 168, RGBA8(155, 220, 255, 255), 15, g_ts_auth_url);
                }
                if (fnt_reg) {
                    vita2d_font_draw_text(fnt_reg, 380, 206, RGBA8(225, 238, 255, 245), 15, vvpn_tr(VVPN_STR_TS_STEP1));
                    vita2d_font_draw_text(fnt_reg, 380, 234, RGBA8(225, 238, 255, 245), 15, vvpn_tr(VVPN_STR_TS_STEP2));
                    vita2d_font_draw_text(fnt_reg, 380, 262, RGBA8(225, 238, 255, 245), 15, vvpn_tr(VVPN_STR_TS_STEP3));
                    vita2d_font_draw_text(fnt_reg, 380, 298, RGBA8(150, 235, 190, 245), 14, vvpn_tr(VVPN_STR_TS_WAIT_FOLLOWUP));
                    vita2d_font_draw_text(fnt_reg, 380, 336, RGBA8(185, 215, 248, 230), 14, vvpn_tr(VVPN_STR_TS_NO_PHONE_AFTER));
                }
            } else {
                vita2d_draw_rectangle(32, 96, SCREEN_W - 64, 344, RGBA8(14, 26, 54, 225));
                vita2d_draw_rectangle(32, 96, SCREEN_W - 64, 4, g_ts_state == 3 ? RGBA8(80, 240, 160, 240) : RGBA8(110, 190, 255, 230));
                if (fnt_bold) {
                    vita2d_font_draw_text(fnt_bold, 52, 132,
                        g_ts_state == 3 ? RGBA8(120, 245, 175, 255) : RGBA8(155, 215, 255, 255), 19, g_ts_msg);
                }
                if (fnt_reg && g_ts_peer_cnt > 0) {
                    vita2d_font_draw_text(fnt_reg, 52, 160, RGBA8(190, 220, 250, 240), 14, vvpn_tr(VVPN_STR_TS_PEERS_HINT));
                    int max_show = (g_ts_peer_cnt > 7) ? 7 : g_ts_peer_cnt;
                    int start_i = (g_ts_peer_sel >= max_show) ? (g_ts_peer_sel - max_show + 1) : 0;
                    for (int k = 0; k < max_show && (start_i + k) < g_ts_peer_cnt; k++) {
                        int idx = start_i + k;
                        int ry = 176 + k * 34;
                        bool actp = (idx == g_ts_peer_sel);
                        vita2d_draw_rectangle(48, (float)ry, SCREEN_W - 96, 30,
                            actp ? RGBA8(52, 120, 215, 175) : RGBA8(10, 18, 38, 210));
                        UiTsPeer *pr = &g_ts_peers[idx];
                        vita2d_font_draw_textf(fnt_bold, 62, ry + 21, RGBA8(245, 250, 255, 255), 15,
                            "%s%s  (%s)", pr->name, pr->is_exit ? " [EXIT]" : "", pr->ts_ip);
                        vita2d_font_draw_textf(fnt_reg, 470, ry + 21, RGBA8(170, 225, 200, 240), 13,
                            "EP: %s %s", pr->ep1[0] ? pr->ep1 : "DERP", pr->ep2[0] ? pr->ep2 : "");
                    }
                } else if (fnt_reg) {
                    vita2d_font_draw_text(fnt_reg, 52, 176, RGBA8(210, 228, 250, 235), 15,
                        g_ts_state == 1 ? vvpn_tr(VVPN_STR_TS_CONNECTING) : vvpn_tr(VVPN_STR_TS_PRESS_TRIANGLE));
                }
            }
        }

        vita2d_draw_rectangle(32, 456, SCREEN_W - 64, 40, RGBA8(12, 22, 42, 235));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 46, 481, g_err ? RGBA8(255, 130, 130, 255) : RGBA8(145, 240, 185, 255), 15, g_status);
        }

        vita2d_draw_rectangle(0, SCREEN_H - 36, SCREEN_W, 36, RGBA8(0, 0, 0, 195));
        if (fnt_reg) {
            const char *ftr = (g_screen == 2)
                ? vvpn_tr(VVPN_STR_FOOTER_TS)
                : ((g_screen == 1) ? vvpn_tr(VVPN_STR_FOOTER_WG) : vvpn_tr(VVPN_STR_FOOTER_MAIN));
            vita2d_font_draw_text(fnt_reg, 32, SCREEN_H - 12, RGBA8(225, 238, 255, 245), 14, ftr);
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    stop_ts_auth_thread();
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
