#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <taihen.h>

#include <stdint.h>
#include <stddef.h>

#define VPN_DIR      "ux0:data/VitaVPN"
#define VPN_CFG_PATH "ux0:data/VitaVPN/config.ini"
#define TS_DIR       "ux0:data/VitaScale"
#define TS_CFG_PATH  "ux0:data/VitaScale/config.ini"
#define PV_DIR       "ux0:data/VitaProton"
#define PV_CFG_PATH  "ux0:data/VitaProton/config.ini"

typedef struct {
    int  enabled;
    int  provider;
    int  mode;
    int  bypass_lan;
    int  scope_vfin_only;
    char server_ip[48];
    char server_port[12];
    char ts_ip[48];
    char ts_port[12];
    char pv_ip[48];
    char pv_port[12];
    int  pv_mode;
    char custom_ip[48];
    char custom_port[12];
    char username[64];
    char password[64];
    char wg_pubkey[64];
    char wg_address[48];
    char profile_name[64];
} VpnSetCfg;

typedef struct {
    int size;
    const char *name;
    int type;
    int unk;
} SceRegMgrKeysInfo;

static SceUID g_hooks[8];
static SceUID g_core_modid = -1;
static tai_hook_ref_t g_ref_load;
static tai_hook_ref_t g_ref_unload;
static tai_hook_ref_t g_ref_xml;
static tai_hook_ref_t g_ref_get_int;
static tai_hook_ref_t g_ref_set_int;
static tai_hook_ref_t g_ref_get_str;
static tai_hook_ref_t g_ref_set_str;
static tai_hook_ref_t g_ref_key_info;

static VpnSetCfg g_cfg;
static char g_xml_buf[16384];

static const char g_vpn_xml_snippet[] =
    "\n    <setting_list id=\"id_vitavpn_menu\" title=\"VPN (VitaVPN)\" icon=\"tex_spanner\">\n"
    "      <toggle_switch id=\"id_vitavpn_en\" key=\"/CONFIG/VITAVPN/enabled\" title=\"Enable VPN\" description=\"Activate selected VPN service on PS Vita\" icon=\"tex_spanner\"/>\n"
    "      <list id=\"id_vitavpn_prov\" key=\"/CONFIG/VITAVPN/provider\" title=\"Active VPN Service\" icon=\"tex_spanner\">\n"
    "        <list_item id=\"id_vitavpn_p0\" title=\"Tailscale (VitaScale)\" value=\"0\"/>\n"
    "        <list_item id=\"id_vitavpn_p1\" title=\"ProtonVPN (VitaProton)\" value=\"1\"/>\n"
    "        <list_item id=\"id_vitavpn_p2\" title=\"Custom SOCKS5 VPN\" value=\"2\"/>\n"
    "        <list_item id=\"id_vitavpn_p3\" title=\"Custom HTTP Proxy\" value=\"3\"/>\n"
    "        <list_item id=\"id_vitavpn_p4\" title=\"WireGuard (.conf Profile)\" value=\"4\"/>\n"
    "      </list>\n"
    "      <text_field id=\"id_vitavpn_ip\" key=\"/CONFIG/VITAVPN/server_ip\" title=\"Active Gateway IP\" icon=\"tex_spanner\" max_length=\"45\"/>\n"
    "      <text_field id=\"id_vitavpn_port\" key=\"/CONFIG/VITAVPN/server_port\" title=\"Active Gateway Port\" icon=\"tex_spanner\" keyboard_type=\"extended_numeral\" max_length=\"5\"/>\n"
    "      <setting_list id=\"id_vitavpn_adv\" title=\"Advanced Options\" icon=\"tex_spanner\">\n"
    "        <toggle_switch id=\"id_vitavpn_lan\" key=\"/CONFIG/VITAVPN/bypass_lan\" title=\"Bypass Local LAN\" description=\"Keep local Wi-Fi direct; tunnel Tailscale &amp; Internet\" icon=\"tex_spanner\"/>\n"
    "        <text_field id=\"id_vitavpn_ts_ip\" key=\"/CONFIG/VITAVPN/ts_ip\" title=\"Tailscale Bridge IP\" icon=\"tex_spanner\" max_length=\"45\"/>\n"
    "        <text_field id=\"id_vitavpn_ts_port\" key=\"/CONFIG/VITAVPN/ts_port\" title=\"Tailscale Bridge Port\" icon=\"tex_spanner\" keyboard_type=\"extended_numeral\" max_length=\"5\"/>\n"
    "        <text_field id=\"id_vitavpn_pv_ip\" key=\"/CONFIG/VITAVPN/pv_ip\" title=\"ProtonVPN Gateway IP\" icon=\"tex_spanner\" max_length=\"45\"/>\n"
    "        <text_field id=\"id_vitavpn_pv_port\" key=\"/CONFIG/VITAVPN/pv_port\" title=\"ProtonVPN Gateway Port\" icon=\"tex_spanner\" keyboard_type=\"extended_numeral\" max_length=\"5\"/>\n"
    "        <list id=\"id_vitavpn_pv_mode\" key=\"/CONFIG/VITAVPN/pv_mode\" title=\"ProtonVPN Protocol\" icon=\"tex_spanner\">\n"
    "          <list_item id=\"id_vitavpn_pm0\" title=\"SOCKS5\" value=\"0\"/>\n"
    "          <list_item id=\"id_vitavpn_pm1\" title=\"HTTP CONNECT (Gluetun)\" value=\"1\"/>\n"
    "        </list>\n"
    "        <text_field id=\"id_vitavpn_user\" key=\"/CONFIG/VITAVPN/username\" title=\"Proxy Username\" icon=\"tex_spanner\" max_length=\"60\"/>\n"
    "        <text_field id=\"id_vitavpn_pass\" key=\"/CONFIG/VITAVPN/password\" title=\"Proxy Password\" icon=\"tex_spanner\" max_length=\"60\"/>\n"
    "      </setting_list>\n"
    "    </setting_list>\n";

