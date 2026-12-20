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

#define SCREEN_W      960
#define SCREEN_H      544
#define VPN_DIR       "ux0:data/VitaVPN"
#define VPN_PROF_DIR  "ux0:data/VitaVPN/profiles"
#define VPN_CFG_PATH  "ux0:data/VitaVPN/config.ini"
#define VPN_LOG_PATH  "ux0:data/VitaVPN/last_tunnel.txt"
#define PLUGIN_SRC     "app0:/plugin/vitavpn.suprx"
#define PLUGIN_DST     "ur0:tai/vitavpn.suprx"
#define SET_PLUGIN_SRC "app0:/plugin/vitavpn_settings.suprx"
#define SET_PLUGIN_DST "ur0:tai/vitavpn_settings.suprx"
#define TAI_CFG       "ur0:tai/config.txt"
#define TAI_BAK       "ur0:tai/config.txt.bak"
#define MAX_PROFILES  16

typedef struct {
    int  enabled;
    int  mode;
    int  bypass_lan;
    int  scope_vfin_only;
    char server_ip[48];
    int  server_port;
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
static char      g_status_msg[192] = "Ready. Configure your VPN gateway or import a .conf profile.";
static bool      g_status_err = false;
static char      g_last_tun[128] = "";
static bool      g_plugin_installed = false;
static bool      g_tai_registered = false;
static void     *g_net_mem = NULL;

static void utf8_to_utf16(const char *src, SceWChar16 *dst, size_t max_chars) {
    size_t out = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p && out + 1 < max_chars) {
        dst[out++] = (SceWChar16)(*p++);
    }
    dst[out] = 0;
}

static void utf16_to_utf8(const SceWChar16 *src, char *dst, size_t dst_sz) {
    size_t out = 0;
    while (*src && out + 1 < dst_sz) {
        uint32_t cp = *src++;
        if (cp < 0x80) dst[out++] = (char)cp;
    }
    dst[out] = '\0';
}

static bool run_ime(const char *title, char *buf, size_t buf_sz, bool is_pass) {
    size_t ml = buf_sz > 1 ? buf_sz - 1 : 1;
    SceWChar16 *t16 = (SceWChar16 *)calloc(SCE_IME_DIALOG_MAX_TITLE_LENGTH + 1, sizeof(SceWChar16));
    SceWChar16 *i16 = (SceWChar16 *)calloc(ml + 1, sizeof(SceWChar16));
    SceWChar16 *r16 = (SceWChar16 *)calloc(ml + 1, sizeof(SceWChar16));
    if (!t16 || !i16 || !r16) { free(t16); free(i16); free(r16); return false; }
    utf8_to_utf16(title, t16, SCE_IME_DIALOG_MAX_TITLE_LENGTH);
    utf8_to_utf16(buf, i16, ml + 1);

    SceImeDialogParam p;
    sceImeDialogParamInit(&p);
    p.type            = is_pass ? SCE_IME_TYPE_BASIC_LATIN : SCE_IME_TYPE_URL;
    p.dialogMode      = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    p.textBoxMode     = is_pass ? SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD : SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    p.title           = t16;
    p.maxTextLength   = (SceUInt32)ml;
    p.initialText     = i16;
    p.inputTextBuffer = r16;
    if (sceImeDialogInit(&p) < 0) { free(t16); free(i16); free(r16); return false; }

    while (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(8, 14, 26, 255));
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
    }
    SceImeDialogResult res;
    memset(&res, 0, sizeof(res));
    sceImeDialogGetResult(&res);
    sceImeDialogTerm();
    bool ok = (res.result == SCE_COMMON_DIALOG_RESULT_OK);
    if (ok) utf16_to_utf8(r16, buf, buf_sz);
    free(t16); free(i16); free(r16);
    return ok;
}

static bool file_exists(const char *path) {
    SceIoStat st;
    return (sceIoGetstat(path, &st) >= 0);
}

