#include <curl/curl.h>
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/dirent.h>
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

#include "cJSON.h"

unsigned int _newlib_heap_size_user = 64 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1 * 1024 * 1024;

#define SCREEN_W 960
#define SCREEN_H 544
#define NET_MEM_SZ (1 * 1024 * 1024)
#define MAX_DEVICES 64
#define MAX_DERPS 40
#define MAX_HTTP_BUF (1 * 1024 * 1024)

#define TS_DIR "ux0:data/VitaScale"
#define TS_CFG_PATH "ux0:data/VitaScale/config.ini"
#define VPN_DIR "ux0:data/VitaVPN"
#define VPN_CFG_PATH "ux0:data/VitaVPN/config.ini"
#define VPN_LOG_PATH "ux0:data/VitaVPN/last_tunnel.txt"
#define VFIN_CFG_PATH "ux0:data/VitaFin/config.json"
#define PLUGIN_SRC "app0:/plugin/vitavpn.suprx"
#define PLUGIN_DST "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC "app0:/plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG "ur0:tai/config.txt"
#define TAI_BAK "ur0:tai/config.txt.bak"

typedef struct {
    int enabled;
    char api_key[128];
    char tailnet[96];
    char gateway_ip[48];
    int gateway_port;
    int api_port;
    char proxy_user[64];
    char proxy_pass[64];
    int bypass_lan;
} TailscaleCfg;

typedef struct {
    char name[64];
    char hostname[64];
    char ip[32];
    char os[24];
    int is_exit_node;
    int online;
} TsDevice;

typedef struct {
    int id;
    char code[16];
    char name[48];
    char host[64];
    char ipv4[32];
    int latency_ms;
} TsDerp;

typedef struct {
    uint8_t *data;
    size_t size;
    size_t cap;
} MemBuf;

static vita2d_font *g_f_reg = NULL;
static vita2d_font *g_f_bold = NULL;
static void *g_net_mem = NULL;
static TailscaleCfg g_cfg;
static TsDevice g_devs[MAX_DEVICES];
static int g_dev_count = 0;
static TsDerp g_derps[MAX_DERPS];
static int g_derp_count = 0;

static bool g_plugin_installed = false;
static bool g_tai_registered = false;
static char g_status[256] = "Run start_tailscale_bridge.ps1 on PC then press Auto-Discover!";
static uint32_t g_status_col = 0xFFE8F2FF;
static char g_pub_ip[128] = "Not checked";
static char g_last_tun[128] = "";

static int g_tab = 0;
static int g_adv_page = 0;
static int g_sel_dash = 0;
static int g_sel_dev = 0;
static int g_scroll_dev = 0;
static int g_sel_derp = 0;
static int g_scroll_derp = 0;

static void set_status(uint32_t col, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_status, sizeof(g_status), fmt, ap);
    va_end(ap);
    g_status_col = col;
}

static bool file_exists(const char *p) {
    SceIoStat st;
    return sceIoGetstat(p, &st) >= 0;
}

static char *read_text_file(const char *p, size_t *out_len) {
    SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
    if (fd < 0) return NULL;
    SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (sz <= 0 || sz > 262144) { sceIoClose(fd); return NULL; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { sceIoClose(fd); return NULL; }
    SceSSize rd = sceIoRead(fd, buf, (SceSize)sz);
    sceIoClose(fd);
    if (rd < 0) { free(buf); return NULL; }
    buf[rd] = '\0';
    if (out_len) *out_len = (size_t)rd;
    return buf;
}

static bool write_text_file(const char *p, const char *txt) {
    SceUID fd = sceIoOpen(p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return false;
    size_t n = strlen(txt);
    SceSSize wr = sceIoWrite(fd, txt, (SceSize)n);
    sceIoClose(fd);
    return (wr == (SceSSize)n);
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

static void refresh_plugin_status(void) {
    g_plugin_installed = file_exists(PLUGIN_DST) && file_exists(SET_PLUGIN_DST);
    g_tai_registered = false;
    char *txt = read_text_file(TAI_CFG, NULL);
    if (txt) {
        if (strstr(txt, "vitavpn.suprx") != NULL && strstr(txt, "vitavpn_settings.suprx") != NULL) g_tai_registered = true;
        free(txt);
    }
    char *log = read_text_file(VPN_LOG_PATH, NULL);
    if (log) {
        char *nl = strpbrk(log, "\r\n");
        if (nl) *nl = '\0';
        snprintf(g_last_tun, sizeof(g_last_tun), "%.127s", log);
        free(log);
    } else {
        g_last_tun[0] = '\0';
    }
}

static void sync_vitavpn_ini(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    char pv_ip[48] = "192.168.1.100", pv_port[12] = "8888", c_ip[48] = "192.168.1.100", c_port[12] = "1080";
    int pv_mode = 1;
    char *old = read_text_file(VPN_CFG_PATH, NULL);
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
            if (strcmp(line, "pv_ip") == 0) snprintf(pv_ip, sizeof(pv_ip), "%.47s", eq + 1);
            else if (strcmp(line, "pv_port") == 0) snprintf(pv_port, sizeof(pv_port), "%.11s", eq + 1);
            else if (strcmp(line, "pv_mode") == 0) pv_mode = atoi(eq + 1);
            else if (strcmp(line, "custom_ip") == 0) snprintf(c_ip, sizeof(c_ip), "%.47s", eq + 1);
            else if (strcmp(line, "custom_port") == 0) snprintf(c_port, sizeof(c_port), "%.11s", eq + 1);
        }
        free(old);
    }
    char out[1024];
    snprintf(out, sizeof(out),
        "enabled=%d\nprovider=0\nmode=0\nbypass_lan=%d\nscope_vfin_only=0\n"
        "server_ip=%s\nserver_port=%d\nts_ip=%s\nts_port=%d\n"
        "pv_ip=%s\npv_port=%s\npv_mode=%d\ncustom_ip=%s\ncustom_port=%s\n"
        "username=%s\npassword=%s\nprofile_name=Tailscale\n",
        g_cfg.enabled, g_cfg.bypass_lan,
        g_cfg.gateway_ip, g_cfg.gateway_port, g_cfg.gateway_ip, g_cfg.gateway_port,
        pv_ip, pv_port, pv_mode, c_ip, c_port,
        g_cfg.proxy_user, g_cfg.proxy_pass);
    write_text_file(VPN_CFG_PATH, out);
}

static void cfg_defaults(void) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    snprintf(g_cfg.tailnet, sizeof(g_cfg.tailnet), "-");
    snprintf(g_cfg.gateway_ip, sizeof(g_cfg.gateway_ip), "192.168.1.100");
    g_cfg.gateway_port = 1055;
    g_cfg.api_port = 10551;
    g_cfg.bypass_lan = 1;
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(TS_DIR, 0777);
    char out[768];
    snprintf(out, sizeof(out),
        "enabled=%d\napi_key=%s\ntailnet=%s\ngateway_ip=%s\n"
        "gateway_port=%d\napi_port=%d\nproxy_user=%s\nproxy_pass=%s\nbypass_lan=%d\n",
        g_cfg.enabled, g_cfg.api_key, g_cfg.tailnet, g_cfg.gateway_ip,
        g_cfg.gateway_port, g_cfg.api_port, g_cfg.proxy_user, g_cfg.proxy_pass, g_cfg.bypass_lan);
    write_text_file(TS_CFG_PATH, out);
    sync_vitavpn_ini();
}

