#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/libime.h>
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

unsigned int _newlib_heap_size_user = 48 * 1024 * 1024;
int sceUserMainThreadStackSize = 1 * 1024 * 1024;

#define SCREEN_W       960
#define SCREEN_H       544
#define VPN_DIR        "ux0:data/VitaVPN"
#define VPN_PROF_DIR   "ux0:data/VitaVPN/profiles"
#define VPN_CFG_PATH   "ux0:data/VitaVPN/config.ini"
#define VPN_LOG_PATH   "ux0:data/VitaVPN/last_tunnel.txt"
#define PLUGIN_SRC     "app0:/plugin/vitavpn.suprx"
#define PLUGIN_DST     "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC "app0:/plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG        "ur0:tai/config.txt"
#define TAI_BAK        "ur0:tai/config.txt.bak"
#define MAX_PROFILES   16

typedef struct {
    int  enabled;
    int  provider;
    int  mode;
    int  bypass_lan;
    int  scope_vfin_only;
    char server_ip[48];
    int  server_port;
    char ts_ip[48];
    int  ts_port;
    char pv_ip[48];
    int  pv_port;
    int  pv_mode;
    char custom_ip[48];
    int  custom_port;
    char username[64];
    char password[64];
    char wg_pubkey[64];
    char wg_address[32];
    char profile_name[64];
} VpnAppCfg;

static VpnAppCfg g_cfg;
static char      g_profiles[MAX_PROFILES][64];
static int       g_prof_cnt = 0;
static int       g_prof_idx = 0;
static char      g_status_msg[192] = "Select your active VPN service or open Advanced Options.";
static bool      g_status_err = false;
static char      g_last_tun[128] = "";
static bool      g_plugin_installed = false;
static bool      g_tai_registered = false;
static void     *g_net_mem = NULL;

static void utf8_to_utf16(const char *src, uint16_t *dst, size_t max_chars) {
    size_t i = 0;
    while (src && src[i] && i + 1 < max_chars) { dst[i] = (uint8_t)src[i]; i++; }
    dst[i] = 0;
}

static void utf16_to_utf8(const uint16_t *src, char *dst, size_t max_bytes) {
    size_t i = 0;
    while (src && src[i] && i + 1 < max_bytes) {
        dst[i] = (src[i] < 128) ? (char)src[i] : '?';
        i++;
    }
    dst[i] = '\0';
}

