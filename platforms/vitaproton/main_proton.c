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
#define MAX_PROFILES 32
#define MAX_SERVERS 64
#define MAX_HTTP_BUF (1 * 1024 * 1024)

#define PV_DIR "ux0:data/VitaProton"
#define PV_PROF_DIR "ux0:data/VitaProton/profiles"
#define PV_CFG_PATH "ux0:data/VitaProton/config.ini"
#define PV_API_PATH "ux0:data/VitaProton/proton_api.ini"
#define VPN_DIR "ux0:data/VitaVPN"
#define VPN_CFG_PATH "ux0:data/VitaVPN/config.ini"
#define VPN_LOG_PATH "ux0:data/VitaVPN/last_tunnel.txt"
#define PLUGIN_SRC "app0:plugin/vitavpn.suprx"
#define PLUGIN_DST "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC "app0:plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG "ur0:tai/config.txt"
#define TAI_BAK "ur0:tai/config.txt.bak"

typedef struct {
    int enabled;
    int mode;
    int bypass_lan;
    char server_ip[48];
    int server_port;
    char username[64];
    char password[64];
    char active_profile[64];
    char wg_pubkey[64];
    char wg_address[48];
    char active_region[32];
} ProtonCfg;

typedef struct {
    char filename[64];
    char endpoint_ip[48];
    int endpoint_port;
    char address[48];
    char pubkey[64];
    int is_ovpn;
} ProtonProfile;

typedef struct {
    char name[32];
    char country[8];
    char city[32];
    char entry_ip[32];
    int tier;
    int load;
    int secure_core;
    int ping_ms;
} ProtonServer;

typedef struct {
    uint8_t *data;
    size_t size;
    size_t cap;
} MemBuf;

static vita2d_font *g_f_reg = NULL;
static vita2d_font *g_f_bold = NULL;
static void *g_net_mem = NULL;
static ProtonCfg g_cfg;
static ProtonProfile g_profs[MAX_PROFILES];
static int g_prof_count = 0;
static ProtonServer g_srvs[MAX_SERVERS];
static int g_srv_count = 0;

static bool g_plugin_installed = false;
static bool g_tai_registered = false;
static char g_status[256] = "ProtonVPN Ready - Press X to Connect or Check IP";
static uint32_t g_status_col = 0xFFEFE8FF;
static char g_pub_ip[64] = "Not checked";
static char g_pub_geo[96] = "Press 'Check My IP & Location'";
static char g_pub_isp[96] = "";
static char g_last_tun[128] = "";

static int g_tab = 0;
static int g_sel_dash = 0;
static int g_sel_prof = 0;
static int g_scroll_prof = 0;
static int g_sel_srv = 0;
static int g_scroll_srv = 0;
static int g_srv_filter = 0;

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

static void trim_str(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = '\0';
}

static void refresh_plugin_status(void) {
    g_plugin_installed = file_exists(PLUGIN_DST);
    g_tai_registered = false;
    char *txt = read_text_file(TAI_CFG, NULL);
    if (txt) {
        if (strstr(txt, "vitavpn.suprx") != NULL) g_tai_registered = true;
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
    char ts_ip[48] = "192.168.1.100", ts_port[12] = "1055", c_ip[48] = "192.168.1.100", c_port[12] = "1080";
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
            if (strcmp(line, "ts_ip") == 0) snprintf(ts_ip, sizeof(ts_ip), "%.47s", eq + 1);
            else if (strcmp(line, "ts_port") == 0) snprintf(ts_port, sizeof(ts_port), "%.11s", eq + 1);
            else if (strcmp(line, "custom_ip") == 0) snprintf(c_ip, sizeof(c_ip), "%.47s", eq + 1);
            else if (strcmp(line, "custom_port") == 0) snprintf(c_port, sizeof(c_port), "%.11s", eq + 1);
        }
        free(old);
    }
    int plug_mode = (g_cfg.mode == 1) ? 1 : 0;
    char out[1024];
    snprintf(out, sizeof(out),
        "enabled=%d\nprovider=1\nmode=%d\nbypass_lan=%d\nscope_vfin_only=0\n"
        "server_ip=%s\nserver_port=%d\nts_ip=%s\nts_port=%s\n"
        "pv_ip=%s\npv_port=%d\npv_mode=%d\ncustom_ip=%s\ncustom_port=%s\n"
        "username=%s\npassword=%s\nwg_pubkey=%s\nwg_address=%s\nprofile_name=ProtonVPN-%s\n",
        g_cfg.enabled, plug_mode, g_cfg.bypass_lan,
        g_cfg.server_ip, g_cfg.server_port, ts_ip, ts_port,
        g_cfg.server_ip, g_cfg.server_port, plug_mode, c_ip, c_port,
        g_cfg.username, g_cfg.password,
        g_cfg.wg_pubkey, g_cfg.wg_address,
        g_cfg.active_region[0] ? g_cfg.active_region : "Custom");
    write_text_file(VPN_CFG_PATH, out);
}

static void cfg_defaults(void) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    g_cfg.mode = 0;
    g_cfg.bypass_lan = 1;
    snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "192.168.1.100");
    g_cfg.server_port = 1080;
    snprintf(g_cfg.active_profile, sizeof(g_cfg.active_profile), "(manual)");
    snprintf(g_cfg.active_region, sizeof(g_cfg.active_region), "CH#1");
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(PV_DIR, 0777);
    sceIoMkdir(PV_PROF_DIR, 0777);
    char out[768];
    snprintf(out, sizeof(out),
        "enabled=%d\nmode=%d\nbypass_lan=%d\nserver_ip=%s\nserver_port=%d\n"
        "username=%s\npassword=%s\nactive_profile=%s\nwg_pubkey=%s\nwg_address=%s\nactive_region=%s\n",
        g_cfg.enabled, g_cfg.mode, g_cfg.bypass_lan, g_cfg.server_ip, g_cfg.server_port,
        g_cfg.username, g_cfg.password, g_cfg.active_profile, g_cfg.wg_pubkey, g_cfg.wg_address, g_cfg.active_region);
    write_text_file(PV_CFG_PATH, out);
    sync_vitavpn_ini();
}