static void cfg_load(void) {
    cfg_defaults();
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(TS_DIR, 0777);
    char *txt = read_text_file(TS_CFG_PATH, NULL);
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
        else if (strcmp(k, "api_key") == 0) snprintf(g_cfg.api_key, sizeof(g_cfg.api_key), "%.127s", v);
        else if (strcmp(k, "tailnet") == 0) snprintf(g_cfg.tailnet, sizeof(g_cfg.tailnet), "%.95s", v);
        else if (strcmp(k, "gateway_ip") == 0) snprintf(g_cfg.gateway_ip, sizeof(g_cfg.gateway_ip), "%.47s", v);
        else if (strcmp(k, "gateway_port") == 0) g_cfg.gateway_port = atoi(v);
        else if (strcmp(k, "api_port") == 0) g_cfg.api_port = atoi(v);
        else if (strcmp(k, "proxy_user") == 0) snprintf(g_cfg.proxy_user, sizeof(g_cfg.proxy_user), "%.63s", v);
        else if (strcmp(k, "proxy_pass") == 0) snprintf(g_cfg.proxy_pass, sizeof(g_cfg.proxy_pass), "%.63s", v);
        else if (strcmp(k, "bypass_lan") == 0) g_cfg.bypass_lan = atoi(v);
    }
    free(txt);
    if (!g_cfg.tailnet[0]) snprintf(g_cfg.tailnet, sizeof(g_cfg.tailnet), "-");
    if (g_cfg.gateway_port <= 0) g_cfg.gateway_port = 1055;
    if (g_cfg.api_port <= 0) g_cfg.api_port = 10551;
}

static bool install_tai_plugin(void) {
    sceIoMkdir("ur0:tai", 0777);
    if (!copy_file_bin(PLUGIN_SRC, PLUGIN_DST)) {
        set_status(0xFF6070FF, "Error: failed to copy vitavpn.suprx to ur0:tai/");
        return false;
    }
    copy_file_bin(SET_PLUGIN_SRC, SET_PLUGIN_DST);
    char *cfg = read_text_file(TAI_CFG, NULL);
    if (cfg && !file_exists(TAI_BAK)) write_text_file(TAI_BAK, cfg);
    size_t old_len = cfg ? strlen(cfg) : 0;
    char *ncfg = (char *)calloc(1, old_len + 512);
    if (!ncfg) { free(cfg); return false; }
    bool ins_all = false, ins_set = false;
    if (cfg) {
        char *p = cfg;
        while (*p) {
            char *line = p;
            while (*p && *p != '\n') p++;
            bool had_nl = (*p == '\n');
            if (had_nl) *p++ = '\0';
            if (strstr(line, "vitavpn.suprx") != NULL || strstr(line, "vitavpn_settings.suprx") != NULL) continue;
            strcat(ncfg, line);
            if (had_nl) strcat(ncfg, "\n");
            if (!ins_all && strncmp(line, "*ALL", 4) == 0 && (line[4] == '\0' || line[4] == '\r' || line[4] == ' ')) {
                strcat(ncfg, PLUGIN_DST "\n");
                ins_all = true;
            }
            if (!ins_set && strncmp(line, "*NPXS10015", 10) == 0 && (line[10] == '\0' || line[10] == '\r' || line[10] == ' ')) {
                strcat(ncfg, SET_PLUGIN_DST "\n");
                ins_set = true;
            }
        }
        free(cfg);
    }
    if (!ins_all) {
        if (ncfg[0] && ncfg[strlen(ncfg) - 1] != '\n') strcat(ncfg, "\n");
        strcat(ncfg, "*ALL\n" PLUGIN_DST "\n");
    }
    if (!ins_set) {
        if (ncfg[0] && ncfg[strlen(ncfg) - 1] != '\n') strcat(ncfg, "\n");
        strcat(ncfg, "*NPXS10015\n" SET_PLUGIN_DST "\n");
    }
    bool ok = write_text_file(TAI_CFG, ncfg);
    free(ncfg);
    refresh_plugin_status();
    if (ok) set_status(0xFF78FF96, "Installed VitaVPN + Settings->Network->VPN! Press START to reboot.");
    else set_status(0xFF6070FF, "Error writing ur0:tai/config.txt");
    return ok;
}

static bool uninstall_tai_plugin(void) {
    sceIoRemove(PLUGIN_DST);
    sceIoRemove(SET_PLUGIN_DST);
    char *cfg = read_text_file(TAI_CFG, NULL);
    if (cfg) {
        char *out = (char *)malloc(strlen(cfg) + 4);
        if (out) {
            out[0] = '\0';
            char *p = cfg;
            size_t off = 0;
            while (*p) {
                char *nl = strchr(p, '\n');
                size_t len = nl ? (size_t)(nl - p + 1) : strlen(p);
                char line[256];
                size_t cp = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
                memcpy(line, p, cp);
                line[cp] = '\0';
                if (strstr(line, "vitavpn.suprx") == NULL && strstr(line, "vitavpn_settings.suprx") == NULL) {
                    memcpy(out + off, p, len);
                    off += len;
                    out[off] = '\0';
                }
                p += len;
            }
            write_text_file(TAI_CFG, out);
            free(out);
        }
        free(cfg);
    }
    g_cfg.enabled = 0;
    cfg_save();
    refresh_plugin_status();
    set_status(0xFF78E0FF, "Removed VitaVPN + Settings VPN plugin from ur0:tai/");
    return true;
}

static size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t add = size * nmemb;
    MemBuf *mb = (MemBuf *)userdata;
    if (mb->size + add + 1 > mb->cap) {
        size_t nc = (mb->cap == 0) ? 8192 : mb->cap * 2;
        while (nc < mb->size + add + 1) nc *= 2;
        if (nc > MAX_HTTP_BUF) return 0;
        uint8_t *tmp = (uint8_t *)realloc(mb->data, nc);
        if (!tmp) return 0;
        mb->data = tmp;
        mb->cap = nc;
    }
    memcpy(mb->data + mb->size, ptr, add);
    mb->size += add;
    mb->data[mb->size] = '\0';
    return add;
}