static bool run_ime(const char *title, char *buf, size_t buf_sz, bool is_pass) {
    static uint16_t title16[64];
    static uint16_t init16[128];
    static uint16_t out16[128];
    utf8_to_utf16(title, title16, 64);
    utf8_to_utf16(buf, init16, 128);
    memset(out16, 0, sizeof(out16));

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0x0001FFFF;
    param.languagesForced    = SCE_TRUE;
    param.type               = is_pass ? SCE_IME_TYPE_EXTENDED_NUMBER : SCE_IME_TYPE_BASIC_LATIN;
    param.option             = is_pass ? SCE_IME_OPTION_NO_ASSISTANCE : 0;
    param.title              = title16;
    param.maxTextLength      = (SceUInt32)(buf_sz > 120 ? 120 : buf_sz - 1);
    param.initialText        = init16;
    param.inputTextBuffer    = out16;
    if (is_pass) param.type  = SCE_IME_TYPE_BASIC_LATIN;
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

static char *trim_ws(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = '\0';
    return s;
}

static bool file_exists(const char *path) {
    SceIoStat st;
    return (sceIoGetstat(path, &st) >= 0);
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

static char *read_text_file(const char *path, size_t *out_len) {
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
    if (out_len) *out_len = (size_t)rd;
    return buf;
}

static bool write_text_file(const char *path, const char *txt) {
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return false;
    size_t n = strlen(txt);
    SceSSize wr = sceIoWrite(fd, txt, (SceSize)n);
    sceIoClose(fd);
    return (wr == (SceSSize)n);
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

static void sync_provider_to_active(void) {
    if (g_cfg.provider == 0) {
        g_cfg.mode = 0;
        snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%s", g_cfg.ts_ip);
        g_cfg.server_port = g_cfg.ts_port;
        snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Tailscale");
    } else if (g_cfg.provider == 1) {
        g_cfg.mode = g_cfg.pv_mode ? 1 : 0;
        snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%s", g_cfg.pv_ip);
        g_cfg.server_port = g_cfg.pv_port;
        snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "ProtonVPN");
    } else if (g_cfg.provider == 2) {
        g_cfg.mode = 0;
        snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%s", g_cfg.custom_ip);
        g_cfg.server_port = g_cfg.custom_port;
        snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Custom-SOCKS5");
    } else if (g_cfg.provider == 3) {
        g_cfg.mode = 1;
        snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%s", g_cfg.custom_ip);
        g_cfg.server_port = g_cfg.custom_port;
        snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Custom-HTTP");
    } else {
        g_cfg.mode = 2;
        snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%s", g_cfg.custom_ip);
        g_cfg.server_port = g_cfg.custom_port;
        snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "WireGuard");
    }
}

static void cfg_defaults(void) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    g_cfg.provider = 0;
    g_cfg.mode = 0;
    g_cfg.bypass_lan = 1;
    g_cfg.scope_vfin_only = 0;
    snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "192.168.1.100");
    g_cfg.ts_port = 1055;
    snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "192.168.1.100");
    g_cfg.pv_port = 8888;
    g_cfg.pv_mode = 1;
    snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "192.168.1.100");
    g_cfg.custom_port = 1080;
    sync_provider_to_active();
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    sceIoMkdir(VPN_PROF_DIR, 0777);
    char out[1280];
    snprintf(out, sizeof(out),
        "enabled=%d\nprovider=%d\nmode=%d\nbypass_lan=%d\nscope_vfin_only=%d\n"
        "server_ip=%s\nserver_port=%d\nts_ip=%s\nts_port=%d\n"
        "pv_ip=%s\npv_port=%d\npv_mode=%d\ncustom_ip=%s\ncustom_port=%d\n"
        "username=%s\npassword=%s\nwg_pubkey=%s\nwg_address=%s\nprofile_name=%s\n",
        g_cfg.enabled, g_cfg.provider, g_cfg.mode, g_cfg.bypass_lan, g_cfg.scope_vfin_only,
        g_cfg.server_ip, g_cfg.server_port, g_cfg.ts_ip, g_cfg.ts_port,
        g_cfg.pv_ip, g_cfg.pv_port, g_cfg.pv_mode, g_cfg.custom_ip, g_cfg.custom_port,
        g_cfg.username, g_cfg.password, g_cfg.wg_pubkey, g_cfg.wg_address, g_cfg.profile_name);
    write_text_file(VPN_CFG_PATH, out);
}

static void cfg_load(void) {
    cfg_defaults();
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    sceIoMkdir(VPN_PROF_DIR, 0777);
    if (!file_exists(VPN_PROF_DIR "/example-vpn.conf")) {
        write_text_file(VPN_PROF_DIR "/example-vpn.conf",
            "[Interface]\nAddress = 10.66.66.2/32\nDNS = 1.1.1.1\n\n"
            "[Peer]\nPublicKey = REPLACE_WITH_SERVER_PUBLIC_KEY\n"
            "Endpoint = 192.168.1.100:1080\nAllowedIPs = 0.0.0.0/0\n");
    }
    char *txt = read_text_file(VPN_CFG_PATH, NULL);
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
        else if (strcmp(k, "mode") == 0) g_cfg.mode = atoi(v);
        else if (strcmp(k, "bypass_lan") == 0) g_cfg.bypass_lan = atoi(v);
        else if (strcmp(k, "scope_vfin_only") == 0) g_cfg.scope_vfin_only = atoi(v);
        else if (strcmp(k, "server_ip") == 0) snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%.47s", v);
        else if (strcmp(k, "server_port") == 0) g_cfg.server_port = atoi(v);
        else if (strcmp(k, "ts_ip") == 0) snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%.47s", v);
        else if (strcmp(k, "ts_port") == 0) g_cfg.ts_port = atoi(v);
        else if (strcmp(k, "pv_ip") == 0) snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%.47s", v);
        else if (strcmp(k, "pv_port") == 0) g_cfg.pv_port = atoi(v);
        else if (strcmp(k, "pv_mode") == 0) g_cfg.pv_mode = atoi(v);
        else if (strcmp(k, "custom_ip") == 0) snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
        else if (strcmp(k, "custom_port") == 0) g_cfg.custom_port = atoi(v);
        else if (strcmp(k, "username") == 0) snprintf(g_cfg.username, sizeof(g_cfg.username), "%.63s", v);
        else if (strcmp(k, "password") == 0) snprintf(g_cfg.password, sizeof(g_cfg.password), "%.63s", v);
        else if (strcmp(k, "wg_pubkey") == 0) snprintf(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), "%.63s", v);
        else if (strcmp(k, "wg_address") == 0) snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "%.31s", v);
        else if (strcmp(k, "profile_name") == 0) snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "%.63s", v);
    }
    free(txt);
    if (g_cfg.provider < 0 || g_cfg.provider > 4) g_cfg.provider = 0;
}