static void cfg_load(void) {
    cfg_defaults();
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(PV_DIR, 0777);
    sceIoMkdir(PV_PROF_DIR, 0777);
    if (!file_exists(PV_PROF_DIR "/example-proton-wg.conf")) {
        write_text_file(PV_PROF_DIR "/example-proton-wg.conf",
            "[Interface]\n# Download real ProtonVPN WireGuard .conf from account.protonvpn.com/downloads\n"
            "PrivateKey = REPLACE_WITH_YOUR_PROTON_PRIVATE_KEY\n"
            "Address = 10.2.0.2/32\nDNS = 10.2.0.1\n\n"
            "[Peer]\nPublicKey = REPLACE_WITH_SERVER_PUBLIC_KEY\n"
            "AllowedIPs = 0.0.0.0/0\nEndpoint = 185.159.157.1:51820\n");
    }
    char *txt = read_text_file(PV_CFG_PATH, NULL);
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
        else if (strcmp(k, "mode") == 0) g_cfg.mode = atoi(v);
        else if (strcmp(k, "bypass_lan") == 0) g_cfg.bypass_lan = atoi(v);
        else if (strcmp(k, "server_ip") == 0) snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%.47s", v);
        else if (strcmp(k, "server_port") == 0) g_cfg.server_port = atoi(v);
        else if (strcmp(k, "username") == 0) snprintf(g_cfg.username, sizeof(g_cfg.username), "%.63s", v);
        else if (strcmp(k, "password") == 0) snprintf(g_cfg.password, sizeof(g_cfg.password), "%.63s", v);
        else if (strcmp(k, "active_profile") == 0) snprintf(g_cfg.active_profile, sizeof(g_cfg.active_profile), "%.63s", v);
        else if (strcmp(k, "wg_pubkey") == 0) snprintf(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), "%.63s", v);
        else if (strcmp(k, "wg_address") == 0) snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "%.47s", v);
        else if (strcmp(k, "active_region") == 0) snprintf(g_cfg.active_region, sizeof(g_cfg.active_region), "%.31s", v);
    }
    free(txt);
}

static void init_builtin_servers(void) {
    const ProtonServer defs[] = {
        { "NL-FREE#1", "NL", "Amsterdam", "185.159.157.1", 0, 34, 0, -2 },
        { "NL-FREE#2", "NL", "Amsterdam", "185.159.157.2", 0, 41, 0, -2 },
        { "US-FREE#1", "US", "New York", "149.40.48.10", 0, 48, 0, -2 },
        { "JP-FREE#1", "JP", "Tokyo", "138.199.21.150", 0, 39, 0, -2 },
        { "RO-FREE#1", "RO", "Bucharest", "146.70.119.2", 0, 28, 0, -2 },
        { "PL-FREE#1", "PL", "Warsaw", "146.70.130.2", 0, 31, 0, -2 },
        { "FR#12",     "FR", "Paris", "185.159.156.10", 2, 22, 0, -2 },
        { "FR#45",     "FR", "Marseille", "146.70.129.2", 2, 19, 0, -2 },
        { "CH#1",      "CH", "Zurich", "185.159.157.10", 2, 18, 0, -2 },
        { "CH-FR#1",   "FR", "SecureCore CH->FR", "185.159.156.20", 2, 15, 1, -2 },
        { "CH-US#1",   "US", "SecureCore CH->US", "149.40.48.20", 2, 24, 1, -2 },
        { "DE#18",     "DE", "Frankfurt", "146.70.137.2", 2, 27, 0, -2 },
        { "UK#21",     "UK", "London", "146.70.134.2", 2, 29, 0, -2 },
        { "CA#14",     "CA", "Montreal", "146.70.141.2", 2, 26, 0, -2 },
        { "SE#11",     "SE", "Stockholm", "185.159.158.10", 2, 17, 0, -2 },
        { "SG#8",      "SG", "Singapore", "146.70.149.2", 2, 33, 0, -2 }
    };
    g_srv_count = (int)(sizeof(defs) / sizeof(defs[0]));
    for (int i = 0; i < g_srv_count; i++) g_srvs[i] = defs[i];
}

static void parse_profile_file(const char *path, ProtonProfile *out) {
    char *txt = read_text_file(path, NULL);
    if (!txt) return;
    char *p = txt;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        trim_str(line);
        if (!line[0] || line[0] == '#' || line[0] == ';') continue;
        if (out->is_ovpn) {
            if (strncmp(line, "remote ", 7) == 0) {
                char ip[48] = {0};
                int port = 1194;
                if (sscanf(line + 7, "%47s %d", ip, &port) >= 1) {
                    snprintf(out->endpoint_ip, sizeof(out->endpoint_ip), "%.47s", ip);
                    out->endpoint_port = port;
                }
            }
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line, *v = eq + 1;
        trim_str(k);
        trim_str(v);
        if (strcmp(k, "Address") == 0) snprintf(out->address, sizeof(out->address), "%.47s", v);
        else if (strcmp(k, "PublicKey") == 0) snprintf(out->pubkey, sizeof(out->pubkey), "%.63s", v);
        else if (strcmp(k, "Endpoint") == 0) {
            char *colon = strrchr(v, ':');
            if (colon) {
                *colon = '\0';
                snprintf(out->endpoint_ip, sizeof(out->endpoint_ip), "%.47s", v);
                out->endpoint_port = atoi(colon + 1);
            } else {
                snprintf(out->endpoint_ip, sizeof(out->endpoint_ip), "%.47s", v);
                out->endpoint_port = 51820;
            }
        }
    }
    free(txt);
}