static size_t slen(const char *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static int seq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (*a == '\0' && *b == '\0');
}

static void scpy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < dst_sz) { dst[i] = src[i]; i++; }
    }
    dst[i] = '\0';
}

static int parse_int(const char *s) {
    int v = 0;
    if (!s) return 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

static const char *find_mem(const char *hay, int hay_len, const char *needle) {
    int nlen = (int)slen(needle);
    if (nlen <= 0 || hay_len < nlen) return NULL;
    for (int i = 0; i <= hay_len - nlen; i++) {
        int j = 0;
        while (j < nlen && hay[i + j] == needle[j]) j++;
        if (j == nlen) return hay + i;
    }
    return NULL;
}

static void cfg_defaults(void) {
    sceClibMemset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    g_cfg.provider = 0;
    g_cfg.mode = 0;
    g_cfg.bypass_lan = 1;
    scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "192.168.1.100");
    scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), "1055");
    scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "192.168.1.100");
    scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), "8888");
    g_cfg.pv_mode = 1;
    scpy(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "192.168.1.100");
    scpy(g_cfg.custom_port, sizeof(g_cfg.custom_port), "1080");
    scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), "192.168.1.100");
    scpy(g_cfg.server_port, sizeof(g_cfg.server_port), "1055");
    scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Tailscale");
}

static void sync_active_from_provider(void) {
    if (g_cfg.provider == 0) {
        g_cfg.mode = 0;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.ts_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.ts_port);
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Tailscale");
    } else if (g_cfg.provider == 1) {
        g_cfg.mode = (g_cfg.pv_mode == 1) ? 1 : 0;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.pv_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.pv_port);
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), "ProtonVPN");
    } else if (g_cfg.provider == 2) {
        g_cfg.mode = 0;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.custom_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.custom_port);
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Custom-SOCKS5");
    } else if (g_cfg.provider == 3) {
        g_cfg.mode = 1;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.custom_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.custom_port);
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), "Custom-HTTP");
    } else {
        g_cfg.mode = 2;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.custom_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.custom_port);
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), "WireGuard");
    }
}

static void load_peer_ini(const char *path, int is_ts) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return;
    char buf[768];
    SceSSize rd = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (rd <= 0) return;
    buf[rd] = '\0';
    char *p = buf;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        char *eq = line;
        while (*eq && *eq != '=') eq++;
        if (*eq != '=') continue;
        *eq = '\0';
        if (is_ts) {
            if (seq(line, "gateway_ip")) scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), eq + 1);
            else if (seq(line, "gateway_port")) scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), eq + 1);
        } else {
            if (seq(line, "server_ip")) scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), eq + 1);
            else if (seq(line, "server_port")) scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), eq + 1);
            else if (seq(line, "mode")) g_cfg.pv_mode = parse_int(eq + 1) == 1 ? 1 : 0;
        }
    }
}