static bool copy_file_bin(const char *src, const char *dst) {
    SceUID fi = sceIoOpen(src, SCE_O_RDONLY, 0);
    if (fi < 0) return false;
    SceUID fo = sceIoOpen(dst, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fo < 0) { sceIoClose(fi); return false; }
    uint8_t buf[8192];
    SceSSize rd;
    bool ok = true;
    while ((rd = sceIoRead(fi, buf, sizeof(buf))) > 0) {
        if (sceIoWrite(fo, buf, (SceSize)rd) != rd) { ok = false; break; }
    }
    sceIoClose(fi);
    sceIoClose(fo);
    return ok;
}

static char *read_text_file(const char *path, size_t *out_len) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return NULL;
    SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (sz < 0 || sz > 256 * 1024) { sceIoClose(fd); return NULL; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { sceIoClose(fd); return NULL; }
    SceSSize rd = sceIoRead(fd, buf, (SceSize)sz);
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

static void cfg_defaults(void) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    g_cfg.mode = 0;
    g_cfg.bypass_lan = 1;
    g_cfg.scope_vfin_only = 0;
    snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "192.168.1.100");
    g_cfg.server_port = 1080;
    snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "(manual)");
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    sceIoMkdir(VPN_PROF_DIR, 0777);
    char out[768];
    snprintf(out, sizeof(out),
        "enabled=%d\nmode=%d\nbypass_lan=%d\nscope_vfin_only=%d\n"
        "server_ip=%s\nserver_port=%d\nusername=%s\npassword=%s\n"
        "wg_pubkey=%s\nwg_address=%s\nprofile_name=%s\n",
        g_cfg.enabled, g_cfg.mode, g_cfg.bypass_lan, g_cfg.scope_vfin_only,
        g_cfg.server_ip, g_cfg.server_port, g_cfg.username, g_cfg.password,
        g_cfg.wg_pubkey, g_cfg.wg_address, g_cfg.profile_name);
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
        else if (strcmp(k, "mode") == 0) g_cfg.mode = atoi(v);
        else if (strcmp(k, "bypass_lan") == 0) g_cfg.bypass_lan = atoi(v);
        else if (strcmp(k, "scope_vfin_only") == 0) g_cfg.scope_vfin_only = atoi(v);
        else if (strcmp(k, "server_ip") == 0) snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%.47s", v);
        else if (strcmp(k, "server_port") == 0) g_cfg.server_port = atoi(v);
        else if (strcmp(k, "username") == 0) snprintf(g_cfg.username, sizeof(g_cfg.username), "%.63s", v);
        else if (strcmp(k, "password") == 0) snprintf(g_cfg.password, sizeof(g_cfg.password), "%.63s", v);
        else if (strcmp(k, "wg_pubkey") == 0) snprintf(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), "%.63s", v);
        else if (strcmp(k, "wg_address") == 0) snprintf(g_cfg.wg_address, sizeof(g_cfg.wg_address), "%.31s", v);
        else if (strcmp(k, "profile_name") == 0) snprintf(g_cfg.profile_name, sizeof(g_cfg.profile_name), "%.63s", v);
    }
    free(txt);
}