static long http_get(const char *url, const char *bearer, bool use_proxy, MemBuf *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    CURL *c = curl_easy_init();
    if (!c) return -1;
    struct curl_slist *hdrs = NULL;
    hdrs = curl_slist_append(hdrs, "User-Agent: VitaScale/1.1");
    hdrs = curl_slist_append(hdrs, "Accept: application/json");
    if (bearer && bearer[0]) {
        char auth[200];
        snprintf(auth, sizeof(auth), "Authorization: Bearer %s", bearer);
        hdrs = curl_slist_append(hdrs, auth);
    }
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    if (use_proxy && g_cfg.gateway_ip[0] && g_cfg.gateway_port > 0) {
        char purl[96];
        snprintf(purl, sizeof(purl), "socks5h://%s:%d", g_cfg.gateway_ip, g_cfg.gateway_port);
        curl_easy_setopt(c, CURLOPT_PROXY, purl);
        if (g_cfg.proxy_user[0]) {
            char up[144];
            snprintf(up, sizeof(up), "%s:%s", g_cfg.proxy_user, g_cfg.proxy_pass);
            curl_easy_setopt(c, CURLOPT_PROXYUSERPWD, up);
        }
    }
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    if (res == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    else if (err && err_sz) snprintf(err, err_sz, "%s", curl_easy_strerror(res));
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);
    return (res == CURLE_OK) ? code : -1;
}

static int tcp_ping_ms(const char *ipv4, int port) {
    int s = sceNetSocket("ts_ping", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0) return -1;
    int tmo = 2500000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)port);
    if (sceNetInetPton(SCE_NET_AF_INET, ipv4, &sa.sin_addr) != 1) {
        sceNetSocketClose(s);
        return -1;
    }
    uint64_t t0 = sceKernelGetProcessTimeWide();
    int rc = sceNetConnect(s, (SceNetSockaddr *)&sa, sizeof(sa));
    uint64_t t1 = sceKernelGetProcessTimeWide();
    sceNetSocketClose(s);
    if (rc < 0) return -1;
    return (int)((t1 - t0) / 1000ULL);
}

static void parse_devices_json(const char *json_str, const char *src_name) {
    cJSON *root = cJSON_Parse(json_str);
    if (!root) { set_status(0xFF6070FF, "Invalid JSON from %s", src_name); return; }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "devices");
    g_dev_count = 0;
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, arr) {
        if (g_dev_count >= MAX_DEVICES) break;
        TsDevice *d = &g_devs[g_dev_count];
        memset(d, 0, sizeof(*d));
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
        const cJSON *hn = cJSON_GetObjectItemCaseSensitive(it, "hostname");
        const cJSON *os = cJSON_GetObjectItemCaseSensitive(it, "os");
        const cJSON *co = cJSON_GetObjectItemCaseSensitive(it, "connectedToControl");
        const cJSON *on = cJSON_GetObjectItemCaseSensitive(it, "online");
        const cJSON *ip = cJSON_GetObjectItemCaseSensitive(it, "ip");
        const cJSON *addrs = cJSON_GetObjectItemCaseSensitive(it, "addresses");
        const cJSON *ex = cJSON_GetObjectItemCaseSensitive(it, "exit_node");
        if (cJSON_IsString(nm)) snprintf(d->name, sizeof(d->name), "%.63s", nm->valuestring);
        if (cJSON_IsString(hn)) snprintf(d->hostname, sizeof(d->hostname), "%.63s", hn->valuestring);
        if (cJSON_IsString(os)) snprintf(d->os, sizeof(d->os), "%.23s", os->valuestring);
        if (cJSON_IsBool(on)) d->online = cJSON_IsTrue(on) ? 1 : 0;
        else d->online = (cJSON_IsBool(co) && cJSON_IsTrue(co)) ? 1 : 0;
        if (cJSON_IsString(ip) && ip->valuestring[0]) {
            snprintf(d->ip, sizeof(d->ip), "%.31s", ip->valuestring);
        } else {
            const cJSON *a0 = cJSON_IsArray(addrs) ? cJSON_GetArrayItem(addrs, 0) : NULL;
            if (cJSON_IsString(a0)) snprintf(d->ip, sizeof(d->ip), "%.31s", a0->valuestring);
        }
        if (cJSON_IsBool(ex) && cJSON_IsTrue(ex)) d->is_exit_node = 1;
        const cJSON *er = cJSON_GetObjectItemCaseSensitive(it, "enabledRoutes");
        if (cJSON_IsArray(er)) {
            const cJSON *rt = NULL;
            cJSON_ArrayForEach(rt, er) {
                if (cJSON_IsString(rt) && strcmp(rt->valuestring, "0.0.0.0/0") == 0) d->is_exit_node = 1;
            }
        }
        g_dev_count++;
    }
    cJSON_Delete(root);
    g_sel_dev = 0;
    g_scroll_dev = 0;
    set_status(0xFF78FF96, "Synced %d Tailnet devices via %s!", g_dev_count, src_name);
}

static void fetch_tailnet_devices(void) {
    if (g_cfg.gateway_ip[0]) {
        char burl[128];
        snprintf(burl, sizeof(burl), "http://%s:%d/peers", g_cfg.gateway_ip, g_cfg.api_port);
        MemBuf mb;
        char err[64] = {0};
        long code = http_get(burl, NULL, false, &mb, err, sizeof(err));
        if (code == 200 && mb.data) {
            parse_devices_json((const char *)mb.data, "PC Tailscale Bridge");
            free(mb.data);
            return;
        }
        free(mb.data);
    }
    if (!g_cfg.api_key[0]) {
        set_status(0xFF55C0FF, "Start PC Bridge (start_tailscale_bridge.ps1) OR set Tailscale API Key in Advanced!");
        return;
    }
    char url[256];
    snprintf(url, sizeof(url), "https://api.tailscale.com/api/v2/tailnet/%s/devices",
        g_cfg.tailnet[0] ? g_cfg.tailnet : "-");
    MemBuf mb;
    char err[96] = {0};
    long code = http_get(url, g_cfg.api_key, false, &mb, err, sizeof(err));
    if (code != 200 || !mb.data) {
        set_status(0xFF6070FF, "Tailscale API failed (HTTP %ld %s)", code, err);
        free(mb.data);
        return;
    }
    parse_devices_json((const char *)mb.data, "api.tailscale.com");
    free(mb.data);
}

static void discover_pc_bridge(void) {
    int s = sceNetSocket("ts_disc", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
    if (s < 0) { set_status(0xFF6070FF, "UDP socket failed"); return; }
    int bc = 1;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &bc, sizeof(bc));
    int tmo = 2200000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));

    SceNetSockaddrIn dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_len = sizeof(dst);
    dst.sin_family = SCE_NET_AF_INET;
    dst.sin_port = sceNetHtons(10550);
    dst.sin_addr.s_addr = 0xFFFFFFFFu;

    const char *msg = "VITASCALE_DISCOVER";
    sceNetSendto(s, msg, (unsigned)strlen(msg), 0, (const SceNetSockaddr *)&dst, sizeof(dst));

    char rep[128];
    memset(rep, 0, sizeof(rep));
    SceNetSockaddrIn from;
    unsigned int flen = sizeof(from);
    int n = sceNetRecvfrom(s, rep, sizeof(rep) - 1, 0, (SceNetSockaddr *)&from, &flen);
    sceNetSocketClose(s);

    if (n > 0 && strncmp(rep, "VITASCALE_OK:", 13) == 0) {
        char ip_s[32] = {0};
        sceNetInetNtop(SCE_NET_AF_INET, &from.sin_addr, ip_s, sizeof(ip_s));
        int sp = 1055, ap = 10551;
        sscanf(rep + 13, "%d:%d", &sp, &ap);
        snprintf(g_cfg.gateway_ip, sizeof(g_cfg.gateway_ip), "%.47s", ip_s);
        g_cfg.gateway_port = sp;
        g_cfg.api_port = ap;
        g_cfg.enabled = 1;
        cfg_save();
        fetch_tailnet_devices();
        set_status(0xFF78FF96, "Found PC Tailscale Bridge at %s:%d (%d peers synced)!", ip_s, sp, g_dev_count);
    } else {
        set_status(0xFF6070FF, "No PC Bridge found on Wi-Fi. Run platforms/vitascale/start_tailscale_bridge.ps1 on PC!");
    }
}