static void cfg_load(void) {
    cfg_defaults();
    load_peer_ini(TS_CFG_PATH, 1);
    load_peer_ini(PV_CFG_PATH, 0);
    SceUID fd = sceIoOpen(VPN_CFG_PATH, SCE_O_RDONLY, 0);
    if (fd < 0) { sync_active_from_provider(); return; }
    char buf[1280];
    SceSSize rd = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (rd <= 0) { sync_active_from_provider(); return; }
    buf[rd] = '\0';
    int has_prov = 0;
    char *p = buf;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        char *eq = line;
        while (*eq && *eq != '=') eq++;
        if (*eq != '=') continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (seq(k, "enabled")) g_cfg.enabled = parse_int(v);
        else if (seq(k, "provider")) { g_cfg.provider = parse_int(v); has_prov = 1; }
        else if (seq(k, "mode")) g_cfg.mode = parse_int(v);
        else if (seq(k, "bypass_lan")) g_cfg.bypass_lan = parse_int(v);
        else if (seq(k, "scope_vfin_only")) g_cfg.scope_vfin_only = parse_int(v);
        else if (seq(k, "server_ip")) scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), v);
        else if (seq(k, "server_port")) scpy(g_cfg.server_port, sizeof(g_cfg.server_port), v);
        else if (seq(k, "ts_ip")) scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), v);
        else if (seq(k, "ts_port")) scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), v);
        else if (seq(k, "pv_ip")) scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), v);
        else if (seq(k, "pv_port")) scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), v);
        else if (seq(k, "pv_mode")) g_cfg.pv_mode = parse_int(v);
        else if (seq(k, "custom_ip")) scpy(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), v);
        else if (seq(k, "custom_port")) scpy(g_cfg.custom_port, sizeof(g_cfg.custom_port), v);
        else if (seq(k, "username")) scpy(g_cfg.username, sizeof(g_cfg.username), v);
        else if (seq(k, "password")) scpy(g_cfg.password, sizeof(g_cfg.password), v);
        else if (seq(k, "wg_pubkey")) scpy(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), v);
        else if (seq(k, "wg_address")) scpy(g_cfg.wg_address, sizeof(g_cfg.wg_address), v);
        else if (seq(k, "profile_name")) scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), v);
    }
    if (!has_prov) {
        if (sceClibStrncmp(g_cfg.profile_name, "Tailscale", 9) == 0) g_cfg.provider = 0;
        else if (sceClibStrncmp(g_cfg.profile_name, "Proton", 6) == 0) g_cfg.provider = 1;
        else if (g_cfg.mode == 1) g_cfg.provider = 3;
        else if (g_cfg.mode == 2) g_cfg.provider = 4;
        else g_cfg.provider = 2;
    }
}

static void cfg_save(void) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    char out[1280];
    int len = sceClibSnprintf(out, sizeof(out),
        "enabled=%d\nprovider=%d\nmode=%d\nbypass_lan=%d\nscope_vfin_only=%d\n"
        "server_ip=%s\nserver_port=%s\nts_ip=%s\nts_port=%s\n"
        "pv_ip=%s\npv_port=%s\npv_mode=%d\ncustom_ip=%s\ncustom_port=%s\n"
        "username=%s\npassword=%s\nwg_pubkey=%s\nwg_address=%s\nprofile_name=%s\n",
        g_cfg.enabled, g_cfg.provider, g_cfg.mode, g_cfg.bypass_lan, g_cfg.scope_vfin_only,
        g_cfg.server_ip, g_cfg.server_port, g_cfg.ts_ip, g_cfg.ts_port,
        g_cfg.pv_ip, g_cfg.pv_port, g_cfg.pv_mode, g_cfg.custom_ip, g_cfg.custom_port,
        g_cfg.username, g_cfg.password, g_cfg.wg_pubkey, g_cfg.wg_address, g_cfg.profile_name);
    if (len <= 0) return;
    SceUID fd = sceIoOpen(VPN_CFG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, out, (SceSize)len);
        sceIoClose(fd);
    }
}

static int get_key_int_patched(const char *category, const char *name, int *value) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (value && name) {
            cfg_load();
            if (seq(name, "enabled")) *value = g_cfg.enabled ? 1 : 0;
            else if (seq(name, "provider")) *value = g_cfg.provider;
            else if (seq(name, "bypass_lan")) *value = g_cfg.bypass_lan ? 1 : 0;
            else if (seq(name, "pv_mode")) *value = g_cfg.pv_mode ? 1 : 0;
            else *value = 0;
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_get_int, category, name, value);
}