static void scan_profiles(void) {
    g_prof_cnt = 0;
    SceUID dfd = sceIoDopen(VPN_PROF_DIR);
    if (dfd < 0) return;
    SceIoDirent ent;
    memset(&ent, 0, sizeof(ent));
    while (g_prof_cnt < MAX_PROFILES && sceIoDread(dfd, &ent) > 0) {
        if (SCE_S_ISDIR(ent.d_stat.st_mode)) continue;
        const char *ext = strrchr(ent.d_name, '.');
        if (ext && (strcasecmp(ext, ".conf") == 0 || strcasecmp(ext, ".ini") == 0)) {
            snprintf(g_profiles[g_prof_cnt++], 64, "%.63s", ent.d_name);
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dfd);
    if (g_prof_idx >= g_prof_cnt) g_prof_idx = 0;
}

static char *trim_ws(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    size_t l = strlen(s);
    while (l > 0 && (s[l - 1] == ' ' || s[l - 1] == '\t' || s[l - 1] == '\r' || s[l - 1] == '\n')) s[--l] = '\0';
    return s;
}

static void import_profile(const char *fname) {
    char full[192];
    snprintf(full, sizeof(full), "%s/%s", VPN_PROF_DIR, fname);
    char *txt = read_text_file(full, NULL);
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
                snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%.47s", v);
                g_cfg.server_port = atoi(col + 1);
            } else {
                snprintf(g_cfg.server_ip, sizeof(g_cfg.server_ip), "%.47s", v);
            }
        } else if (strcasecmp(k, "server_port") == 0) {
            g_cfg.server_port = atoi(v);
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
    if (has_wg && g_cfg.server_port == 51820) g_cfg.mode = 2;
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
    if (file_exists(TAI_CFG) && !file_exists(TAI_BAK)) {
        copy_file_bin(TAI_CFG, TAI_BAK);
    }
    char *txt = read_text_file(TAI_CFG, NULL);
    const char *section = g_cfg.scope_vfin_only ? "*VFIN00001" : "*ALL";
    size_t cap = (txt ? strlen(txt) : 0) + 512;
    char *out = (char *)calloc(1, cap);
    if (!out) { free(txt); return; }

    bool inserted = false;
    bool inserted_set = false;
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
        snprintf(g_status_msg, sizeof(g_status_msg), "Installed VitaVPN (%s) + Settings->Network->VPN (*NPXS10015)! Press START to reboot.", section);
    } else {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Failed to update ur0:tai/config.txt.");
    }
}

static bool parse_ipv4(const char *s, uint32_t *out_be) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return false;
    *out_be = a | (b << 8) | (c << 16) | (d << 24);
    return true;
}