static void test_tunnel_and_ip(void) {
    int s = sceNetSocket("ts_gw", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (s < 0) { set_status(0xFF6070FF, "Socket init failed"); return; }
    int tmo = 3500000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)g_cfg.gateway_port);
    if (sceNetInetPton(SCE_NET_AF_INET, g_cfg.gateway_ip, &sa.sin_addr) != 1) {
        sceNetSocketClose(s);
        set_status(0xFF6070FF, "Invalid Bridge IP: %s", g_cfg.gateway_ip);
        return;
    }
    uint64_t t0 = sceKernelGetProcessTimeWide();
    int rc = sceNetConnect(s, (SceNetSockaddr *)&sa, sizeof(sa));
    uint64_t t1 = sceKernelGetProcessTimeWide();
    if (rc < 0) {
        sceNetSocketClose(s);
        set_status(0xFF6070FF, "Bridge unreachable at %s:%d - run start_tailscale_bridge.ps1 on PC!", g_cfg.gateway_ip, g_cfg.gateway_port);
        return;
    }
    int ms = (int)((t1 - t0) / 1000ULL);
    uint8_t greet[4] = { 0x05, 0x02, 0x00, 0x02 };
    uint8_t rep[2] = { 0, 0 };
    bool s5_ok = (sceNetSend(s, greet, 4, 0) == 4 && sceNetRecv(s, rep, 2, 0) == 2 && rep[0] == 0x05 && rep[1] != 0xFF);
    sceNetSocketClose(s);
    if (!s5_ok) {
        set_status(0xFF55C0FF, "TCP OK (%d ms) but not SOCKS5 at %s:%d", ms, g_cfg.gateway_ip, g_cfg.gateway_port);
        return;
    }
    MemBuf mb;
    char err[96] = {0};
    long code = http_get("http://ip-api.com/json/?fields=status,countryCode,city,query", NULL, true, &mb, err, sizeof(err));
    if (code == 200 && mb.data) {
        cJSON *root = cJSON_Parse((const char *)mb.data);
        if (root) {
            const cJSON *q = cJSON_GetObjectItemCaseSensitive(root, "query");
            const cJSON *cc = cJSON_GetObjectItemCaseSensitive(root, "countryCode");
            const cJSON *ct = cJSON_GetObjectItemCaseSensitive(root, "city");
            if (cJSON_IsString(q)) {
                snprintf(g_pub_ip, sizeof(g_pub_ip), "%s (%s, %s)",
                    q->valuestring,
                    cJSON_IsString(cc) ? cc->valuestring : "?",
                    cJSON_IsString(ct) ? ct->valuestring : "?");
            }
            cJSON_Delete(root);
        }
    }
    free(mb.data);
    set_status(0xFF78FF96, "Tailscale Bridge OK (%d ms) | Exit IP: %s", ms, g_pub_ip);
}

static void fetch_derp_map(void) {
    MemBuf mb;
    char err[96] = {0};
    long code = http_get("https://controlplane.tailscale.com/derpmap/default", NULL, false, &mb, err, sizeof(err));
    if (code != 200 || !mb.data) {
        set_status(0xFF6070FF, "DERP map fetch failed (HTTP %ld %s)", code, err);
        free(mb.data);
        return;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) { set_status(0xFF6070FF, "Invalid DERP JSON"); return; }
    const cJSON *regs = cJSON_GetObjectItemCaseSensitive(root, "Regions");
    g_derp_count = 0;
    const cJSON *r = NULL;
    cJSON_ArrayForEach(r, regs) {
        if (g_derp_count >= MAX_DERPS) break;
        const cJSON *rid = cJSON_GetObjectItemCaseSensitive(r, "RegionID");
        const cJSON *rc = cJSON_GetObjectItemCaseSensitive(r, "RegionCode");
        const cJSON *rn = cJSON_GetObjectItemCaseSensitive(r, "RegionName");
        const cJSON *nodes = cJSON_GetObjectItemCaseSensitive(r, "Nodes");
        const cJSON *n0 = cJSON_IsArray(nodes) ? cJSON_GetArrayItem(nodes, 0) : NULL;
        if (!n0) continue;
        const cJSON *ip4 = cJSON_GetObjectItemCaseSensitive(n0, "IPv4");
        const cJSON *hn = cJSON_GetObjectItemCaseSensitive(n0, "HostName");
        if (!cJSON_IsString(ip4)) continue;
        TsDerp *dp = &g_derps[g_derp_count++];
        memset(dp, 0, sizeof(*dp));
        dp->id = cJSON_IsNumber(rid) ? rid->valueint : 0;
        if (cJSON_IsString(rc)) snprintf(dp->code, sizeof(dp->code), "%.15s", rc->valuestring);
        if (cJSON_IsString(rn)) snprintf(dp->name, sizeof(dp->name), "%.47s", rn->valuestring);
        if (cJSON_IsString(hn)) snprintf(dp->host, sizeof(dp->host), "%.63s", hn->valuestring);
        snprintf(dp->ipv4, sizeof(dp->ipv4), "%.31s", ip4->valuestring);
        dp->latency_ms = -2;
    }
    cJSON_Delete(root);
    g_sel_derp = 0;
    g_scroll_derp = 0;
    set_status(0xFF78FF96, "Loaded %d official Tailscale DERP relay regions!", g_derp_count);
}

static void apply_peer_to_vitafin(const TsDevice *d) {
    if (!d || !d->ip[0]) return;
    char *txt = read_text_file(VFIN_CFG_PATH, NULL);
    cJSON *root = txt ? cJSON_Parse(txt) : cJSON_CreateObject();
    free(txt);
    if (!root) root = cJSON_CreateObject();
    char url[96];
    snprintf(url, sizeof(url), "http://%s:8096", d->ip);
    cJSON *existing = cJSON_GetObjectItemCaseSensitive(root, "server_url");
    if (existing) cJSON_ReplaceItemInObjectCaseSensitive(root, "server_url", cJSON_CreateString(url));
    else cJSON_AddStringToObject(root, "server_url", url);
    char *out = cJSON_Print(root);
    cJSON_Delete(root);
    if (out) {
        sceIoMkdir("ux0:data", 0777);
        sceIoMkdir("ux0:data/VitaFin", 0777);
        write_text_file(VFIN_CFG_PATH, out);
        free(out);
        set_status(0xFF78FF96, "VitaFin server_url updated to %s (%s)!", url, d->hostname);
    }
}