static void scan_profiles(void) {
    g_prof_cnt = 0;
    SceUID dfd = sceIoDopen(VPN_PROF_DIR);
    if (dfd < 0) return;
    SceIoDirent ent;
    while (g_prof_cnt < MAX_PROFILES) {
        memset(&ent, 0, sizeof(ent));
        if (sceIoDread(dfd, &ent) <= 0) break;
        if (SCE_S_ISDIR(ent.d_stat.st_mode)) continue;
        const char *ext = strrchr(ent.d_name, '.');
        if (ext && (strcasecmp(ext, ".conf") == 0 || strcasecmp(ext, ".ovpn") == 0 || strcasecmp(ext, ".ini") == 0)) {
            snprintf(g_profiles[g_prof_cnt++], 64, "%.63s", ent.d_name);
        }
    }
    sceIoDclose(dfd);
    if (g_prof_idx >= g_prof_cnt) g_prof_idx = 0;
}

static void import_profile(const char *fname) {
    char path[160];
    snprintf(path, sizeof(path), "%s/%s", VPN_PROF_DIR, fname);
    char *txt = read_text_file(path, NULL);
    if (!txt) {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Failed to read profile: %s", fname);
        return;
    }
    bool has_wg = false;
    char *p = txt;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = trim_ws(line), *v = trim_ws(eq + 1);
        if (strcasecmp(k, "Endpoint") == 0 || strcasecmp(k, "server_ip") == 0) {
            char *col = strchr(v, ':');
            if (col) {
                *col = '\0';
                snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
                g_cfg.custom_port = atoi(col + 1);
            } else {
                snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%.47s", v);
            }
        } else if (strcasecmp(k, "server_port") == 0) {
            g_cfg.custom_port = atoi(v);
        } else if (strcasecmp(k, "PublicKey") == 0) {
            snprintf(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), "%.63s", v);
            has_wg = true;
        } else if (strcasecmp(k, "Address") == 0) {
            snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "%.31s", v);
        } else if (strcasecmp(k, "Username") == 0) {
            snprintf(g_cfg.username, sizeof(g_cfg.username), "%.63s", v);
        } else if (strcasecmp(k, "Password") == 0) {
            snprintf(g_cfg.password, sizeof(g_cfg.password), "%.63s", v);
        }
    }
    free(txt);
    g_cfg.provider = has_wg ? 4 : 2;
    sync_provider_to_active();
    snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "%.63s", fname);
    cfg_save();
    g_status_err = false;
    snprintf(g_status_msg, sizeof(g_status_msg), "Loaded profile '%s' -> %s:%d", fname, g_cfg.server_ip, g_cfg.server_port);
}