static int set_key_int_patched(const char *category, const char *name, int value) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (name) {
            cfg_load();
            if (seq(name, "enabled")) g_cfg.enabled = value ? 1 : 0;
            else if (seq(name, "provider")) {
                g_cfg.provider = (value >= 0 && value <= 4) ? value : 0;
                sync_active_from_provider();
            } else if (seq(name, "bypass_lan")) g_cfg.bypass_lan = value ? 1 : 0;
            else if (seq(name, "pv_mode")) {
                g_cfg.pv_mode = value ? 1 : 0;
                if (g_cfg.provider == 1) sync_active_from_provider();
            }
            cfg_save();
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_set_int, category, name, value);
}

static int get_key_str_patched(const char *category, const char *name, char *string, int length) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (string && length > 0 && name) {
            sceClibMemset(string, 0, (size_t)length);
            cfg_load();
            if (seq(name, "server_ip")) scpy(string, (size_t)length, g_cfg.server_ip);
            else if (seq(name, "server_port")) scpy(string, (size_t)length, g_cfg.server_port);
            else if (seq(name, "ts_ip")) scpy(string, (size_t)length, g_cfg.ts_ip);
            else if (seq(name, "ts_port")) scpy(string, (size_t)length, g_cfg.ts_port);
            else if (seq(name, "pv_ip")) scpy(string, (size_t)length, g_cfg.pv_ip);
            else if (seq(name, "pv_port")) scpy(string, (size_t)length, g_cfg.pv_port);
            else if (seq(name, "username")) scpy(string, (size_t)length, g_cfg.username);
            else if (seq(name, "password")) scpy(string, (size_t)length, g_cfg.password);
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_get_str, category, name, string, length);
}

static int set_key_str_patched(const char *category, const char *name, const char *string, int length) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (string && name) {
            cfg_load();
            if (seq(name, "server_ip")) {
                scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), string);
                if (g_cfg.provider == 0) scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), string);
                else if (g_cfg.provider == 1) scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), string);
                else scpy(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), string);
            } else if (seq(name, "server_port")) {
                int p = parse_int(string);
                if (p > 0 && p <= 65535) {
                    scpy(g_cfg.server_port, sizeof(g_cfg.server_port), string);
                    if (g_cfg.provider == 0) scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), string);
                    else if (g_cfg.provider == 1) scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), string);
                    else scpy(g_cfg.custom_port, sizeof(g_cfg.custom_port), string);
                }
            } else if (seq(name, "ts_ip")) {
                scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), string);
                if (g_cfg.provider == 0) scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), string);
            } else if (seq(name, "ts_port")) {
                int p = parse_int(string);
                if (p > 0 && p <= 65535) {
                    scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), string);
                    if (g_cfg.provider == 0) scpy(g_cfg.server_port, sizeof(g_cfg.server_port), string);
                }
            } else if (seq(name, "pv_ip")) {
                scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), string);
                if (g_cfg.provider == 1) scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), string);
            } else if (seq(name, "pv_port")) {
                int p = parse_int(string);
                if (p > 0 && p <= 65535) {
                    scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), string);
                    if (g_cfg.provider == 1) scpy(g_cfg.server_port, sizeof(g_cfg.server_port), string);
                }
            } else if (seq(name, "username")) scpy(g_cfg.username, sizeof(g_cfg.username), string);
            else if (seq(name, "password")) scpy(g_cfg.password, sizeof(g_cfg.password), string);
            cfg_save();
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_set_str, category, name, string, length);
}

static int get_keys_info_patched(const char *category, SceRegMgrKeysInfo *info, int unk) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (info && info->name) {
            if (seq(info->name, "server_ip") || seq(info->name, "server_port") ||
                seq(info->name, "ts_ip") || seq(info->name, "ts_port") ||
                seq(info->name, "pv_ip") || seq(info->name, "pv_port") ||
                seq(info->name, "username") || seq(info->name, "password")) {
                info->type = 0x00030001;
            } else {
                info->type = 0x00040000;
            }
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_key_info, category, info, unk);
}