static void utf8_to_utf16(const char *in, uint16_t *out, int max_chars) {
    int i = 0;
    while (in && *in && i < max_chars - 1) out[i++] = (uint8_t)*in++;
    out[i] = 0;
}

static void utf16_to_utf8(const uint16_t *in, char *out, int max_bytes) {
    int i = 0;
    while (in && in[i] && i < max_bytes - 1) {
        out[i] = (in[i] < 128) ? (char)in[i] : '?';
        i++;
    }
    out[i] = '\0';
}

static bool edit_text_ime(const char *title, char *buf, int buf_sz) {
    static uint16_t title16[64];
    static uint16_t init16[256];
    static uint16_t out16[256];
    utf8_to_utf16(title, title16, 64);
    utf8_to_utf16(buf, init16, 256);
    memset(out16, 0, sizeof(out16));

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0x0001FFFF;
    param.languagesForced = SCE_TRUE;
    param.type = SCE_IME_TYPE_BASIC_LATIN;
    param.title = title16;
    param.maxTextLength = (buf_sz - 1 < 250) ? (buf_sz - 1) : 250;
    param.initialText = init16;
    param.inputTextBuffer = out16;
    if (sceImeDialogInit(&param) < 0) return false;

    while (1) {
        SceCommonDialogStatus st = sceImeDialogGetStatus();
        if (st == SCE_COMMON_DIALOG_STATUS_FINISHED) break;
        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
    }
    SceImeDialogResult res;
    memset(&res, 0, sizeof(res));
    sceImeDialogGetResult(&res);
    sceImeDialogTerm();
    if (res.button == SCE_IME_DIALOG_BUTTON_ENTER) {
        utf16_to_utf8(out16, buf, buf_sz);
        return true;
    }
    return false;
}

static void draw_ts_logo(float x, float y, float r, float sp) {
    const int bright[9] = { 0,0,0, 1,1,1, 0,1,0 };
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            uint32_t c = bright[row * 3 + col] ? 0xFFF5F8FF : 0x608BA2C8;
            vita2d_draw_fill_circle(x + col * sp, y + row * sp, r, c);
        }
    }
}

static void draw_bg(float t) {
    for (int y = 0; y < SCREEN_H; y += 8) {
        float p = (float)y / (float)SCREEN_H;
        uint8_t r = (uint8_t)(16 - p * 6);
        uint8_t g = (uint8_t)(22 - p * 8);
        uint8_t b = (uint8_t)(42 - p * 14);
        vita2d_draw_rectangle(0, (float)y, SCREEN_W, 8, RGBA8(r, g, b, 255));
    }
    float nx[7], ny[7];
    for (int i = 0; i < 7; i++) {
        nx[i] = 80.0f + i * 135.0f + sinf(t * 0.6f + i * 1.3f) * 28.0f;
        ny[i] = 120.0f + ((i % 3) * 140.0f) + cosf(t * 0.5f + i * 1.9f) * 24.0f;
    }
    for (int i = 0; i < 7; i++) {
        for (int j = i + 1; j < 7; j++) {
            float dx = nx[i] - nx[j], dy = ny[i] - ny[j];
            if (dx * dx + dy * dy < 68000.0f) {
                vita2d_draw_line(nx[i], ny[i], nx[j], ny[j], RGBA8(90, 150, 255, 32));
            }
        }
        vita2d_draw_fill_circle(nx[i], ny[i], 3.5f, RGBA8(130, 195, 255, 70));
    }
}

static void draw_header(void) {
    vita2d_draw_rectangle(0, 0, SCREEN_W, 64, RGBA8(10, 14, 28, 230));
    vita2d_draw_rectangle(0, 64, SCREEN_W, 2, RGBA8(75, 130, 235, 140));
    draw_ts_logo(28.0f, 19.0f, 3.8f, 11.0f);
    vita2d_font_draw_text(g_f_bold, 66, 36, 0xFFFFFFFF, 24, "VitaScale");
    vita2d_font_draw_text(g_f_reg, 66, 54, 0xFFB0C8E8, 13, "Tailscale Client for PS Vita");

    const char *tabs[4] = { "Dashboard", "Tailnet Devices", "DERP Relays", "Bridge Guide" };
    float tx = 290.0f;
    for (int i = 0; i < 4; i++) {
        float w = 136.0f;
        uint32_t bg = (g_tab == i) ? RGBA8(68, 125, 240, 220) : RGBA8(24, 34, 62, 180);
        vita2d_draw_rectangle(tx, 16, w, 34, bg);
        vita2d_font_draw_text(g_f_bold, (int)(tx + 12), 38, (g_tab == i) ? 0xFFFFFFFF : 0xFFA5B8D8, 15, tabs[i]);
        tx += w + 8.0f;
    }

    uint32_t pill = g_cfg.enabled ? RGBA8(34, 175, 115, 235) : RGBA8(95, 50, 65, 220);
    vita2d_draw_rectangle(866, 16, 80, 34, pill);
    vita2d_font_draw_text(g_f_bold, 882, 38, 0xFFFFFFFF, 14, g_cfg.enabled ? "UP" : "DOWN");
}