static void test_vpn_connection(void) {
    uint32_t sip = 0;
    if (!parse_ipv4(g_cfg.server_ip, &sip) || g_cfg.server_port <= 0) {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Invalid server IPv4 or port: %s:%d", g_cfg.server_ip, g_cfg.server_port);
        return;
    }

    uint64_t t0 = sceKernelGetProcessTimeWide();
    int stype = (g_cfg.mode == 2) ? SCE_NET_SOCK_DGRAM : SCE_NET_SOCK_STREAM;
    int s = sceNetSocket("VitaVPNTest", SCE_NET_AF_INET, stype, 0);
    if (s < 0) {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Socket error: 0x%08x", (unsigned)s);
        return;
    }

    int timeout_us = 4000000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &timeout_us, sizeof(timeout_us));
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &timeout_us, sizeof(timeout_us));

    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len         = sizeof(sa);
    sa.sin_family      = SCE_NET_AF_INET;
    sa.sin_port        = sceNetHtons((uint16_t)g_cfg.server_port);
    sa.sin_addr.s_addr = sip;

    if (g_cfg.mode == 2) {
        uint8_t wg_init[148];
        memset(wg_init, 0, sizeof(wg_init));
        wg_init[0] = 1;
        wg_init[4] = 0x56; wg_init[5] = 0x46; wg_init[6] = 0x50; wg_init[7] = 0x4E;
        int sr = sceNetSendto(s, wg_init, sizeof(wg_init), 0, (const SceNetSockaddr *)&sa, sizeof(sa));
        uint8_t rbuf[128];
        SceNetSockaddrIn from;
        unsigned int flen = sizeof(from);
        int rr = (sr > 0) ? sceNetRecvfrom(s, rbuf, sizeof(rbuf), 0, (SceNetSockaddr *)&from, &flen) : -1;
        uint64_t ms = (sceKernelGetProcessTimeWide() - t0) / 1000ULL;
        sceNetSocketClose(s);
        if (rr > 0) {
            g_status_err = false;
            snprintf(g_status_msg, sizeof(g_status_msg), "WireGuard peer %s:%d replied (%d B, %llu ms)!", g_cfg.server_ip, g_cfg.server_port, rr, (unsigned long long)ms);
        } else if (sr > 0) {
            g_status_err = false;
            snprintf(g_status_msg, sizeof(g_status_msg), "UDP sent to WireGuard %s:%d (use SOCKS5 gateway for system-wide Vita tunnel).", g_cfg.server_ip, g_cfg.server_port);
        } else {
            g_status_err = true;
            snprintf(g_status_msg, sizeof(g_status_msg), "WireGuard UDP send failed (0x%08x).", (unsigned)sr);
        }
        return;
    }

    int rc = sceNetConnect(s, (const SceNetSockaddr *)&sa, sizeof(sa));
    if (rc < 0) {
        sceNetSocketClose(s);
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Cannot reach VPN gateway %s:%d (0x%08x).", g_cfg.server_ip, g_cfg.server_port, (unsigned)rc);
        return;
    }

    bool hs_ok = false;
    if (g_cfg.mode == 0) {
        uint8_t gr[4] = { 0x05, (uint8_t)(g_cfg.username[0] ? 2 : 1), 0x00, 0x02 };
        int gl = g_cfg.username[0] ? 4 : 3;
        uint8_t rp[2] = { 0, 0xFF };
        if (sceNetSend(s, gr, (unsigned)gl, 0) == gl && sceNetRecv(s, rp, 2, 0) == 2 && rp[0] == 0x05) {
            hs_ok = (rp[1] == 0x00 || rp[1] == 0x02);
            if (rp[1] == 0x02) {
                uint8_t ab[132];
                size_t ul = strlen(g_cfg.username), pl = strlen(g_cfg.password);
                ab[0] = 1; ab[1] = (uint8_t)ul; memcpy(ab + 2, g_cfg.username, ul);
                ab[2 + ul] = (uint8_t)pl; memcpy(ab + 3 + ul, g_cfg.password, pl);
                uint8_t ar[2] = { 0, 1 };
                hs_ok = (sceNetSend(s, ab, (unsigned)(3 + ul + pl), 0) > 0 && sceNetRecv(s, ar, 2, 0) == 2 && ar[1] == 0);
            }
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

    if (hs_ok) {
        g_status_err = false;
        snprintf(g_status_msg, sizeof(g_status_msg), "VPN Tunnel OK! %s:%d verified (%llu ms).", g_cfg.server_ip, g_cfg.server_port, (unsigned long long)ms);
    } else {
        g_status_err = true;
        snprintf(g_status_msg, sizeof(g_status_msg), "Gateway %s:%d reachable (%llu ms) but handshake/auth rejected.", g_cfg.server_ip, g_cfg.server_port, (unsigned long long)ms);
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

    int sel = 0;
    const int kRows = 12;
    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    float t = 0.0f;
    bool running = true;

    while (running) {
        t += 0.016f;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        if (pressed & SCE_CTRL_UP)   sel = (sel + kRows - 1) % kRows;
        if (pressed & SCE_CTRL_DOWN) sel = (sel + 1) % kRows;
        if ((pressed & SCE_CTRL_LEFT) && sel == 9 && g_prof_cnt > 0) g_prof_idx = (g_prof_idx + g_prof_cnt - 1) % g_prof_cnt;
        if ((pressed & SCE_CTRL_RIGHT) && sel == 9 && g_prof_cnt > 0) g_prof_idx = (g_prof_idx + 1) % g_prof_cnt;

        if (pressed & SCE_CTRL_CROSS) {
            if (sel == 0) {
                g_cfg.enabled = !g_cfg.enabled;
                cfg_save();
                g_status_err = false;
                snprintf(g_status_msg, sizeof(g_status_msg), "VPN Tunnel %s (saved to ux0:data/VitaVPN/config.ini).", g_cfg.enabled ? "ENABLED" : "DISABLED");
            } else if (sel == 1) {
                install_tai_plugin();
            } else if (sel == 2) {
                uninstall_tai_plugin();
            } else if (sel == 3) {
                g_cfg.mode = (g_cfg.mode + 1) % 3;
                if (g_cfg.mode == 0 && (g_cfg.server_port == 8080 || g_cfg.server_port == 51820)) g_cfg.server_port = 1080;
                else if (g_cfg.mode == 1 && (g_cfg.server_port == 1080 || g_cfg.server_port == 51820)) g_cfg.server_port = 8080;
                else if (g_cfg.mode == 2 && (g_cfg.server_port == 1080 || g_cfg.server_port == 8080)) g_cfg.server_port = 51820;
                cfg_save();
            } else if (sel == 4) {
                if (run_ime("VPN Gateway IPv4 (e.g. 192.168.1.100)", g_cfg.server_ip, sizeof(g_cfg.server_ip), false)) cfg_save();
            } else if (sel == 5) {
                char pbuf[16];
                snprintf(pbuf, sizeof(pbuf), "%d", g_cfg.server_port);
                if (run_ime("VPN Port (1080 / 8080 / 51820)", pbuf, sizeof(pbuf), false)) {
                    int pv = atoi(pbuf);
                    if (pv > 0 && pv <= 65535) { g_cfg.server_port = pv; cfg_save(); }
                }
            } else if (sel == 6) {
                if (run_ime("VPN Username (optional)", g_cfg.username, sizeof(g_cfg.username), false)) cfg_save();
            } else if (sel == 7) {
                if (run_ime("VPN Password (optional)", g_cfg.password, sizeof(g_cfg.password), true)) cfg_save();
            } else if (sel == 8) {
                g_cfg.bypass_lan = !g_cfg.bypass_lan;
                cfg_save();
            } else if (sel == 9) {
                if (g_prof_cnt > 0) import_profile(g_profiles[g_prof_idx]);
                else { scan_profiles(); snprintf(g_status_msg, sizeof(g_status_msg), "Put .conf files in ux0:data/VitaVPN/profiles/"); }
            } else if (sel == 10) {
                test_vpn_connection();
                refresh_plugin_status();
            } else if (sel == 11) {
                g_cfg.scope_vfin_only = !g_cfg.scope_vfin_only;
                cfg_save();
            }
        }
        if (pressed & SCE_CTRL_TRIANGLE) {
            test_vpn_connection();
            refresh_plugin_status();
        }
        if (pressed & SCE_CTRL_START) {
            scePowerRequestColdReset();
        }
        if (pressed & SCE_CTRL_CIRCLE) {
            running = false;
        }

        vita2d_start_drawing();
        vita2d_clear_screen();

        vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(7, 14, 28, 255));
        vita2d_draw_rectangle(0, 0, SCREEN_W, 68, RGBA8(14, 30, 62, 240));
        vita2d_draw_rectangle(0, 68, SCREEN_W, 2, RGBA8(92, 175, 255, 160));

        if (fnt_bold) {
            vita2d_font_draw_text(fnt_bold, 28, 42, RGBA8(245, 250, 255, 255), 24, "VitaVPN  -  taiHEN VPN Plugin Installer & Manager");
        }
        if (fnt_reg) {
            char badge[96];
            snprintf(badge, sizeof(badge), "Plugin: %s  |  VPN: %s",
                (g_plugin_installed && g_tai_registered) ? "INSTALLED" : "NOT INSTALLED",
                g_cfg.enabled ? "ON" : "OFF");
            vita2d_font_draw_text(fnt_reg, 620, 40,
                g_cfg.enabled ? RGBA8(120, 245, 165, 255) : RGBA8(255, 195, 115, 255), 16, badge);
        }

        const char *mode_names[3] = { "SOCKS5 VPN Tunnel (System-Wide)", "HTTP CONNECT Tunnel (System-Wide)", "WireGuard UDP Peer (.conf)" };
        char rows[12][160];
        snprintf(rows[0],  160, "VPN Status:                 %s", g_cfg.enabled ? "[ ON - Active ]" : "[ OFF - Direct ]");
        snprintf(rows[1],  160, "Install / Update Plugin:    Copy vitavpn.suprx -> ur0:tai/ & edit config.txt");
        snprintf(rows[2],  160, "Uninstall Plugin:           Remove ur0:tai/vitavpn.suprx from taiHEN");
        snprintf(rows[3],  160, "Protocol / Mode:            < %s >", mode_names[g_cfg.mode % 3]);
        snprintf(rows[4],  160, "VPN Gateway IP:             %s", g_cfg.server_ip);
        snprintf(rows[5],  160, "VPN Gateway Port:           %d", g_cfg.server_port);
        snprintf(rows[6],  160, "Username (optional):        %s", g_cfg.username[0] ? g_cfg.username : "(none)");
        snprintf(rows[7],  160, "Password (optional):        %s", g_cfg.password[0] ? "********" : "(none)");
        snprintf(rows[8],  160, "Bypass Local LAN:           %s (Tailscale 100.64.x always tunneled)", g_cfg.bypass_lan ? "Yes" : "No (Route All)");
        snprintf(rows[9],  160, "Import Profile (.conf):     < %s >  (%d found)", g_prof_cnt ? g_profiles[g_prof_idx] : "none", g_prof_cnt);
        snprintf(rows[10], 160, "Test VPN Connection Now     (Verify gateway handshake & latency)");
        snprintf(rows[11], 160, "taiHEN Target Scope:        %s", g_cfg.scope_vfin_only ? "*VFIN00001 (VitaFin only)" : "*ALL (All PS Vita apps)");

        float pulse = 0.5f + 0.5f * sinf(t * 3.0f);
        for (int i = 0; i < kRows; i++) {
            int y = 84 + i * 31;
            if (i == sel) {
                vita2d_draw_rectangle(24, y - 4, SCREEN_W - 48, 28, RGBA8(68, 138, 235, (uint8_t)(72 + pulse * 30)));
                vita2d_draw_rectangle(24, y - 4, 4, 28, RGBA8(130, 210, 255, 255));
            }
            vita2d_font *f = (i == sel && fnt_bold) ? fnt_bold : fnt_reg;
            if (f) {
                uint32_t col = (i == sel) ? RGBA8(255, 255, 255, 255) : RGBA8(195, 212, 235, 230);
                vita2d_font_draw_text(f, 38, y + 17, col, 16, rows[i]);
            }
        }

        vita2d_draw_rectangle(24, 462, SCREEN_W - 48, 42, RGBA8(14, 24, 44, 235));
        vita2d_draw_rectangle(24, 462, SCREEN_W - 48, 1, RGBA8(100, 165, 245, 110));
        if (fnt_reg) {
            uint32_t scol = g_status_err ? RGBA8(255, 130, 130, 255) : RGBA8(145, 235, 180, 255);
            vita2d_font_draw_text(fnt_reg, 36, 482, scol, 15, g_status_msg);
            if (g_last_tun[0]) {
                vita2d_font_draw_text(fnt_reg, 36, 499, RGBA8(165, 200, 240, 220), 13, g_last_tun);
            }
        }

        vita2d_draw_rectangle(0, SCREEN_H - 32, SCREEN_W, 32, RGBA8(0, 0, 0, 175));
        if (fnt_reg) {
            vita2d_font_draw_text(fnt_reg, 28, SCREEN_H - 10, RGBA8(225, 236, 252, 240), 15,
                "X: Select / Edit    Triangle: Test VPN    START: Reboot Vita    O: Exit");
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