static void uninstall_tai_plugin(void) {
    sceIoRemove(PLUGIN_DST);
    sceIoRemove(SET_PLUGIN_DST);
    char *txt = read_text_file(TAI_CFG, NULL);
    if (txt) {
        size_t cap = strlen(txt) + 64;
        char *out = (char *)calloc(1, cap);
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
    refresh_plugin_status();
    g_status_err = false;
    snprintf(g_status_msg, sizeof(g_status_msg), "Uninstalled VitaVPN + Settings VPN menu from ur0:tai/. Reboot to apply.");
}

static void install_tai_plugin(void) {
    sceIoMkdir("ur0:tai", 0777);
    if (!copy_file_bin(PLUGIN_SRC, PLUGIN_DST)) {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Failed to copy vitavpn.suprx to ur0:tai/ (check Unsafe Homebrew).");
        return;
    }
    copy_file_bin(SET_PLUGIN_SRC, SET_PLUGIN_DST);
    if (file_exists(TAI_CFG) && !file_exists(TAI_BAK)) copy_file_bin(TAI_CFG, TAI_BAK);
    char *txt = read_text_file(TAI_CFG, NULL);
    const char *section = g_cfg.scope_vfin_only ? "*VFIN00001" : "*ALL";
    size_t cap = (txt ? strlen(txt) : 0) + 512;
    char *out = (char *)calloc(1, cap);
    if (!out) { free(txt); return; }

    bool inserted = false, inserted_set = false;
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
            if (!inserted && strcasecmp(cmp, section) == 0) {
                strcat(out, PLUGIN_DST "\n");
                inserted = true;
            }
            if (!inserted_set && strcasecmp(cmp, "*NPXS10015") == 0) {
                strcat(out, SET_PLUGIN_DST "\n");
                inserted_set = true;
            }
        }
        free(txt);
    }
    if (!inserted) {
        if (out[0] && out[strlen(out) - 1] != '\n') strcat(out, "\n");
        strcat(out, section);
        strcat(out, "\n" PLUGIN_DST "\n");
    }
    if (!inserted_set) {
        if (out[0] && out[strlen(out) - 1] != '\n') strcat(out, "\n");
        strcat(out, "*NPXS10015\n" SET_PLUGIN_DST "\n");
    }
    bool ok = write_text_file(TAI_CFG, out);
    free(out);
    refresh_plugin_status();
    if (ok && g_plugin_installed) {
        g_status_err = false;
        snprintf(g_status_msg, sizeof(g_status_msg), "Installed VitaVPN (%s) + Settings->Network->VPN! Press START to reboot.", section);
    } else {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Error updating ur0:tai/config.txt.");
    }
}

static void test_vpn_connection(void) {
    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len    = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port   = sceNetHtons((uint16_t)g_cfg.server_port);
    if (sceNetInetPton(SCE_NET_AF_INET, g_cfg.server_ip, &sa.sin_addr) != 1 || g_cfg.server_port <= 0) {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Invalid gateway IPv4 or port: %s:%d", g_cfg.server_ip, g_cfg.server_port);
        return;
    }
    int stype = (g_cfg.mode == 2) ? SCE_NET_SOCK_DGRAM : SCE_NET_SOCK_STREAM;
    int s = sceNetSocket("vpn_test", SCE_NET_AF_INET, stype, 0);
    if (s < 0) {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Socket error (0x%08x).", (unsigned)s);
        return;
    }
    int tmo = 3000000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    uint64_t t0 = sceKernelGetProcessTimeWide();

    if (g_cfg.mode == 2) {
        uint8_t wg[148];
        memset(wg, 0, sizeof(wg));
        wg[0] = 1;
        int sr = sceNetSendto(s, wg, sizeof(wg), 0, (const SceNetSockaddr *)&sa, sizeof(sa));
        sceNetSocketClose(s);
        g_status_err = (sr <= 0);
        snprintf(g_status_msg, sizeof(g_status_msg),
            sr > 0 ? "WireGuard UDP probe sent to %s:%d." : "WireGuard UDP send failed.",
            g_cfg.server_ip, g_cfg.server_port);
        return;
    }

    int rc = sceNetConnect(s, (const SceNetSockaddr *)&sa, sizeof(sa));
    if (rc < 0) {
        sceNetSocketClose(s);
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Cannot reach %s:%d (start PC bridge / VPN gateway first).", g_cfg.server_ip, g_cfg.server_port);
        return;
    }
    bool hs_ok = false;
    if (g_cfg.mode == 0) {
        uint8_t gr[4] = { 0x05, (uint8_t)(g_cfg.username[0] ? 2 : 1), 0x00, 0x02 };
        int gl = g_cfg.username[0] ? 4 : 3;
        uint8_t rp[2] = { 0, 0xFF };
        if (sceNetSend(s, gr, (unsigned)gl, 0) == gl && sceNetRecv(s, rp, 2, 0) == 2 && rp[0] == 0x05) {
            hs_ok = (rp[1] == 0x00 || rp[1] == 0x02);
        }
    } else {
        const char *req = "CONNECT 1.1.1.1:443 HTTP/1.1\r\nHost: 1.1.1.1:443\r\n\r\n";
        char rb[128];
        memset(rb, 0, sizeof(rb));
        if (sceNetSend(s, req, (unsigned)strlen(req), 0) > 0 && sceNetRecv(s, rb, sizeof(rb) - 1, 0) > 12) {
            hs_ok = (strstr(rb, " 200") != NULL);
        }
    }
    uint64_t ms = (sceKernelGetProcessTimeWide() - t0) / 1000ULL;
    sceNetSocketClose(s);
    g_status_err = !hs_ok;
    if (hs_ok) {
        snprintf(g_status_msg, sizeof(g_status_msg), "VPN OK! %s (%s:%d) verified in %llu ms.",
            g_cfg.profile_name, g_cfg.server_ip, g_cfg.server_port, (unsigned long long)ms);
    } else {
        snprintf(g_status_msg, sizeof(g_status_msg), "Reachable (%llu ms) but handshake rejected at %s:%d.",
            (unsigned long long)ms, g_cfg.server_ip, g_cfg.server_port);
    }
}