static void render_dashboard(void) {
    if (g_adv_page == 0) {
        const char *labels[5] = {
            "Tailscale Tunnel",
            "Auto-Discover PC Bridge",
            "Bridge IP (Manual)",
            "Test Tunnel & Exit IP",
            "Advanced Options  >"
        };
        const char *vals[5] = {
            g_cfg.enabled ? "CONNECTED (Active VPN: Tailscale)" : "DISCONNECTED (OFF)",
            "Find PC running start_tailscale_bridge.ps1",
            g_cfg.gateway_ip,
            "Verify SOCKS5 + Check Public IP",
            "API Key, Tailnet, Port, LAN, Plugins"
        };
        float y = 92.0f;
        for (int i = 0; i < 5; i++) {
            bool sel = (i == g_sel_dash);
            vita2d_draw_rectangle(24, y, 588, 56, sel ? RGBA8(58, 115, 225, 220) : RGBA8(16, 24, 46, 185));
            if (sel) vita2d_draw_rectangle(24, y, 5, 56, RGBA8(120, 225, 255, 255));
            vita2d_font_draw_text(g_f_bold, 40, (int)(y + 24), 0xFFFFFFFF, 17, labels[i]);
            uint32_t vc = (i == 0) ? (g_cfg.enabled ? 0xFF78FF96 : 0xFF8898FF) : 0xFFBFD8F8;
            vita2d_font_draw_text(g_f_reg, 40, (int)(y + 44), vc, 14, vals[i]);
            y += 64.0f;
        }
    } else {
        char key_mask[48], port_s[16];
        if (g_cfg.api_key[0]) snprintf(key_mask, sizeof(key_mask), "%.14s... (%d chars)", g_cfg.api_key, (int)strlen(g_cfg.api_key));
        else snprintf(key_mask, sizeof(key_mask), "(optional if using PC Bridge)");
        snprintf(port_s, sizeof(port_s), "%d", g_cfg.gateway_port);
        const char *labels[7] = {
            "Tailscale API Key",
            "Tailnet Name",
            "Bridge SOCKS5 Port",
            "Bypass Local LAN",
            "Install / Update Plugins",
            "Uninstall Plugins",
            "< Back to Dashboard"
        };
        const char *vals[7] = {
            key_mask,
            g_cfg.tailnet,
            port_s,
            g_cfg.bypass_lan ? "YES (100.64/10 tunneled)" : "NO (All traffic)",
            g_tai_registered ? "Installed (vitavpn + Settings VPN)" : "Not installed yet",
            "Remove plugins from ur0:tai/",
            "Return to main Tailscale controls"
        };
        float y = 84.0f;
        for (int i = 0; i < 7; i++) {
            bool sel = (i == g_sel_dash);
            vita2d_draw_rectangle(24, y, 588, 46, sel ? RGBA8(58, 115, 225, 220) : RGBA8(16, 24, 46, 185));
            if (sel) vita2d_draw_rectangle(24, y, 5, 46, RGBA8(120, 225, 255, 255));
            vita2d_font_draw_text(g_f_bold, 40, (int)(y + 28), 0xFFFFFFFF, 16, labels[i]);
            vita2d_font_draw_text(g_f_reg, 258, (int)(y + 28), 0xFFD0E4FF, 14, vals[i]);
            y += 52.0f;
        }
    }

    vita2d_draw_rectangle(630, 84, 306, 374, RGBA8(14, 20, 40, 205));
    vita2d_draw_rectangle(630, 84, 306, 3, RGBA8(95, 170, 255, 190));
    vita2d_font_draw_text(g_f_bold, 646, 114, 0xFF95D0FF, 18, "Tailnet Status");
    vita2d_font_draw_textf(g_f_reg, 646, 146, g_plugin_installed ? 0xFF78FF96 : 0xFF6580FF, 15,
        "Plugins: %s", (g_plugin_installed && g_tai_registered) ? "Installed & Active" : "Not installed");
    vita2d_font_draw_textf(g_f_reg, 646, 172, 0xFFD8EAFF, 14, "Bridge: %s:%d", g_cfg.gateway_ip, g_cfg.gateway_port);
    vita2d_font_draw_text(g_f_reg, 646, 202, 0xFFD8EAFF, 14, "Exit IP:");
    vita2d_font_draw_text(g_f_bold, 646, 222, 0xFF90FFB8, 14, g_pub_ip);
    vita2d_font_draw_textf(g_f_reg, 646, 252, 0xFFD8EAFF, 14, "Peers Loaded: %d", g_dev_count);
    vita2d_font_draw_textf(g_f_reg, 646, 274, 0xFFD8EAFF, 14, "DERP Regions: %d", g_derp_count);
    vita2d_font_draw_text(g_f_reg, 646, 306, 0xFF9AB4D6, 13, "Last Tunneled Socket:");
    vita2d_font_draw_text(g_f_reg, 646, 326, 0xFFFFFFFF, 13, g_last_tun[0] ? g_last_tun : "(none yet)");
    vita2d_font_draw_text(g_f_reg, 646, 366, 0xFF88A8CC, 13, "Also configurable in:");
    vita2d_font_draw_text(g_f_bold, 646, 386, 0xFF95D8FF, 13, "Settings -> Network -> VPN");
    vita2d_font_draw_text(g_f_bold, 646, 440, 0xFF90D8FF, 14, "START: Reboot PS Vita");
}

static void render_devices(void) {
    vita2d_draw_rectangle(24, 80, 912, 34, RGBA8(14, 22, 44, 210));
    vita2d_font_draw_text(g_f_bold, 38, 102, 0xFF98D4FF, 15, "Hostname / DNS");
    vita2d_font_draw_text(g_f_bold, 360, 102, 0xFF98D4FF, 15, "Tailscale IPv4");
    vita2d_font_draw_text(g_f_bold, 550, 102, 0xFF98D4FF, 15, "OS");
    vita2d_font_draw_text(g_f_bold, 680, 102, 0xFF98D4FF, 15, "State / Role");

    if (g_dev_count == 0) {
        vita2d_draw_rectangle(24, 126, 912, 110, RGBA8(16, 24, 46, 180));
        vita2d_font_draw_text(g_f_bold, 44, 162, 0xFFFFFFFF, 18, "No Tailnet devices loaded yet.");
        vita2d_font_draw_text(g_f_reg, 44, 192, 0xFFB0C8E8, 15, "1. Run start_tailscale_bridge.ps1 on your Tailscale PC and click Auto-Discover.");
        vita2d_font_draw_text(g_f_reg, 44, 216, 0xFF90D8FF, 15, "2. Press TRIANGLE here to pull all your live Tailscale machines (no API key needed!).");
        return;
    }

    int vis = 8;
    float y = 120.0f;
    for (int i = 0; i < vis && (g_scroll_dev + i) < g_dev_count; i++) {
        int idx = g_scroll_dev + i;
        TsDevice *d = &g_devs[idx];
        bool sel = (idx == g_sel_dev);
        vita2d_draw_rectangle(24, y, 912, 38, sel ? RGBA8(58, 115, 225, 215) : RGBA8(16, 24, 46, 170));
        if (sel) vita2d_draw_rectangle(24, y, 5, 38, RGBA8(120, 225, 255, 255));
        vita2d_font_draw_text(g_f_bold, 38, (int)(y + 24), 0xFFFFFFFF, 15, d->hostname[0] ? d->hostname : d->name);
        vita2d_font_draw_text(g_f_reg, 360, (int)(y + 24), 0xFF95F0FF, 15, d->ip);
        vita2d_font_draw_text(g_f_reg, 550, (int)(y + 24), 0xFFD0E0F5, 14, d->os);
        char role[48];
        snprintf(role, sizeof(role), "%s%s", d->online ? "ONLINE" : "IDLE", d->is_exit_node ? " [EXIT]" : "");
        vita2d_font_draw_text(g_f_bold, 680, (int)(y + 24), d->online ? 0xFF78FF96 : 0xFFA0B0C8, 14, role);
        y += 42.0f;
    }
}