static void scan_profiles(void) {
    g_prof_count = 0;
    SceUID dfd = sceIoDopen(PV_PROF_DIR);
    if (dfd < 0) return;
    SceIoDirent ent;
    while (g_prof_count < MAX_PROFILES) {
        memset(&ent, 0, sizeof(ent));
        if (sceIoDread(dfd, &ent) <= 0) break;
        if (SCE_S_ISDIR(ent.d_stat.st_mode)) continue;
        size_t nl = strlen(ent.d_name);
        bool is_conf = (nl > 5 && strcmp(ent.d_name + nl - 5, ".conf") == 0);
        bool is_ovpn = (nl > 5 && strcmp(ent.d_name + nl - 5, ".ovpn") == 0);
        if (!is_conf && !is_ovpn) continue;
        ProtonProfile *pr = &g_profs[g_prof_count++];
        memset(pr, 0, sizeof(*pr));
        snprintf(pr->filename, sizeof(pr->filename), "%.63s", ent.d_name);
        pr->is_ovpn = is_ovpn ? 1 : 0;
        char full[256];
        snprintf(full, sizeof(full), "%s/%s", PV_PROF_DIR, ent.d_name);
        parse_profile_file(full, pr);
    }
    sceIoDclose(dfd);
    if (g_sel_prof >= g_prof_count) g_sel_prof = g_prof_count > 0 ? g_prof_count - 1 : 0;
}

static bool install_tai_plugin(void) {
    sceIoMkdir("ur0:tai", 0777);
    if (!copy_file_bin(PLUGIN_SRC, PLUGIN_DST)) {
        set_status(0xFF7075FF, "Failed to write ur0:tai/vitavpn.suprx");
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
    if (ok) set_status(0xFF85E8A8, "Installed VitaVPN + Settings->Network->VPN! Press START to reboot.");
    else set_status(0xFF7075FF, "Error writing ur0:tai/config.txt");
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
    set_status(0xFFD8B0FF, "Uninstalled VitaVPN + Settings VPN plugin from ur0:tai/");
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

static void check_public_ip(void) {
    set_status(0xFFD8B5FF, "Checking public IP & geo-location...");
    CURL *c = curl_easy_init();
    if (!c) return;
    MemBuf mb = {0};
    curl_easy_setopt(c, CURLOPT_URL, "http://ip-api.com/json/?fields=status,country,countryCode,city,isp,query");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &mb);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 10L);
    if (g_cfg.enabled && g_cfg.mode != 2 && g_cfg.server_ip[0] && g_cfg.server_port > 0) {
        char purl[96];
        snprintf(purl, sizeof(purl), "%s://%s:%d",
            (g_cfg.mode == 1) ? "http" : "socks5h", g_cfg.server_ip, g_cfg.server_port);
        curl_easy_setopt(c, CURLOPT_PROXY, purl);
        if (g_cfg.username[0]) {
            char up[144];
            snprintf(up, sizeof(up), "%s:%s", g_cfg.username, g_cfg.password);
            curl_easy_setopt(c, CURLOPT_PROXYUSERPWD, up);
        }
    }
    CURLcode res = curl_easy_perform(c);
    curl_easy_cleanup(c);
    if (res != CURLE_OK || !mb.data) {
        set_status(0xFF7075FF, "IP check failed: %s", curl_easy_strerror(res));
        free(mb.data);
        return;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) { set_status(0xFF7075FF, "Invalid IP API response"); return; }
    const cJSON *q = cJSON_GetObjectItemCaseSensitive(root, "query");
    const cJSON *co = cJSON_GetObjectItemCaseSensitive(root, "country");
    const cJSON *cc = cJSON_GetObjectItemCaseSensitive(root, "countryCode");
    const cJSON *ct = cJSON_GetObjectItemCaseSensitive(root, "city");
    const cJSON *isp = cJSON_GetObjectItemCaseSensitive(root, "isp");
    if (cJSON_IsString(q)) snprintf(g_pub_ip, sizeof(g_pub_ip), "%.63s", q->valuestring);
    snprintf(g_pub_geo, sizeof(g_pub_geo), "%s (%s) - %s",
        cJSON_IsString(co) ? co->valuestring : "?",
        cJSON_IsString(cc) ? cc->valuestring : "?",
        cJSON_IsString(ct) ? ct->valuestring : "?");
    if (cJSON_IsString(isp)) snprintf(g_pub_isp, sizeof(g_pub_isp), "%.95s", isp->valuestring);
    cJSON_Delete(root);
    set_status(0xFF85E8A8, "Public IP: %s | %s", g_pub_ip, g_pub_geo);
}

static int probe_endpoint_ms(const char *ip, int port, bool udp_mode) {
    int stype = udp_mode ? SCE_NET_SOCK_DGRAM : SCE_NET_SOCK_STREAM;
    int s = sceNetSocket("pv_probe", SCE_NET_AF_INET, stype, 0);
    if (s < 0) return -1;
    int tmo = 2500000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)port);
    if (sceNetInetPton(SCE_NET_AF_INET, ip, &sa.sin_addr) != 1) {
        sceNetSocketClose(s);
        return -1;
    }
    uint64_t t0 = sceKernelGetProcessTimeWide();
    int rc = sceNetConnect(s, (SceNetSockaddr *)&sa, sizeof(sa));
    if (rc >= 0 && udp_mode) {
        uint8_t wg_init[148];
        memset(wg_init, 0, sizeof(wg_init));
        wg_init[0] = 0x01;
        rc = sceNetSend(s, wg_init, sizeof(wg_init), 0);
    }
    uint64_t t1 = sceKernelGetProcessTimeWide();
    sceNetSocketClose(s);
    if (rc < 0) return -1;
    return (int)((t1 - t0) / 1000ULL);
}