static int load_xml_patched(int a1, void *xml_buf, int xml_size, int a4) {
    const char *src = (const char *)xml_buf;
    if (src && xml_size > 100 && xml_size < 13000) {
        if (find_mem(src, xml_size, "system_settings_plugin") == NULL &&
            (find_mem(src, xml_size, "network_settings_plugin") != NULL ||
             find_mem(src, xml_size, "net_settings_plugin") != NULL ||
             find_mem(src, xml_size, "id=\"network_settings\"") != NULL) &&
            find_mem(src, xml_size, "id_vitavpn_menu") == NULL) {
            const char *sl = find_mem(src, xml_size, "<setting_list");
            if (sl) {
                int off = (int)(sl - src);
                while (off < xml_size && src[off] != '>') off++;
                if (off < xml_size && off > 0 && src[off - 1] != '/') {
                    int insert_at = off + 1;
                    int snip_len = (int)slen(g_vpn_xml_snippet);
                    int new_size = xml_size + snip_len;
                    if (new_size < (int)sizeof(g_xml_buf)) {
                        sceClibMemcpy(g_xml_buf, src, (size_t)insert_at);
                        sceClibMemcpy(g_xml_buf + insert_at, g_vpn_xml_snippet, (size_t)snip_len);
                        sceClibMemcpy(g_xml_buf + insert_at + snip_len, src + insert_at, (size_t)(xml_size - insert_at));
                        xml_buf = (void *)g_xml_buf;
                        xml_size = new_size;
                    }
                }
            }
        }
    }
    return TAI_CONTINUE(int, g_ref_xml, a1, xml_buf, xml_size, a4);
}

static void release_core_hooks(void) {
    if (g_hooks[2] >= 0) { taiHookRelease(g_hooks[2], g_ref_xml); g_hooks[2] = -1; }
    if (g_hooks[3] >= 0) { taiHookRelease(g_hooks[3], g_ref_get_int); g_hooks[3] = -1; }
    if (g_hooks[4] >= 0) { taiHookRelease(g_hooks[4], g_ref_set_int); g_hooks[4] = -1; }
    if (g_hooks[5] >= 0) { taiHookRelease(g_hooks[5], g_ref_get_str); g_hooks[5] = -1; }
    if (g_hooks[6] >= 0) { taiHookRelease(g_hooks[6], g_ref_set_str); g_hooks[6] = -1; }
    if (g_hooks[7] >= 0) { taiHookRelease(g_hooks[7], g_ref_key_info); g_hooks[7] = -1; }
}

static SceUID load_start_mod_patched(char *path, SceSize args, void *argp, int flags, SceKernelLMOption *option, int *status) {
    SceUID ret = TAI_CONTINUE(SceUID, g_ref_load, path, args, argp, flags, option, status);
    if (ret >= 0 && path && sceClibStrncmp(path, "vs0:app/NPXS10015/system_settings_core.suprx", 44) == 0) {
        g_core_modid = ret;
        g_hooks[2] = taiHookFunctionImport(&g_ref_xml,      "SceSettings",           0x3D643CE8, 0x19FE55A8, load_xml_patched);
        g_hooks[3] = taiHookFunctionImport(&g_ref_get_int,  "SceSystemSettingsCore", 0xC436F916, 0x16DDF3DC, get_key_int_patched);
        g_hooks[4] = taiHookFunctionImport(&g_ref_set_int,  "SceSystemSettingsCore", 0xC436F916, 0xD72EA399, set_key_int_patched);
        g_hooks[5] = taiHookFunctionImport(&g_ref_get_str,  "SceSystemSettingsCore", 0xC436F916, 0xE188382F, get_key_str_patched);
        g_hooks[6] = taiHookFunctionImport(&g_ref_set_str,  "SceSystemSettingsCore", 0xC436F916, 0x41D320C5, set_key_str_patched);
        g_hooks[7] = taiHookFunctionImport(&g_ref_key_info, "SceSystemSettingsCore", 0xC436F916, 0x58421DD1, get_keys_info_patched);
    }
    return ret;
}

static int stop_unload_mod_patched(SceUID modid, SceSize args, void *argp, int flags, SceKernelULMOption *option, int *status) {
    if (modid == g_core_modid) {
        g_core_modid = -1;
        release_core_hooks();
    }
    return TAI_CONTINUE(int, g_ref_unload, modid, args, argp, flags, option, status);
}

int _start(SceSize argc, const void *args) __attribute__((weak, alias("module_start")));

int module_start(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    for (int i = 0; i < 8; i++) g_hooks[i] = -1;
    cfg_load();
    g_hooks[0] = taiHookFunctionImport(&g_ref_load,   "SceSettings", 0xCAE9ACE6, 0x2DCC4AFA, load_start_mod_patched);
    g_hooks[1] = taiHookFunctionImport(&g_ref_unload, "SceSettings", 0xCAE9ACE6, 0x2415F8A4, stop_unload_mod_patched);
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    release_core_hooks();
    if (g_hooks[0] >= 0) { taiHookRelease(g_hooks[0], g_ref_load); g_hooks[0] = -1; }
    if (g_hooks[1] >= 0) { taiHookRelease(g_hooks[1], g_ref_unload); g_hooks[1] = -1; }
    return SCE_KERNEL_STOP_SUCCESS;
}