static void render_derps(void) {
    vita2d_draw_rectangle(24, 80, 912, 34, RGBA8(14, 22, 44, 210));
    vita2d_font_draw_text(g_f_bold, 38, 102, 0xFF98D4FF, 15, "Code");
    vita2d_font_draw_text(g_f_bold, 120, 102, 0xFF98D4FF, 15, "Region Name");
    vita2d_font_draw_text(g_f_bold, 410, 102, 0xFF98D4FF, 15, "DERP Node Hostname");
    vita2d_font_draw_text(g_f_bold, 720, 102, 0xFF98D4FF, 15, "IPv4 / Ping");

    if (g_derp_count == 0) {
        vita2d_draw_rectangle(24, 126, 912, 90, RGBA8(16, 24, 46, 180));
        vita2d_font_draw_text(g_f_bold, 44, 164, 0xFFFFFFFF, 18, "Press TRIANGLE to download live Tailscale DERP map.");
        vita2d_font_draw_text(g_f_reg, 44, 192, 0xFFB0C8E8, 15, "Source: https://controlplane.tailscale.com/derpmap/default");
        return;
    }

    int vis = 8;
    float y = 120.0f;
    for (int i = 0; i < vis && (g_scroll_derp + i) < g_derp_count; i++) {
        int idx = g_scroll_derp + i;
        TsDerp *dp = &g_derps[idx];
        bool sel = (idx == g_sel_derp);
        vita2d_draw_rectangle(24, y, 912, 38, sel ? RGBA8(58, 115, 225, 215) : RGBA8(16, 24, 46, 170));
        if (sel) vita2d_draw_rectangle(24, y, 5, 38, RGBA8(120, 225, 255, 255));
        vita2d_font_draw_text(g_f_bold, 38, (int)(y + 24), 0xFF95F0FF, 15, dp->code);
        vita2d_font_draw_text(g_f_reg, 120, (int)(y + 24), 0xFFFFFFFF, 15, dp->name);
        vita2d_font_draw_text(g_f_reg, 410, (int)(y + 24), 0xFFC5D8F0, 14, dp->host);
        if (dp->latency_ms >= 0) {
            uint32_t lc = (dp->latency_ms < 60) ? 0xFF78FF96 : (dp->latency_ms < 140 ? 0xFF60E8FF : 0xFF7080FF);
            vita2d_font_draw_textf(g_f_bold, 720, (int)(y + 24), lc, 15, "%d ms (%s)", dp->latency_ms, dp->ipv4);
        } else if (dp->latency_ms == -1) {
            vita2d_font_draw_text(g_f_reg, 720, (int)(y + 24), 0xFF6575FF, 14, "TIMEOUT");
        } else {
            vita2d_font_draw_text(g_f_reg, 720, (int)(y + 24), 0xFFA0B5D0, 14, dp->ipv4);
        }
        y += 42.0f;
    }
}

static void render_guide(void) {
    vita2d_draw_rectangle(24, 84, 912, 370, RGBA8(14, 22, 44, 210));
    vita2d_draw_rectangle(24, 84, 912, 3, RGBA8(95, 170, 255, 190));
    vita2d_font_draw_text(g_f_bold, 44, 118, 0xFF95D0FF, 20, "1-Click Tailscale Setup for PS Vita");
    vita2d_font_draw_text(g_f_reg, 44, 152, 0xFFFFFFFF, 15, "On your Windows/Linux/Mac PC already logged into Tailscale, run:");
    vita2d_draw_rectangle(44, 172, 872, 48, RGBA8(8, 12, 24, 235));
    vita2d_font_draw_text(g_f_bold, 58, 202, 0xFF78FF96, 16, "powershell -ExecutionPolicy Bypass -File platforms\\vitascale\\start_tailscale_bridge.ps1");
    vita2d_font_draw_text(g_f_reg, 44, 248, 0xFFD0E4FF, 15, "Step 1: Keep that PC window open on the same Wi-Fi / hotspot as your PS Vita.");
    vita2d_font_draw_text(g_f_reg, 44, 274, 0xFFD0E4FF, 15, "Step 2: In VitaScale Dashboard, click 'Auto-Discover PC Bridge' -> auto-finds IP & syncs peers!");
    vita2d_font_draw_text(g_f_reg, 44, 300, 0xFFD0E4FF, 15, "Step 3: Go to Advanced Options -> Install Plugins, reboot once (START).");
    vita2d_font_draw_text(g_f_reg, 44, 334, 0xFF95D0FF, 15, "Tip: You can switch anytime between Tailscale and ProtonVPN in PS Vita Settings -> Network -> VPN!");
}

static void draw_footer(void) {
    vita2d_draw_rectangle(0, 470, SCREEN_W, 34, RGBA8(10, 15, 30, 235));
    vita2d_font_draw_text(g_f_reg, 20, 492, g_status_col, 15, g_status);
    vita2d_draw_rectangle(0, 504, SCREEN_W, 40, RGBA8(6, 10, 20, 245));
    if (g_tab == 0) {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFF95D8FF, 14,
            g_adv_page ? "D-Pad: Move   X: Edit/Action   O: Back   START: Reboot"
                       : "L/R: Tabs   D-Pad: Move   X: Select   START: Reboot   SELECT/O: Exit");
    } else if (g_tab == 1) {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFF95D8FF, 14, "L/R: Tabs   TRIANGLE: Sync Tailnet   X: Set VitaFin Server   SQUARE: Ping :8096");
    } else if (g_tab == 2) {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFF95D8FF, 14, "L/R: Tabs   TRIANGLE: Load DERP Map   X: Ping Selected   SQUARE: Benchmark Top 6");
    } else {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFF95D8FF, 14, "L/R: Tabs   START: Reboot Vita   SELECT/O: Exit");
    }
}