int main(void) {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    SceAppUtilInitParam app_init;
    SceAppUtilBootParam app_boot;
    memset(&app_init, 0, sizeof(app_init));
    memset(&app_boot, 0, sizeof(app_boot));
    sceAppUtilInit(&app_init, &app_boot);

    vita2d_init_advanced(2 * 1024 * 1024);
    vita2d_set_clear_color(RGBA8(8, 14, 26, 255));

    SceCommonDialogConfigParam cd_param;
    sceCommonDialogConfigParamInit(&cd_param);
    sceCommonDialogSetConfigParam(&cd_param);

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    g_net_mem = malloc(512 * 1024);
    if (g_net_mem) {
        SceNetInitParam np = { g_net_mem, 512 * 1024, 0 };
        sceNetInit(&np);
        sceNetCtlInit();
    }

    vita2d_font *fnt_reg  = vita2d_load_font_file("app0:/assets/fonts/xmb_regular.ttf");
    vita2d_font *fnt_bold = vita2d_load_font_file("app0:/assets/fonts/xmb_bold.ttf");

    cfg_load();
    scan_profiles();
    refresh_plugin_status();

    int page = 0;
    int sel = 0;
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    float t = 0.0f;
    bool running = true;

    const char *prov_names[5] = {
        "Tailscale (VitaScale)",
        "ProtonVPN (VitaProton)",
        "Custom SOCKS5 VPN",
        "Custom HTTP Proxy",
        "WireGuard (.conf Profile)"
    };
    const char *mode_names[3] = { "SOCKS5", "HTTP CONNECT", "WireGuard UDP" };

    while (running) {
        t += 0.016f;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        int kRows = (page == 0) ? 7 : 8;
        if (pressed & SCE_CTRL_UP)   sel = (sel + kRows - 1) % kRows;
        if (pressed & SCE_CTRL_DOWN) sel = (sel + 1) % kRows;

        if (page == 0 && sel == 1 && (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))) {
            g_cfg.provider = (pressed & SCE_CTRL_RIGHT) ? ((g_cfg.provider + 1) % 5) : ((g_cfg.provider + 4) % 5);
            sync_provider_to_active();
            cfg_save();
            g_status_err = false;
            snprintf(g_status_msg, sizeof(g_status_msg), "Active VPN switched to: %s (%s:%d)", prov_names[g_cfg.provider], g_cfg.server_ip, g_cfg.server_port);
        }
        if (page == 1 && sel == 4 && g_prof_cnt > 0 && (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))) {
            g_prof_idx = (pressed & SCE_CTRL_RIGHT) ? ((g_prof_idx + 1) % g_prof_cnt) : ((g_prof_idx + g_prof_cnt - 1) % g_prof_cnt);
        }

        if (pressed & SCE_CTRL_CROSS) {
            if (page == 0) {
                if (sel == 0) {
                    g_cfg.enabled = !g_cfg.enabled;
                    cfg_save();
                    g_status_err = false;
                    snprintf(g_status_msg, sizeof(g_status_msg), "VPN %s (%s).", g_cfg.enabled ? "ENABLED" : "DISABLED", prov_names[g_cfg.provider]);
                } else if (sel == 1) {
                    g_cfg.provider = (g_cfg.provider + 1) % 5;
                    sync_provider_to_active();
                    cfg_save();
                    g_status_err = false;
                    snprintf(g_status_msg, sizeof(g_status_msg), "Active VPN switched to: %s (%s:%d)", prov_names[g_cfg.provider], g_cfg.server_ip, g_cfg.server_port);
                } else if (sel == 2) {
                    if (run_ime("Active VPN Gateway IP", g_cfg.server_ip, sizeof(g_cfg.server_ip), false)) {
                        if (g_cfg.provider == 0) snprintf(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "%s", g_cfg.server_ip);
                        else if (g_cfg.provider == 1) snprintf(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "%s", g_cfg.server_ip);
                        else snprintf(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "%s", g_cfg.server_ip);
                        cfg_save();
                    }
                } else if (sel == 3) {
                    char pbuf[16];
                    snprintf(pbuf, sizeof(pbuf), "%d", g_cfg.server_port);
                    if (run_ime("Active VPN Gateway Port", pbuf, sizeof(pbuf), false)) {
                        int pv = atoi(pbuf);
                        if (pv > 0 && pv <= 65535) {
                            g_cfg.server_port = pv;
                            if (g_cfg.provider == 0) g_cfg.ts_port = pv;
                            else if (g_cfg.provider == 1) g_cfg.pv_port = pv;
                            else g_cfg.custom_port = pv;
                            cfg_save();
                        }
                    }
                } else if (sel == 4) {
                    test_vpn_connection();
                    refresh_plugin_status();
                } else if (sel == 5) {
                    install_tai_plugin();
                } else if (sel == 6) {
                    page = 1;
                    sel = 0;
                }
            } else {
                if (sel == 0) {
                    g_cfg.mode = (g_cfg.mode + 1) % 3;
                    if (g_cfg.provider == 1) g_cfg.pv_mode = (g_cfg.mode == 1) ? 1 : 0;
                    cfg_save();
                } else if (sel == 1) {
                    g_cfg.bypass_lan = !g_cfg.bypass_lan;
                    cfg_save();
                } else if (sel == 2) {
                    if (run_ime("Proxy Username (optional)", g_cfg.username, sizeof(g_cfg.username), false)) cfg_save();
                } else if (sel == 3) {
                    if (run_ime("Proxy Password (optional)", g_cfg.password, sizeof(g_cfg.password), true)) cfg_save();
                } else if (sel == 4) {
                    if (g_prof_cnt > 0) import_profile(g_profiles[g_prof_idx]);
                    else { scan_profiles(); snprintf(g_status_msg, sizeof(g_status_msg), "Put .conf files in ux0:data/VitaVPN/profiles/"); }
                } else if (sel == 5) {
                    g_cfg.scope_vfin_only = !g_cfg.scope_vfin_only;
                    cfg_save();
                } else if (sel == 6) {
                    uninstall_tai_plugin();
                } else if (sel == 7) {
                    page = 0;
                    sel = 6;
                }
            }
        }

        if (pressed & SCE_CTRL_TRIANGLE) { test_vpn_connection(); refresh_plugin_status(); }
        if (pressed & SCE_CTRL_START) { cfg_save(); scePowerRequestColdReset(); }
        if (pressed & SCE_CTRL_CIRCLE) {
            if (page == 1) { page = 0; sel = 6; }
            else running = false;
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(7, 14, 28, 255));
        vita2d_draw_rectangle(0, 0, SCREEN_W, 68, RGBA8(14, 30, 62, 240));
        vita2d_draw_rectangle(0, 68, SCREEN_W, 2, RGBA8(92, 175, 255, 160));

        if (fnt_bold) {
            vita2d_font_draw_text(fnt_bold, 28, 42, RGBA8(245, 250, 255, 255), 24,
                page == 0 ? "VitaVPN  -  VPN Manager & Installer" : "VitaVPN  -  Advanced Options");
        }
        if (fnt_reg) {
            char badge[120];
            snprintf(badge, sizeof(badge), "Plugins: %s  |  %s: %s",
                (g_plugin_installed && g_tai_registered) ? "OK" : "MISSING",
                prov_names[g_cfg.provider], g_cfg.enabled ? "ON" : "OFF");
            vita2d_font_draw_text(fnt_reg, 535, 40,
                g_cfg.enabled ? RGBA8(120, 245, 165, 255) : RGBA8(255, 195, 115, 255), 15, badge);
        }

        char rows[8][160];
        if (page == 0) {
            snprintf(rows[0], 160, "VPN Tunnel:                 %s", g_cfg.enabled ? "[ ON - Active ]" : "[ OFF - Direct ]");
            snprintf(rows[1], 160, "Active VPN Service:         < %s >", prov_names[g_cfg.provider]);
            snprintf(rows[2], 160, "Active Gateway IP:          %s", g_cfg.server_ip);
            snprintf(rows[3], 160, "Active Gateway Port:        %d  (%s)", g_cfg.server_port, mode_names[g_cfg.mode % 3]);
            snprintf(rows[4], 160, "Test Active VPN Now         (Verify handshake & latency)");
            snprintf(rows[5], 160, "Install / Update Plugins    (vitavpn + Settings->Network->VPN)");
            snprintf(rows[6], 160, "Advanced Options  >         (Protocol, Auth, .conf, Scope, Uninstall)");
        } else {
            snprintf(rows[0], 160, "Protocol Override:          < %s >", mode_names[g_cfg.mode % 3]);
            snprintf(rows[1], 160, "Bypass Local LAN:           %s (Tailscale 100.64.x always tunneled)", g_cfg.bypass_lan ? "Yes" : "No (All)");
            snprintf(rows[2], 160, "Proxy Username:             %s", g_cfg.username[0] ? g_cfg.username : "(none)");
            snprintf(rows[3], 160, "Proxy Password:             %s", g_cfg.password[0] ? "********" : "(none)");
            snprintf(rows[4], 160, "Import Profile (.conf):     < %s > (%d found)", g_prof_cnt ? g_profiles[g_prof_idx] : "none", g_prof_cnt);
            snprintf(rows[5], 160, "taiHEN Target Scope:        %s", g_cfg.scope_vfin_only ? "*VFIN00001 (VitaFin only)" : "*ALL (All PS Vita apps)");
            snprintf(rows[6], 160, "Uninstall Plugins           (Remove vitavpn + Settings VPN menu)");
            snprintf(rows[7], 160, "< Back to Main Menu");
        }

        float pulse = 0.5f + 0.5f * sinf(t * 3.0f);
        for (int i = 0; i < kRows; i++) {
            int y = 94 + i * 44;
            if (i == sel) {
                vita2d_draw_rectangle(24, y - 6, SCREEN_W - 48, 36, RGBA8(68, 138, 235, (uint8_t)(82 + pulse * 30)));
                vita2d_draw_rectangle(24, y - 6, 5, 36, RGBA8(130, 210, 255, 255));
            } else {
                vita2d_draw_rectangle(24, y - 6, SCREEN_W - 48, 36, RGBA8(14, 24, 46, 175));
            }
            vita2d_font *f = (i == sel && fnt_bold) ? fnt_bold : fnt_reg;
            if (f) {
                uint32_t col = (i == sel) ? RGBA8(255, 255, 255, 255) : RGBA8(195, 212, 235, 230);
                vita2d_font_draw_text(f, 40, y + 18, col, 17, rows[i]);
            }
        }

        vita2d_draw_rectangle(24, 462, SCREEN_W - 48, 42, RGBA8(14, 24, 44, 235));
        vita2d_draw_rectangle(24, 462, SCREEN_W - 48, 1, RGBA8(100, 165, 245, 110));
        if (fnt_reg) {
            uint32_t scol = g_status_err ? RGBA8(255, 130, 130, 255) : RGBA8(145, 235, 180, 255);
            vita2d_font_draw_text(fnt_reg, 36, 482, scol, 15, g_status_msg);
            if (g_last_tun[0]) vita2d_font_draw_text(fnt_reg, 36, 499, RGBA8(165, 200, 240, 220), 13, g_last_tun);
        }

        vita2d_draw_rectangle(0, SCREEN_H - 32, SCREEN_W, 32, RGBA8(0, 0, 0, 185));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 28, SCREEN_H - 10, RGBA8(225, 236, 252, 240), 15,
                page == 0
                    ? "X / Left-Right: Select VPN    Triangle: Test    START: Reboot    O: Exit"
                    : "X: Edit / Action    O: Back to Main Menu    START: Reboot");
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