static void sync_proton_live_api(void) {
    char *txt = read_text_file(PV_API_PATH, NULL);
    if (!txt) {
        write_text_file(PV_API_PATH,
            "uid=YOUR_PROTON_SESSION_UID\ntoken=YOUR_PROTON_BEARER_TOKEN\n");
        set_status(0xFFD8B5FF, "Created ux0:data/VitaProton/proton_api.ini - fill uid & token for live Proton API sync!");
        return;
    }
    char uid[96] = {0}, tok[160] = {0};
    char *p = txt;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        if (strcmp(line, "uid") == 0) snprintf(uid, sizeof(uid), "%.95s", eq + 1);
        else if (strcmp(line, "token") == 0) snprintf(tok, sizeof(tok), "%.159s", eq + 1);
    }
    free(txt);
    if (!uid[0] || !tok[0] || strncmp(uid, "YOUR_", 5) == 0) {
        set_status(0xFFD8B5FF, "Fill uid & token in ux0:data/VitaProton/proton_api.ini to pull live Proton logicals");
        return;
    }
    CURL *c = curl_easy_init();
    if (!c) return;
    MemBuf mb = {0};
    struct curl_slist *hdrs = NULL;
    char h1[128], h2[200];
    snprintf(h1, sizeof(h1), "x-pm-uid: %s", uid);
    snprintf(h2, sizeof(h2), "Authorization: Bearer %s", tok);
    hdrs = curl_slist_append(hdrs, "x-pm-appversion: Other");
    hdrs = curl_slist_append(hdrs, "Accept: application/vnd.protonmail.v1+json");
    hdrs = curl_slist_append(hdrs, h1);
    hdrs = curl_slist_append(hdrs, h2);
    curl_easy_setopt(c, CURLOPT_URL, "https://vpn-api.proton.me/vpn/logicals");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &mb);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 12L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    if (res == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);
    if (res != CURLE_OK || code != 200 || !mb.data) {
        set_status(0xFF7075FF, "Proton API sync failed (HTTP %ld)", code);
        free(mb.data);
        return;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) { set_status(0xFF7075FF, "Invalid Proton JSON"); return; }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "LogicalServers");
    int cnt = 0;
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, arr) {
        if (cnt >= MAX_SERVERS) break;
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "Name");
        const cJSON *ec = cJSON_GetObjectItemCaseSensitive(it, "ExitCountry");
        const cJSON *ct = cJSON_GetObjectItemCaseSensitive(it, "City");
        const cJSON *tr = cJSON_GetObjectItemCaseSensitive(it, "Tier");
        const cJSON *ld = cJSON_GetObjectItemCaseSensitive(it, "Load");
        const cJSON *ft = cJSON_GetObjectItemCaseSensitive(it, "Features");
        const cJSON *srvs = cJSON_GetObjectItemCaseSensitive(it, "Servers");
        const cJSON *s0 = cJSON_IsArray(srvs) ? cJSON_GetArrayItem(srvs, 0) : NULL;
        const cJSON *eip = s0 ? cJSON_GetObjectItemCaseSensitive(s0, "EntryIP") : NULL;
        if (!cJSON_IsString(nm)) continue;
        ProtonServer *sv = &g_srvs[cnt++];
        memset(sv, 0, sizeof(*sv));
        snprintf(sv->name, sizeof(sv->name), "%.31s", nm->valuestring);
        if (cJSON_IsString(ec)) snprintf(sv->country, sizeof(sv->country), "%.7s", ec->valuestring);
        if (cJSON_IsString(ct)) snprintf(sv->city, sizeof(sv->city), "%.31s", ct->valuestring);
        if (cJSON_IsString(eip)) snprintf(sv->entry_ip, sizeof(sv->entry_ip), "%.31s", eip->valuestring);
        sv->tier = cJSON_IsNumber(tr) ? tr->valueint : 0;
        sv->load = cJSON_IsNumber(ld) ? ld->valueint : 0;
        sv->secure_core = (cJSON_IsNumber(ft) && (ft->valueint & 1)) ? 1 : 0;
        sv->ping_ms = -2;
    }
    cJSON_Delete(root);
    if (cnt > 0) {
        g_srv_count = cnt;
        g_sel_srv = 0;
        g_scroll_srv = 0;
        set_status(0xFF85E8A8, "Synced %d live ProtonVPN logical servers!", g_srv_count);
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

static void draw_proton_logo(float cx, float cy, float s, bool connected) {
    uint32_t c1 = connected ? RGBA8(30, 185, 138, 255) : RGBA8(116, 78, 255, 255);
    uint32_t c2 = connected ? RGBA8(120, 245, 200, 255) : RGBA8(186, 154, 255, 255);
    vita2d_draw_fill_circle(cx, cy, s, RGBA8(36, 28, 66, 230));
    vita2d_draw_line(cx - s * 0.55f, cy - s * 0.40f, cx + s * 0.55f, cy - s * 0.40f, c2);
    vita2d_draw_line(cx - s * 0.55f, cy - s * 0.40f, cx, cy + s * 0.58f, c1);
    vita2d_draw_line(cx + s * 0.55f, cy - s * 0.40f, cx, cy + s * 0.58f, c2);
    vita2d_draw_fill_circle(cx, cy - s * 0.05f, s * 0.24f, c1);
}

static void draw_bg(float t) {
    for (int y = 0; y < SCREEN_H; y += 8) {
        float p = (float)y / (float)SCREEN_H;
        uint8_t r = (uint8_t)(30 - p * 12);
        uint8_t g = (uint8_t)(22 - p * 9);
        uint8_t b = (uint8_t)(52 - p * 20);
        vita2d_draw_rectangle(0, (float)y, SCREEN_W, 8, RGBA8(r, g, b, 255));
    }
    float pulse = 0.5f + 0.5f * sinf(t * 2.2f);
    uint32_t glow = g_cfg.enabled ? RGBA8(30, 185, 138, (uint8_t)(18 + pulse * 20))
                                  : RGBA8(110, 72, 255, (uint8_t)(18 + pulse * 18));
    vita2d_draw_fill_circle(780.0f, 265.0f, 165.0f + pulse * 14.0f, glow);
    vita2d_draw_fill_circle(780.0f, 265.0f, 110.0f + pulse * 8.0f, glow);
}

static void draw_header(void) {
    vita2d_draw_rectangle(0, 0, SCREEN_W, 64, RGBA8(18, 14, 34, 235));
    vita2d_draw_rectangle(0, 64, SCREEN_W, 2, g_cfg.enabled ? RGBA8(35, 195, 145, 190) : RGBA8(120, 82, 255, 170));
    draw_proton_logo(36.0f, 32.0f, 20.0f, g_cfg.enabled != 0);
    vita2d_font_draw_text(g_f_bold, 66, 36, 0xFFFFFFFF, 24, "VitaProton");
    vita2d_font_draw_text(g_f_reg, 66, 54, 0xFFC5B8E8, 13, "ProtonVPN Client for PS Vita");

    const char *tabs[4] = { "Quick Connect", ".conf / .ovpn", "Proton Servers", "Setup Guide" };
    float tx = 286.0f;
    for (int i = 0; i < 4; i++) {
        float w = 136.0f;
        uint32_t bg = (g_tab == i) ? RGBA8(109, 74, 255, 230) : RGBA8(34, 27, 62, 185);
        vita2d_draw_rectangle(tx, 16, w, 34, bg);
        vita2d_font_draw_text(g_f_bold, (int)(tx + 10), 38, (g_tab == i) ? 0xFFFFFFFF : 0xFFB8AAD8, 15, tabs[i]);
        tx += w + 8.0f;
    }

    uint32_t pill = g_cfg.enabled ? RGBA8(28, 168, 128, 235) : RGBA8(115, 45, 78, 225);
    vita2d_draw_rectangle(862, 16, 86, 34, pill);
    vita2d_font_draw_text(g_f_bold, 872, 38, 0xFFFFFFFF, 13, g_cfg.enabled ? "SECURE" : "OFF");
}

static void render_dashboard(void) {
    const char *mode_s = (g_cfg.mode == 0) ? "SOCKS5 Bridge (Gluetun / PC)" :
                         (g_cfg.mode == 1) ? "HTTP CONNECT Proxy" : "WireGuard .conf Endpoint";
    char port_s[16];
    snprintf(port_s, sizeof(port_s), "%d", g_cfg.server_port);
    char auth_s[80];
    if (g_cfg.username[0]) snprintf(auth_s, sizeof(auth_s), "%.40s / ****", g_cfg.username);
    else snprintf(auth_s, sizeof(auth_s), "(none)");

    const char *labels[9] = {
        "ProtonVPN Protection",
        "Connection Mode",
        "Gateway / Endpoint IP",
        "Gateway / Endpoint Port",
        "Auth Username",
        "Auth Password",
        "Check My IP & Location",
        g_plugin_installed ? "Reinstall vitavpn.suprx" : "Install vitavpn.suprx",
        "Uninstall vitavpn.suprx"
    };
    const char *vals[9] = {
        g_cfg.enabled ? "PROTECTED (ON)" : "UNPROTECTED (OFF)",
        mode_s,
        g_cfg.server_ip,
        port_s,
        g_cfg.username[0] ? g_cfg.username : "(none)",
        auth_s,
        "Verify IP & Country live",
        g_tai_registered ? "Registered in ur0:tai/config.txt" : "Not registered yet",
        "Remove plugin from ur0:tai/"
    };

    float y = 84.0f;
    for (int i = 0; i < 9; i++) {
        bool sel = (i == g_sel_dash);
        uint32_t bg = sel ? RGBA8(105, 70, 240, 215) : RGBA8(26, 20, 48, 180);
        vita2d_draw_rectangle(24, y, 588, 38, bg);
        if (sel) vita2d_draw_rectangle(24, y, 5, 38, g_cfg.enabled ? RGBA8(45, 225, 165, 255) : RGBA8(185, 145, 255, 255));
        vita2d_font_draw_text(g_f_bold, 38, (int)(y + 24), 0xFFFFFFFF, 16, labels[i]);
        uint32_t vc = 0xFFE2D8FF;
        if (i == 0) vc = g_cfg.enabled ? 0xFF85E8A8 : 0xFF8590FF;
        vita2d_font_draw_text(g_f_reg, 260, (int)(y + 24), vc, 15, vals[i]);
        y += 42.0f;
    }

    vita2d_draw_rectangle(630, 84, 306, 374, RGBA8(22, 17, 42, 215));
    vita2d_draw_rectangle(630, 84, 306, 3, g_cfg.enabled ? RGBA8(35, 195, 145, 220) : RGBA8(130, 92, 255, 220));
    draw_proton_logo(783.0f, 140.0f, 34.0f, g_cfg.enabled != 0);
    vita2d_font_draw_text(g_f_bold, 712, 196, g_cfg.enabled ? 0xFF85E8A8 : 0xFFC5B0FF, 18,
        g_cfg.enabled ? "PROTECTED" : "NOT PROTECTED");
    vita2d_font_draw_textf(g_f_reg, 646, 226, 0xFFE2D8FF, 14, "Region: %s", g_cfg.active_region);
    vita2d_font_draw_textf(g_f_reg, 646, 248, 0xFFE2D8FF, 14, "Profile: %s", g_cfg.active_profile);
    vita2d_font_draw_text(g_f_reg, 646, 278, 0xFFB0A0D8, 13, "Detected Public IP:");
    vita2d_font_draw_text(g_f_bold, 646, 298, 0xFF85E8A8, 16, g_pub_ip);
    vita2d_font_draw_text(g_f_reg, 646, 320, 0xFFFFFFFF, 14, g_pub_geo);
    if (g_pub_isp[0]) vita2d_font_draw_text(g_f_reg, 646, 340, 0xFFB8A8D8, 13, g_pub_isp);
    vita2d_font_draw_textf(g_f_reg, 646, 372, g_plugin_installed ? 0xFF85E8A8 : 0xFF7580FF, 14,
        "taiHEN: %s", (g_plugin_installed && g_tai_registered) ? "Installed & Active" : "Not installed");
    vita2d_font_draw_text(g_f_reg, 646, 396, 0xFFB0A0D8, 13, "Last Tunneled:");
    vita2d_font_draw_text(g_f_reg, 646, 414, 0xFFFFFFFF, 13, g_last_tun[0] ? g_last_tun : "(none yet)");
    vita2d_font_draw_text(g_f_bold, 646, 444, 0xFFC5B0FF, 14, "START: Reboot PS Vita");
}

static void render_profiles(void) {
    vita2d_draw_rectangle(24, 80, 912, 34, RGBA8(24, 18, 46, 220));
    vita2d_font_draw_text(g_f_bold, 38, 102, 0xFFD0B8FF, 15, "Proton Profile File (.conf / .ovpn)");
    vita2d_font_draw_text(g_f_bold, 410, 102, 0xFFD0B8FF, 15, "Type");
    vita2d_font_draw_text(g_f_bold, 510, 102, 0xFFD0B8FF, 15, "Endpoint");
    vita2d_font_draw_text(g_f_bold, 740, 102, 0xFFD0B8FF, 15, "Tunnel Addr");

    if (g_prof_count == 0) {
        vita2d_draw_rectangle(24, 126, 912, 96, RGBA8(26, 20, 48, 190));
        vita2d_font_draw_text(g_f_bold, 44, 162, 0xFFFFFFFF, 17, "Drop ProtonVPN .conf or .ovpn files in ux0:data/VitaProton/profiles/");
        vita2d_font_draw_text(g_f_reg, 44, 192, 0xFFC8B8E8, 15, "Press TRIANGLE to rescan folder.");
        return;
    }

    int vis = 8;
    float y = 120.0f;
    for (int i = 0; i < vis && (g_scroll_prof + i) < g_prof_count; i++) {
        int idx = g_scroll_prof + i;
        ProtonProfile *pr = &g_profs[idx];
        bool sel = (idx == g_sel_prof);
        vita2d_draw_rectangle(24, y, 912, 38, sel ? RGBA8(105, 70, 240, 215) : RGBA8(26, 20, 48, 175));
        if (sel) vita2d_draw_rectangle(24, y, 5, 38, RGBA8(45, 225, 165, 255));
        vita2d_font_draw_text(g_f_bold, 38, (int)(y + 24), 0xFFFFFFFF, 15, pr->filename);
        vita2d_font_draw_text(g_f_reg, 410, (int)(y + 24), pr->is_ovpn ? 0xFF70D8FF : 0xFF85E8A8, 14,
            pr->is_ovpn ? "OpenVPN" : "WireGuard");
        char ep[64];
        snprintf(ep, sizeof(ep), "%s:%d", pr->endpoint_ip[0] ? pr->endpoint_ip : "?", pr->endpoint_port);
        vita2d_font_draw_text(g_f_reg, 510, (int)(y + 24), 0xFFE2D8FF, 14, ep);
        vita2d_font_draw_text(g_f_reg, 740, (int)(y + 24), 0xFFB8A8D8, 14, pr->address[0] ? pr->address : "-");
        y += 42.0f;
    }
}

static bool server_matches_filter(const ProtonServer *sv) {
    if (g_srv_filter == 1) return sv->tier == 0;
    if (g_srv_filter == 2) return sv->tier > 0;
    if (g_srv_filter == 3) return sv->secure_core != 0;
    return true;
}

static void render_servers(void) {
    const char *fnames[4] = { "ALL", "FREE", "PLUS", "SECURE CORE" };
    vita2d_draw_rectangle(24, 80, 912, 34, RGBA8(24, 18, 46, 220));
    vita2d_font_draw_textf(g_f_bold, 38, 102, 0xFFD0B8FF, 15, "Server [%s]", fnames[g_srv_filter]);
    vita2d_font_draw_text(g_f_bold, 220, 102, 0xFFD0B8FF, 15, "Country / City");
    vita2d_font_draw_text(g_f_bold, 490, 102, 0xFFD0B8FF, 15, "Tier");
    vita2d_font_draw_text(g_f_bold, 590, 102, 0xFFD0B8FF, 15, "Load");
    vita2d_font_draw_text(g_f_bold, 700, 102, 0xFFD0B8FF, 15, "Entry IP / Ping");

    int shown_idx[MAX_SERVERS];
    int shown_n = 0;
    for (int i = 0; i < g_srv_count; i++) {
        if (server_matches_filter(&g_srvs[i])) shown_idx[shown_n++] = i;
    }
    if (g_sel_srv >= shown_n) g_sel_srv = shown_n > 0 ? shown_n - 1 : 0;
    if (g_scroll_srv > g_sel_srv) g_scroll_srv = g_sel_srv;

    int vis = 8;
    float y = 120.0f;
    for (int i = 0; i < vis && (g_scroll_srv + i) < shown_n; i++) {
        int idx = shown_idx[g_scroll_srv + i];
        ProtonServer *sv = &g_srvs[idx];
        bool sel = ((g_scroll_srv + i) == g_sel_srv);
        vita2d_draw_rectangle(24, y, 912, 38, sel ? RGBA8(105, 70, 240, 215) : RGBA8(26, 20, 48, 175));
        if (sel) vita2d_draw_rectangle(24, y, 5, 38, RGBA8(45, 225, 165, 255));
        vita2d_font_draw_text(g_f_bold, 38, (int)(y + 24), 0xFFFFFFFF, 15, sv->name);
        vita2d_font_draw_textf(g_f_reg, 220, (int)(y + 24), 0xFFE2D8FF, 14, "%s - %s", sv->country, sv->city);
        vita2d_font_draw_text(g_f_bold, 490, (int)(y + 24), sv->tier == 0 ? 0xFF85E8A8 : 0xFFD5A8FF, 14,
            sv->secure_core ? "SC+" : (sv->tier == 0 ? "FREE" : "PLUS"));
        uint32_t lc = (sv->load < 45) ? 0xFF85E8A8 : (sv->load < 75 ? 0xFF60E0FF : 0xFF7075FF);
        vita2d_font_draw_textf(g_f_bold, 590, (int)(y + 24), lc, 14, "%d%%", sv->load);
        if (sv->ping_ms >= 0) {
            vita2d_font_draw_textf(g_f_bold, 700, (int)(y + 24), 0xFF85E8A8, 14, "%d ms (%s)", sv->ping_ms, sv->entry_ip);
        } else {
            vita2d_font_draw_text(g_f_reg, 700, (int)(y + 24), 0xFFB8A8D8, 14, sv->entry_ip);
        }
        y += 42.0f;
    }
}

static void render_guide(void) {
    vita2d_draw_rectangle(24, 84, 912, 370, RGBA8(22, 17, 42, 215));
    vita2d_draw_rectangle(24, 84, 912, 3, RGBA8(120, 82, 255, 210));
    vita2d_font_draw_text(g_f_bold, 44, 118, 0xFFD0B8FF, 20, "How to Route PS Vita Through ProtonVPN");
    vita2d_font_draw_text(g_f_reg, 44, 152, 0xFFFFFFFF, 15, "Option A (Recommended - Full ProtonVPN Encryption via Gluetun on PC/Pi/NAS):");
    vita2d_draw_rectangle(44, 170, 872, 62, RGBA8(10, 8, 22, 235));
    vita2d_font_draw_text(g_f_bold, 56, 196, 0xFF85E8A8, 14, "docker run -d --cap-add=NET_ADMIN -p 8888:8888 -e VPN_SERVICE_PROVIDER=protonvpn");
    vita2d_font_draw_text(g_f_bold, 56, 218, 0xFF85E8A8, 14, "  -e VPN_TYPE=wireguard -e WIREGUARD_PRIVATE_KEY=... -e HTTPPROXY=on qmcgaw/gluetun");
    vita2d_font_draw_text(g_f_reg, 44, 258, 0xFFE2D8FF, 15, "Then set Mode = HTTP CONNECT Proxy, IP = your PC LAN IP, Port = 8888, install vitavpn.suprx.");
    vita2d_font_draw_text(g_f_reg, 44, 294, 0xFFFFFFFF, 15, "Option B (Direct ProtonVPN .conf / .ovpn Profile Import):");
    vita2d_font_draw_text(g_f_reg, 44, 320, 0xFFD0C0F0, 15, "Download WireGuard (.conf) or OpenVPN (.ovpn) files from account.protonvpn.com/downloads");
    vita2d_font_draw_text(g_f_reg, 44, 344, 0xFFD0C0F0, 15, "and place them in ux0:data/VitaProton/profiles/ to import & probe endpoints directly.");
    vita2d_font_draw_text(g_f_reg, 44, 382, 0xFF85E8A8, 14, "Use 'Check My IP & Location' on Quick Connect to verify your PS Vita's ProtonVPN Exit IP!");
}

static void draw_footer(void) {
    vita2d_draw_rectangle(0, 470, SCREEN_W, 34, RGBA8(18, 13, 34, 240));
    vita2d_font_draw_text(g_f_reg, 20, 492, g_status_col, 15, g_status);
    vita2d_draw_rectangle(0, 504, SCREEN_W, 40, RGBA8(10, 8, 20, 248));
    if (g_tab == 0) {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFFD0B8FF, 14, "L/R: Tabs   D-Pad: Move   X: Toggle/Edit   START: Reboot   SELECT: Exit");
    } else if (g_tab == 1) {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFFD0B8FF, 14, "L/R: Tabs   X: Activate Profile   SQUARE: Probe Endpoint   TRIANGLE: Rescan");
    } else if (g_tab == 2) {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFFD0B8FF, 14, "L/R: Tabs   X: Select & Ping   SQUARE: Filter (ALL/FREE/PLUS/SC)   TRIANGLE: Live API");
    } else {
        vita2d_font_draw_text(g_f_bold, 20, 529, 0xFFD0B8FF, 14, "L/R: Tabs   START: Reboot Vita   SELECT: Exit");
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
    vita2d_set_clear_color(RGBA8(16, 12, 30, 255));
    vita2d_set_vblank_wait(1);
    g_f_reg = vita2d_load_font_file("app0:assets/fonts/xmb_regular.ttf");
    g_f_bold = vita2d_load_font_file("app0:assets/fonts/xmb_bold.ttf");
    if (!g_f_bold) g_f_bold = g_f_reg;

    cfg_load();
    init_builtin_servers();
    scan_profiles();
    refresh_plugin_status();

    SceCtrlData pad, prev;
    memset(&prev, 0, sizeof(prev));
    uint64_t t0 = sceKernelGetProcessTimeWide();
    bool running = true;

    while (running) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~prev.buttons;
        prev = pad;

        if (pressed & SCE_CTRL_LTRIGGER) g_tab = (g_tab + 3) % 4;
        if (pressed & SCE_CTRL_RTRIGGER) g_tab = (g_tab + 1) % 4;
        if (pressed & SCE_CTRL_SELECT) { running = false; break; }
        if (pressed & SCE_CTRL_START) { cfg_save(); scePowerRequestColdReset(); }

        if (g_tab == 0) {
            if (pressed & SCE_CTRL_UP) g_sel_dash = (g_sel_dash + 8) % 9;
            if (pressed & SCE_CTRL_DOWN) g_sel_dash = (g_sel_dash + 1) % 9;
            if (pressed & SCE_CTRL_CROSS) {
                if (g_sel_dash == 0) {
                    g_cfg.enabled = !g_cfg.enabled;
                    cfg_save();
                    set_status(g_cfg.enabled ? 0xFF85E8A8 : 0xFFC5B0FF,
                        g_cfg.enabled ? "ProtonVPN Protection ENABLED in ux0:data/VitaVPN/config.ini" : "ProtonVPN Protection DISABLED");
                } else if (g_sel_dash == 1) {
                    g_cfg.mode = (g_cfg.mode + 1) % 3;
                    if (g_cfg.mode == 1 && g_cfg.server_port == 1080) g_cfg.server_port = 8888;
                    else if (g_cfg.mode == 0 && g_cfg.server_port == 8888) g_cfg.server_port = 1080;
                    cfg_save();
                } else if (g_sel_dash == 2) {
                    if (edit_text_ime("Proton Gateway / Endpoint IP", g_cfg.server_ip, sizeof(g_cfg.server_ip))) cfg_save();
                } else if (g_sel_dash == 3) {
                    char pb[16];
                    snprintf(pb, sizeof(pb), "%d", g_cfg.server_port);
                    if (edit_text_ime("Gateway / Endpoint Port", pb, sizeof(pb))) {
                        int v = atoi(pb);
                        if (v > 0 && v <= 65535) { g_cfg.server_port = v; cfg_save(); }
                    }
                } else if (g_sel_dash == 4) {
                    if (edit_text_ime("Proxy Auth Username (optional)", g_cfg.username, sizeof(g_cfg.username))) cfg_save();
                } else if (g_sel_dash == 5) {
                    if (edit_text_ime("Proxy Auth Password (optional)", g_cfg.password, sizeof(g_cfg.password))) cfg_save();
                } else if (g_sel_dash == 6) {
                    check_public_ip();
                } else if (g_sel_dash == 7) {
                    install_tai_plugin();
                } else if (g_sel_dash == 8) {
                    uninstall_tai_plugin();
                }
            }
        } else if (g_tab == 1) {
            if (pressed & SCE_CTRL_TRIANGLE) { scan_profiles(); set_status(0xFF85E8A8, "Found %d ProtonVPN profile(s)", g_prof_count); }
            if (g_prof_count > 0) {
                if (pressed & SCE_CTRL_UP && g_sel_prof > 0) {
                    g_sel_prof--;
                    if (g_sel_prof < g_scroll_prof) g_scroll_prof = g_sel_prof;
                }
                if (pressed & SCE_CTRL_DOWN && g_sel_prof + 1 < g_prof_count) {
                    g_sel_prof++;
                    if (g_sel_prof >= g_scroll_prof + 8) g_scroll_prof = g_sel_prof - 7;
                }
                if (pressed & SCE_CTRL_CROSS) {
                    ProtonProfile *pr = &g_profs[g_sel_prof];
                    if (pr->endpoint_ip[0]) snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%.47s", pr->endpoint_ip);
                    if (pr->endpoint_port > 0) g_cfg.server_port = pr->endpoint_port;
                    snprintf(g_cfg.active_profile, sizeof(g_cfg.active_profile), "%.63s", pr->filename);
                    snprintf(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), "%.63s", pr->pubkey);
                    snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "%.47s", pr->address);
                    g_cfg.mode = pr->is_ovpn ? 1 : 2;
                    cfg_save();
                    set_status(0xFF85E8A8, "Activated Proton profile %s (%s:%d)", pr->filename, g_cfg.server_ip, g_cfg.server_port);
                }
                if (pressed & SCE_CTRL_SQUARE) {
                    ProtonProfile *pr = &g_profs[g_sel_prof];
                    int ms = probe_endpoint_ms(pr->endpoint_ip, pr->endpoint_port > 0 ? pr->endpoint_port : 51820, !pr->is_ovpn);
                    if (ms >= 0) set_status(0xFF85E8A8, "Proton endpoint %s:%d reachable (%d ms)", pr->endpoint_ip, pr->endpoint_port, ms);
                    else set_status(0xFF7075FF, "Proton endpoint %s:%d unreachable", pr->endpoint_ip, pr->endpoint_port);
                }
            }
        } else if (g_tab == 2) {
            if (pressed & SCE_CTRL_SQUARE) { g_srv_filter = (g_srv_filter + 1) % 4; g_sel_srv = 0; g_scroll_srv = 0; }
            if (pressed & SCE_CTRL_TRIANGLE) sync_proton_live_api();
            int shown_idx[MAX_SERVERS];
            int shown_n = 0;
            for (int i = 0; i < g_srv_count; i++) if (server_matches_filter(&g_srvs[i])) shown_idx[shown_n++] = i;
            if (shown_n > 0) {
                if (pressed & SCE_CTRL_UP && g_sel_srv > 0) {
                    g_sel_srv--;
                    if (g_sel_srv < g_scroll_srv) g_scroll_srv = g_sel_srv;
                }
                if (pressed & SCE_CTRL_DOWN && g_sel_srv + 1 < shown_n) {
                    g_sel_srv++;
                    if (g_sel_srv >= g_scroll_srv + 8) g_scroll_srv = g_sel_srv - 7;
                }
                if (pressed & SCE_CTRL_CROSS) {
                    ProtonServer *sv = &g_srvs[shown_idx[g_sel_srv]];
                    snprintf(g_cfg.active_region, sizeof(g_cfg.active_region), "%.31s", sv->name);
                    sv->ping_ms = probe_endpoint_ms(sv->entry_ip, 443, false);
                    cfg_save();
                    if (sv->ping_ms >= 0) set_status(0xFF85E8A8, "Selected %s (%s) - TCP 443 ping: %d ms", sv->name, sv->city, sv->ping_ms);
                    else set_status(0xFFD8B5FF, "Selected %s (%s) - UDP 51820 endpoint %s", sv->name, sv->city, sv->entry_ip);
                }
            }
        }

        float t = (float)(sceKernelGetProcessTimeWide() - t0) * 1e-6f;
        vita2d_start_drawing();
        vita2d_clear_screen();
        draw_bg(t);
        draw_header();
        if (g_tab == 0) render_dashboard();
        else if (g_tab == 1) render_profiles();
        else if (g_tab == 2) render_servers();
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