int main(void) {
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    sceSysmoduleLoadModule(SCE_SYSMODULE_PGF);
    SceAppUtilInitParam ip;
    SceAppUtilBootParam bp;
    memset(&ip, 0, sizeof(ip));
    memset(&bp, 0, sizeof(bp));
    sceAppUtilInit(&ip, &bp);
    SceCommonDialogConfigParam cp;
    sceCommonDialogConfigParamInit(&cp);
    sceCommonDialogSetConfigParam(&cp);

    g_net_mem = malloc(NET_MEM_SZ);
    if (g_net_mem) {
        SceNetInitParam np = { g_net_mem, NET_MEM_SZ, 0 };
        sceNetInit(&np);
        sceNetCtlInit();
    }
    curl_global_init(CURL_GLOBAL_DEFAULT);

    vita2d_init_advanced(2 * 1024 * 1024);
    vita2d_set_clear_color(RGBA8(8, 12, 24, 255));
    vita2d_set_vblank_wait(1);
    g_f_reg = vita2d_load_font_file("app0:/assets/fonts/xmb_regular.ttf");
    g_f_bold = vita2d_load_font_file("app0:/assets/fonts/xmb_bold.ttf");
    if (!g_f_bold) g_f_bold = g_f_reg;

    cfg_load();
    refresh_plugin_status();

    SceCtrlData pad, prev;
    memset(&prev, 0, sizeof(prev));
    uint64_t t0 = sceKernelGetProcessTimeWide();
    bool running = true;

    while (running) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~prev.buttons;
        prev = pad;

        if (pressed & SCE_CTRL_LTRIGGER) { g_tab = (g_tab + 3) % 4; g_adv_page = 0; g_sel_dash = 0; }
        if (pressed & SCE_CTRL_RTRIGGER) { g_tab = (g_tab + 1) % 4; g_adv_page = 0; g_sel_dash = 0; }
        if (pressed & SCE_CTRL_SELECT) { running = false; break; }
        if (pressed & SCE_CTRL_CIRCLE) {
            if (g_tab == 0 && g_adv_page == 1) { g_adv_page = 0; g_sel_dash = 4; }
            else { running = false; break; }
        }
        if (pressed & SCE_CTRL_START) { cfg_save(); scePowerRequestColdReset(); }

        if (g_tab == 0) {
            int n_rows = g_adv_page ? 7 : 5;
            if (pressed & SCE_CTRL_UP) g_sel_dash = (g_sel_dash + n_rows - 1) % n_rows;
            if (pressed & SCE_CTRL_DOWN) g_sel_dash = (g_sel_dash + 1) % n_rows;
            if (pressed & SCE_CTRL_CROSS) {
                if (g_adv_page == 0) {
                    if (g_sel_dash == 0) {
                        g_cfg.enabled = !g_cfg.enabled;
                        cfg_save();
                        set_status(g_cfg.enabled ? 0xFF78FF96 : 0xFFA8B8D8,
                            g_cfg.enabled ? "Tailscale ENABLED & set as Active VPN!" : "Tailscale Tunnel DISABLED");
                    } else if (g_sel_dash == 1) {
                        discover_pc_bridge();
                    } else if (g_sel_dash == 2) {
                        if (edit_text_ime("Tailscale PC Bridge IP", g_cfg.gateway_ip, sizeof(g_cfg.gateway_ip))) cfg_save();
                    } else if (g_sel_dash == 3) {
                        test_tunnel_and_ip();
                    } else if (g_sel_dash == 4) {
                        g_adv_page = 1;
                        g_sel_dash = 0;
                    }
                } else {
                    if (g_sel_dash == 0) {
                        if (edit_text_ime("Tailscale API Key (tskey-api-...)", g_cfg.api_key, sizeof(g_cfg.api_key))) cfg_save();
                    } else if (g_sel_dash == 1) {
                        if (edit_text_ime("Tailnet Name (or - for default)", g_cfg.tailnet, sizeof(g_cfg.tailnet))) cfg_save();
                    } else if (g_sel_dash == 2) {
                        char pbuf[16];
                        snprintf(pbuf, sizeof(pbuf), "%d", g_cfg.gateway_port);
                        if (edit_text_ime("Bridge SOCKS5 Port (default 1055)", pbuf, sizeof(pbuf))) {
                            int v = atoi(pbuf);
                            if (v > 0 && v <= 65535) { g_cfg.gateway_port = v; cfg_save(); }
                        }
                    } else if (g_sel_dash == 3) {
                        g_cfg.bypass_lan = !g_cfg.bypass_lan;
                        cfg_save();
                    } else if (g_sel_dash == 4) {
                        install_tai_plugin();
                    } else if (g_sel_dash == 5) {
                        uninstall_tai_plugin();
                    } else if (g_sel_dash == 6) {
                        g_adv_page = 0;
                        g_sel_dash = 4;
                    }
                }
            }
        } else if (g_tab == 1) {
            if (pressed & SCE_CTRL_TRIANGLE) fetch_tailnet_devices();
            if (g_dev_count > 0) {
                if (pressed & SCE_CTRL_UP && g_sel_dev > 0) {
                    g_sel_dev--;
                    if (g_sel_dev < g_scroll_dev) g_scroll_dev = g_sel_dev;
                }
                if (pressed & SCE_CTRL_DOWN && g_sel_dev + 1 < g_dev_count) {
                    g_sel_dev++;
                    if (g_sel_dev >= g_scroll_dev + 8) g_scroll_dev = g_sel_dev - 7;
                }
                if (pressed & SCE_CTRL_CROSS) apply_peer_to_vitafin(&g_devs[g_sel_dev]);
                if (pressed & SCE_CTRL_SQUARE) {
                    int ms = tcp_ping_ms(g_devs[g_sel_dev].ip, 8096);
                    if (ms >= 0) set_status(0xFF78FF96, "Peer %s:8096 reachable in %d ms!", g_devs[g_sel_dev].ip, ms);
                    else set_status(0xFF6070FF, "Peer %s:8096 direct ping failed (test via VitaFin with tunnel ON)", g_devs[g_sel_dev].ip);
                }
            }
        } else if (g_tab == 2) {
            if (pressed & SCE_CTRL_TRIANGLE) fetch_derp_map();
            if (g_derp_count > 0) {
                if (pressed & SCE_CTRL_UP && g_sel_derp > 0) {
                    g_sel_derp--;
                    if (g_sel_derp < g_scroll_derp) g_scroll_derp = g_sel_derp;
                }
                if (pressed & SCE_CTRL_DOWN && g_sel_derp + 1 < g_derp_count) {
                    g_sel_derp++;
                    if (g_sel_derp >= g_scroll_derp + 8) g_scroll_derp = g_sel_derp - 7;
                }
                if (pressed & SCE_CTRL_CROSS) {
                    TsDerp *dp = &g_derps[g_sel_derp];
                    dp->latency_ms = tcp_ping_ms(dp->ipv4, 443);
                    if (dp->latency_ms >= 0) set_status(0xFF78FF96, "DERP %s (%s): %d ms", dp->code, dp->name, dp->latency_ms);
                    else set_status(0xFF6070FF, "DERP %s (%s): timeout", dp->code, dp->name);
                }
                if (pressed & SCE_CTRL_SQUARE) {
                    int lim = g_derp_count < 6 ? g_derp_count : 6;
                    int best = 99999, best_i = -1;
                    for (int i = 0; i < lim; i++) {
                        g_derps[i].latency_ms = tcp_ping_ms(g_derps[i].ipv4, 443);
                        if (g_derps[i].latency_ms >= 0 && g_derps[i].latency_ms < best) {
                            best = g_derps[i].latency_ms;
                            best_i = i;
                        }
                    }
                    if (best_i >= 0) set_status(0xFF78FF96, "Fastest DERP: %s (%s) = %d ms", g_derps[best_i].code, g_derps[best_i].name, best);
                    else set_status(0xFF6070FF, "DERP benchmark timed out");
                }
            }
        }

        float t = (float)(sceKernelGetProcessTimeWide() - t0) * 1e-6f;
        vita2d_start_drawing();
        vita2d_clear_screen();
        draw_bg(t);
        draw_header();
        if (g_tab == 0) render_dashboard();
        else if (g_tab == 1) render_devices();
        else if (g_tab == 2) render_derps();
        else render_guide();
        draw_footer();
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    vita2d_wait_rendering_done();
    sceDisplayWaitVblankStart();
    if (g_f_bold && g_f_bold != g_f_reg) vita2d_free_font(g_f_bold);
    if (g_f_reg) vita2d_free_font(g_f_reg);
    vita2d_wait_rendering_done();
    vita2d_fini();
    curl_global_cleanup();
    if (g_net_mem) { sceNetCtlTerm(); sceNetTerm(); free(g_net_mem); }
    sceAppUtilShutdown();
    sceKernelExitProcess(0);
    return 0;
}
