#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <taihen.h>

#include <stdint.h>
#include <stddef.h>

#define VPN_DIR         "ux0:data/VitaVPN"
#define VPN_CFG_PATH    "ux0:data/VitaVPN/config.ini"
#define VPN_ACTION_PATH "ux0:data/VitaVPN/action.txt"

typedef struct {
    int  enabled;
    int  provider;
    int  mode;
    int  bypass_lan;
    int  installed_vpns;
    char server_ip[48];
    char server_port[12];
    char pv_ip[48];
    char pv_port[12];
    char wg_address[32];
    char wg_pubkey[64];
    char wg_privkey[64];
    char wg_psk[64];
    char ts_ip[48];
    char ts_port[12];
    char ts_user[64];
    char ts_self_ip[32];
    int  ts_use_proxy;
    char custom_ip[48];
    char custom_port[12];
    char custom_user[64];
    char custom_pass[64];
    char username[64];
    char password[64];
    char profile_name[64];
} VpnSetCfg;

typedef struct {
    int size;
    const char *name;
    int type;
    int unk;
} SceRegMgrKeysInfo;

static SceUID g_hooks[9];
static SceUID g_core_modid = -1;
static tai_hook_ref_t g_ref_load;
static tai_hook_ref_t g_ref_unload;
static tai_hook_ref_t g_ref_xml;
static tai_hook_ref_t g_ref_init_funcs;
static tai_hook_ref_t g_ref_get_int;
static tai_hook_ref_t g_ref_set_int;
static tai_hook_ref_t g_ref_get_str;
static tai_hook_ref_t g_ref_set_str;
static tai_hook_ref_t g_ref_key_info;
static int (*g_orig_on_button)(const char *id, int a2, void *a3) = NULL;

static VpnSetCfg g_cfg;
static char g_xml_buf[16384];
static char g_snip_buf[4608];

static const char *s_tr(int lang, const char *en, const char *fr, const char *pt, const char *es) {
    if (lang == 1) return fr;
    if (lang == 2) return pt;
    if (lang == 3) return es;
    return en;
}

static int detect_sys_lang_idx(void) {
    int sys_lang = 1;
    if (g_ref_get_int) {
        if (TAI_CONTINUE(int, g_ref_get_int, "/CONFIG/SYSTEM", "language", &sys_lang) < 0) {
            sys_lang = 1;
        }
    }
    if (sys_lang == 2) return 1;
    if (sys_lang == 7 || sys_lang == 17) return 2;
    if (sys_lang == 3) return 3;
    return 0;
}

static int build_vpn_xml_snippet(char *out, size_t out_sz) {
    int l = detect_sys_lang_idx();
    return sceClibSnprintf(out, out_sz,
        "\n    <setting_list id=\"id_vitavpn_menu\" title=\"VPN\" icon=\"tex_spanner\">\n"
        "      <toggle_switch id=\"id_vitavpn_en\" key=\"/CONFIG/VITAVPN/enabled\" title=\"%s\" description=\"%s\" icon=\"tex_spanner\"/>\n"
        "      <list id=\"id_vitavpn_prov\" key=\"/CONFIG/VITAVPN/provider\" title=\"%s\" icon=\"tex_spanner\">\n"
        "        <list_item id=\"id_vitavpn_p0\" title=\"%s\" value=\"0\"/>\n"
        "        <list_item id=\"id_vitavpn_p1\" title=\"%s\" value=\"1\"/>\n"
        "        <list_item id=\"id_vitavpn_p2\" title=\"Custom SOCKS5\" value=\"2\"/>\n"
        "        <list_item id=\"id_vitavpn_p3\" title=\"Custom HTTP Proxy\" value=\"3\"/>\n"
        "      </list>\n"
        "      <button id=\"id_vitavpn_ts_oauth\" title=\"%s\" description=\"%s\" icon=\"tex_spanner\"/>\n"
        "      <button id=\"id_vitavpn_phone_qr\" title=\"%s\" description=\"%s\" icon=\"tex_spanner\"/>\n"
        "      <setting_list id=\"id_vitavpn_pv\" title=\"%s\" icon=\"tex_spanner\">\n"
        "        <text_field id=\"id_vitavpn_pv_ip\" key=\"/CONFIG/VITAVPN/pv_ip\" title=\"%s\" icon=\"tex_spanner\" max_length=\"45\"/>\n"
        "        <text_field id=\"id_vitavpn_pv_port\" key=\"/CONFIG/VITAVPN/pv_port\" title=\"%s\" icon=\"tex_spanner\" keyboard_type=\"extended_numeral\" max_length=\"5\"/>\n"
        "        <text_field id=\"id_vitavpn_wg_addr\" key=\"/CONFIG/VITAVPN/wg_address\" title=\"%s\" icon=\"tex_spanner\" max_length=\"30\"/>\n"
        "        <text_field id=\"id_vitavpn_wg_pub\" key=\"/CONFIG/VITAVPN/wg_pubkey\" title=\"%s\" icon=\"tex_spanner\" max_length=\"60\"/>\n"
        "        <text_field id=\"id_vitavpn_wg_priv\" key=\"/CONFIG/VITAVPN/wg_privkey\" title=\"%s\" icon=\"tex_spanner\" max_length=\"60\"/>\n"
        "      </setting_list>\n"
        "      <setting_list id=\"id_vitavpn_ts\" title=\"%s\" icon=\"tex_spanner\">\n"
        "        <button id=\"id_vitavpn_ts_oauth2\" title=\"%s\" description=\"%s\" icon=\"tex_spanner\"/>\n"
        "        <text_field id=\"id_vitavpn_ts_user\" key=\"/CONFIG/VITAVPN/ts_user\" title=\"%s\" icon=\"tex_spanner\" max_length=\"60\"/>\n"
        "        <text_field id=\"id_vitavpn_ts_self\" key=\"/CONFIG/VITAVPN/ts_self_ip\" title=\"%s\" icon=\"tex_spanner\" max_length=\"30\"/>\n"
        "        <toggle_switch id=\"id_vitavpn_ts_prx\" key=\"/CONFIG/VITAVPN/ts_use_proxy\" title=\"%s\" description=\"%s\" icon=\"tex_spanner\"/>\n"
        "        <text_field id=\"id_vitavpn_ts_ip\" key=\"/CONFIG/VITAVPN/ts_ip\" title=\"%s\" icon=\"tex_spanner\" max_length=\"45\"/>\n"
        "        <text_field id=\"id_vitavpn_ts_port\" key=\"/CONFIG/VITAVPN/ts_port\" title=\"%s\" icon=\"tex_spanner\" keyboard_type=\"extended_numeral\" max_length=\"5\"/>\n"
        "      </setting_list>\n"
        "      <setting_list id=\"id_vitavpn_adv\" title=\"%s\" icon=\"tex_spanner\">\n"
        "        <toggle_switch id=\"id_vitavpn_lan\" key=\"/CONFIG/VITAVPN/bypass_lan\" title=\"%s\" description=\"%s\" icon=\"tex_spanner\"/>\n"
        "        <text_field id=\"id_vitavpn_cip\" key=\"/CONFIG/VITAVPN/custom_ip\" title=\"%s\" icon=\"tex_spanner\" max_length=\"45\"/>\n"
        "        <text_field id=\"id_vitavpn_cport\" key=\"/CONFIG/VITAVPN/custom_port\" title=\"%s\" icon=\"tex_spanner\" keyboard_type=\"extended_numeral\" max_length=\"5\"/>\n"
        "        <text_field id=\"id_vitavpn_cu\" key=\"/CONFIG/VITAVPN/custom_user\" title=\"%s\" icon=\"tex_spanner\" max_length=\"60\"/>\n"
        "        <text_field id=\"id_vitavpn_cp\" key=\"/CONFIG/VITAVPN/custom_pass\" title=\"%s\" icon=\"tex_spanner\" max_length=\"60\"/>\n"
        "      </setting_list>\n"
        "    </setting_list>\n",
        s_tr(l, "Enable VPN", "Activer le VPN", "Ativar VPN", "Activar VPN"),
        s_tr(l, "Enable 100% standalone VitaVPN tunnel on PS Vita", "Active le tunnel VitaVPN 100% autonome sur la Vita", "Ativa o tunel VitaVPN 100% autonomo na PS Vita", "Activa el tunel VitaVPN 100% autonomo en PS Vita"),
        s_tr(l, "Select VPN", "Choisir VPN", "Escolher VPN", "Elegir VPN"),
        s_tr(l, "ProtonVPN / WireGuard (Standalone)", "ProtonVPN / WireGuard (Autonome)", "ProtonVPN / WireGuard (Autonomo)", "ProtonVPN / WireGuard (Autonomo)"),
        s_tr(l, "Tailscale (Standalone)", "Tailscale (Autonome)", "Tailscale (Autonomo)", "Tailscale (Autonomo)"),
        s_tr(l, "Tailscale Login (Google / GitHub / Apple)", "Connexion Tailscale (Google / GitHub / Apple)", "Login Tailscale (Google / GitHub / Apple)", "Inicio Tailscale (Google / GitHub / Apple)"),
        s_tr(l, "Scan 1 official Tailscale QR Code (100% standalone, no PC)", "Scannez 1 QR Code officiel Tailscale (100% autonome, sans PC)", "Leia 1 QR Code oficial Tailscale (100% autonomo, sem PC)", "Escanea 1 codigo QR oficial de Tailscale (100% autonomo, sin PC)"),
        s_tr(l, "Configure ProtonVPN / WireGuard (QR)", "Configurer ProtonVPN / WireGuard (QR)", "Configurar ProtonVPN / WireGuard (QR)", "Configurar ProtonVPN / WireGuard (QR)"),
        s_tr(l, "Paste your ProtonVPN / WireGuard .conf from your phone", "Coller votre .conf ProtonVPN / WireGuard depuis votre tel", "Cole o seu .conf ProtonVPN / WireGuard pelo telemovel", "Pega tu .conf ProtonVPN / WireGuard desde el movil"),
        s_tr(l, "ProtonVPN / WireGuard Settings", "Parametres ProtonVPN / WireGuard", "Definicoes ProtonVPN / WireGuard", "Ajustes ProtonVPN / WireGuard"),
        s_tr(l, "WireGuard Server IP", "IP Serveur WireGuard", "IP Servidor WireGuard", "IP Servidor WireGuard"),
        s_tr(l, "WireGuard Port (51820)", "Port WireGuard (51820)", "Porta WireGuard (51820)", "Puerto WireGuard (51820)"),
        s_tr(l, "Tunnel Address (10.2.0.2)", "Adresse Tunnel (10.2.0.2)", "Endereco Tunel (10.2.0.2)", "Direccion Tunel (10.2.0.2)"),
        s_tr(l, "Server Public Key", "Cle Publique Serveur", "Chave Publica Servidor", "Clave Publica Servidor"),
        s_tr(l, "Client Private Key", "Cle Privee Client", "Chave Privada Cliente", "Clave Privada Cliente"),
        s_tr(l, "Tailscale Settings", "Parametres Tailscale", "Definicoes Tailscale", "Ajustes de Tailscale"),
        s_tr(l, "Sign in with Google / GitHub / Apple (QR)", "Connexion Google / GitHub / Apple (QR)", "Entrar com Google / GitHub / Apple (QR)", "Iniciar con Google / GitHub / Apple (QR)"),
        s_tr(l, "Syncs your Tailnet and devices directly on PS Vita", "Synchronise votre Tailnet et vos appareils directement sur la Vita", "Sincroniza a sua Tailnet e dispositivos direto na PS Vita", "Sincroniza tu Tailnet y dispositivos directo en PS Vita"),
        s_tr(l, "Tailscale Account", "Compte Tailscale", "Conta Tailscale", "Cuenta Tailscale"),
        s_tr(l, "PS Vita Tailscale IP", "IP PS Vita Tailscale", "IP PS Vita Tailscale", "IP PS Vita Tailscale"),
        s_tr(l, "Use SOCKS5 Gateway (optional)", "Utiliser passerelle SOCKS5 (optionnel)", "Usar gateway SOCKS5 (opcional)", "Usar pasarela SOCKS5 (opcional)"),
        s_tr(l, "OFF = 100% standalone (Direct/DERP); ON = SOCKS5 Gateway", "OFF = 100% autonome (Direct/DERP); ON = Passerelle SOCKS5", "OFF = 100% autonomo (Direct/DERP); ON = Gateway SOCKS5", "OFF = 100% autonomo (Direct/DERP); ON = Pasarela SOCKS5"),
        s_tr(l, "SOCKS5 Gateway IP", "IP Passerelle SOCKS5", "IP Gateway SOCKS5", "IP Pasarela SOCKS5"),
        s_tr(l, "Gateway Port (1055)", "Port Passerelle (1055)", "Porta Gateway (1055)", "Puerto Pasarela (1055)"),
        s_tr(l, "Advanced Options", "Options avancees", "Opcoes avancadas", "Opciones avanzadas"),
        s_tr(l, "Bypass Local Network (LAN)", "Ignorer le reseau local (LAN)", "Ignorar rede local (LAN)", "Omitir red local (LAN)"),
        s_tr(l, "Keep local Wi-Fi direct; route Internet &amp; 100.64/10 via VPN", "Garde le Wi-Fi local direct; passe Internet &amp; 100.64/10 par le VPN", "Mantem Wi-Fi local direto; encaminha Internet &amp; 100.64/10 via VPN", "Mantiene Wi-Fi local directo; envia Internet &amp; 100.64/10 por VPN"),
        s_tr(l, "Custom Server IP", "IP Serveur Custom", "IP Servidor Custom", "IP Servidor Custom"),
        s_tr(l, "Custom Server Port", "Port Serveur Custom", "Porta Servidor Custom", "Puerto Servidor Custom"),
        s_tr(l, "Custom Username", "Utilisateur Custom", "Utilizador Custom", "Usuario Custom"),
        s_tr(l, "Custom Password", "Mot de passe Custom", "Palavra-passe Custom", "Contrasena Custom"));
}

static size_t slen(const char *s) { size_t n = 0; while (s && s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *b && *a == *b) { a++; b++; } return (*a == '\0' && *b == '\0'); }
static void scpy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    size_t i = 0;
    if (src) { while (src[i] && i + 1 < dst_sz) { dst[i] = src[i]; i++; } }
    dst[i] = '\0';
}
static int parse_int(const char *s) { int v = 0; if (!s) return 0; while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; } return v; }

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

static void sync_active_from_provider(void) {
    if (g_cfg.provider == 0) {
        g_cfg.mode = 2;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.pv_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.pv_port);
        g_cfg.username[0] = '\0';
        g_cfg.password[0] = '\0';
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), "ProtonVPN-WireGuard");
    } else if (g_cfg.provider == 1) {
        g_cfg.mode = g_cfg.ts_use_proxy ? 0 : 3;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.ts_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.ts_port);
        g_cfg.username[0] = '\0';
        g_cfg.password[0] = '\0';
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), g_cfg.ts_use_proxy ? "Tailscale-Proxy" : "Tailscale-Standalone");
    } else {
        g_cfg.mode = (g_cfg.provider == 3) ? 1 : 0;
        scpy(g_cfg.server_ip, sizeof(g_cfg.server_ip), g_cfg.custom_ip);
        scpy(g_cfg.server_port, sizeof(g_cfg.server_port), g_cfg.custom_port);
        scpy(g_cfg.username, sizeof(g_cfg.username), g_cfg.custom_user);
        scpy(g_cfg.password, sizeof(g_cfg.password), g_cfg.custom_pass);
        scpy(g_cfg.profile_name, sizeof(g_cfg.profile_name), (g_cfg.provider == 3) ? "Custom-HTTP" : "Custom-SOCKS5");
    }
}

static void cfg_defaults(void) {
    sceClibMemset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.enabled = 0;
    g_cfg.provider = 0;
    g_cfg.bypass_lan = 1;
    g_cfg.installed_vpns = 3;
    scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), "185.159.157.1");
    scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), "51820");
    scpy(g_cfg.wg_address, sizeof(g_cfg.wg_address), "10.2.0.2");
    scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), "192.168.1.100");
    scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), "1055");
    scpy(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), "192.168.1.100");
    scpy(g_cfg.custom_port, sizeof(g_cfg.custom_port), "1080");
    sync_active_from_provider();
}

static void cfg_load(void) {
    cfg_defaults();
    SceUID fd = sceIoOpen(VPN_CFG_PATH, SCE_O_RDONLY, 0);
    if (fd < 0) return;
    char buf[1800];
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
        const char *k = line, *v = eq + 1;
        if (seq(k, "enabled")) g_cfg.enabled = parse_int(v);
        else if (seq(k, "provider")) g_cfg.provider = parse_int(v);
        else if (seq(k, "bypass_lan")) g_cfg.bypass_lan = parse_int(v);
        else if (seq(k, "installed_vpns")) g_cfg.installed_vpns = parse_int(v);
        else if (seq(k, "pv_ip")) scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), v);
        else if (seq(k, "pv_port")) scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), v);
        else if (seq(k, "wg_address")) scpy(g_cfg.wg_address, sizeof(g_cfg.wg_address), v);
        else if (seq(k, "wg_pubkey")) scpy(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), v);
        else if (seq(k, "wg_privkey")) scpy(g_cfg.wg_privkey, sizeof(g_cfg.wg_privkey), v);
        else if (seq(k, "wg_psk")) scpy(g_cfg.wg_psk, sizeof(g_cfg.wg_psk), v);
        else if (seq(k, "ts_ip")) scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), v);
        else if (seq(k, "ts_port")) scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), v);
        else if (seq(k, "ts_user")) scpy(g_cfg.ts_user, sizeof(g_cfg.ts_user), v);
        else if (seq(k, "ts_self_ip")) scpy(g_cfg.ts_self_ip, sizeof(g_cfg.ts_self_ip), v);
        else if (seq(k, "ts_use_proxy")) g_cfg.ts_use_proxy = parse_int(v);
        else if (seq(k, "custom_ip")) scpy(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), v);
        else if (seq(k, "custom_port")) scpy(g_cfg.custom_port, sizeof(g_cfg.custom_port), v);
        else if (seq(k, "custom_user")) scpy(g_cfg.custom_user, sizeof(g_cfg.custom_user), v);
        else if (seq(k, "custom_pass")) scpy(g_cfg.custom_pass, sizeof(g_cfg.custom_pass), v);
    }
    if (g_cfg.provider < 0 || g_cfg.provider > 3) g_cfg.provider = 0;
    sync_active_from_provider();
}

static void cfg_save(void) {
    sync_active_from_provider();
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VPN_DIR, 0777);
    char out[1800];
    int len = sceClibSnprintf(out, sizeof(out),
        "enabled=%d\nprovider=%d\nmode=%d\nbypass_lan=%d\ninstalled_vpns=%d\n"
        "server_ip=%s\nserver_port=%s\nusername=%s\npassword=%s\n"
        "pv_ip=%s\npv_port=%s\nwg_address=%s\nwg_pubkey=%s\nwg_privkey=%s\nwg_psk=%s\n"
        "ts_ip=%s\nts_port=%s\nts_user=%s\nts_self_ip=%s\nts_use_proxy=%d\n"
        "custom_ip=%s\ncustom_port=%s\ncustom_user=%s\ncustom_pass=%s\nprofile_name=%s\n",
        g_cfg.enabled, g_cfg.provider, g_cfg.mode, g_cfg.bypass_lan, g_cfg.installed_vpns,
        g_cfg.server_ip, g_cfg.server_port, g_cfg.username, g_cfg.password,
        g_cfg.pv_ip, g_cfg.pv_port, g_cfg.wg_address, g_cfg.wg_pubkey, g_cfg.wg_privkey, g_cfg.wg_psk,
        g_cfg.ts_ip, g_cfg.ts_port, g_cfg.ts_user, g_cfg.ts_self_ip, g_cfg.ts_use_proxy,
        g_cfg.custom_ip, g_cfg.custom_port, g_cfg.custom_user, g_cfg.custom_pass, g_cfg.profile_name);
    if (len <= 0) return;
    SceUID fd = sceIoOpen(VPN_CFG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) { sceIoWrite(fd, out, (SceSize)len); sceIoClose(fd); }
}

static int on_button_event_patched(const char *id, int a2, void *a3) {
    if (id && (seq(id, "id_vitavpn_phone_qr") || seq(id, "id_vitavpn_ts_oauth") || seq(id, "id_vitavpn_ts_oauth2"))) {
        const char *act = seq(id, "id_vitavpn_phone_qr") ? "phone_qr" : "ts_oauth";
        sceIoMkdir("ux0:data", 0777);
        sceIoMkdir(VPN_DIR, 0777);
        SceUID fd = sceIoOpen(VPN_ACTION_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (fd >= 0) { sceIoWrite(fd, act, (SceSize)slen(act)); sceIoClose(fd); }
        sceAppMgrLaunchAppByUri(0x20000, "psgm:play?titleid=VVPN00001");
        return 0;
    }
    return g_orig_on_button ? g_orig_on_button(id, a2, a3) : 0;
}

static int init_plugin_funcs_patched(void *a1, int a2, uint32_t *funcs) {
    int res = TAI_CONTINUE(int, g_ref_init_funcs, a1, a2, funcs);
    if (a1 && funcs) {
        const char *plugin = (const char *)((uint32_t *)a1)[1];
        if (plugin && (sceClibStrncmp(plugin, "network_settings_plugin", 23) == 0 ||
                       sceClibStrncmp(plugin, "net_settings_plugin", 19) == 0)) {
            if (funcs[6] && funcs[6] != (uint32_t)on_button_event_patched) {
                g_orig_on_button = (int (*)(const char *, int, void *))funcs[6];
                funcs[6] = (uint32_t)on_button_event_patched;
            }
        }
    }
    return res;
}

static int get_key_int_patched(const char *category, const char *name, int *value) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (value && name) {
            cfg_load();
            if (seq(name, "enabled")) *value = g_cfg.enabled ? 1 : 0;
            else if (seq(name, "provider")) *value = g_cfg.provider;
            else if (seq(name, "bypass_lan")) *value = g_cfg.bypass_lan ? 1 : 0;
            else if (seq(name, "ts_use_proxy")) *value = g_cfg.ts_use_proxy ? 1 : 0;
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
            else if (seq(name, "provider")) g_cfg.provider = (value >= 0 && value <= 3) ? value : 0;
            else if (seq(name, "bypass_lan")) g_cfg.bypass_lan = value ? 1 : 0;
            else if (seq(name, "ts_use_proxy")) g_cfg.ts_use_proxy = value ? 1 : 0;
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
            if (seq(name, "pv_ip")) scpy(string, (size_t)length, g_cfg.pv_ip);
            else if (seq(name, "pv_port")) scpy(string, (size_t)length, g_cfg.pv_port);
            else if (seq(name, "wg_address")) scpy(string, (size_t)length, g_cfg.wg_address);
            else if (seq(name, "wg_pubkey")) scpy(string, (size_t)length, g_cfg.wg_pubkey);
            else if (seq(name, "wg_privkey")) scpy(string, (size_t)length, g_cfg.wg_privkey);
            else if (seq(name, "ts_ip")) scpy(string, (size_t)length, g_cfg.ts_ip);
            else if (seq(name, "ts_port")) scpy(string, (size_t)length, g_cfg.ts_port);
            else if (seq(name, "ts_user")) scpy(string, (size_t)length, g_cfg.ts_user);
            else if (seq(name, "ts_self_ip")) scpy(string, (size_t)length, g_cfg.ts_self_ip);
            else if (seq(name, "custom_ip")) scpy(string, (size_t)length, g_cfg.custom_ip);
            else if (seq(name, "custom_port")) scpy(string, (size_t)length, g_cfg.custom_port);
            else if (seq(name, "custom_user")) scpy(string, (size_t)length, g_cfg.custom_user);
            else if (seq(name, "custom_pass")) scpy(string, (size_t)length, g_cfg.custom_pass);
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_get_str, category, name, string, length);
}

static int set_key_str_patched(const char *category, const char *name, const char *string, int length) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (string && name) {
            cfg_load();
            if (seq(name, "pv_ip")) scpy(g_cfg.pv_ip, sizeof(g_cfg.pv_ip), string);
            else if (seq(name, "pv_port")) { int p = parse_int(string); if (p > 0 && p <= 65535) scpy(g_cfg.pv_port, sizeof(g_cfg.pv_port), string); }
            else if (seq(name, "wg_address")) scpy(g_cfg.wg_address, sizeof(g_cfg.wg_address), string);
            else if (seq(name, "wg_pubkey")) scpy(g_cfg.wg_pubkey, sizeof(g_cfg.wg_pubkey), string);
            else if (seq(name, "wg_privkey")) scpy(g_cfg.wg_privkey, sizeof(g_cfg.wg_privkey), string);
            else if (seq(name, "ts_ip")) scpy(g_cfg.ts_ip, sizeof(g_cfg.ts_ip), string);
            else if (seq(name, "ts_port")) { int p = parse_int(string); if (p > 0 && p <= 65535) scpy(g_cfg.ts_port, sizeof(g_cfg.ts_port), string); }
            else if (seq(name, "ts_user")) scpy(g_cfg.ts_user, sizeof(g_cfg.ts_user), string);
            else if (seq(name, "ts_self_ip")) scpy(g_cfg.ts_self_ip, sizeof(g_cfg.ts_self_ip), string);
            else if (seq(name, "custom_ip")) scpy(g_cfg.custom_ip, sizeof(g_cfg.custom_ip), string);
            else if (seq(name, "custom_port")) { int p = parse_int(string); if (p > 0 && p <= 65535) scpy(g_cfg.custom_port, sizeof(g_cfg.custom_port), string); }
            else if (seq(name, "custom_user")) scpy(g_cfg.custom_user, sizeof(g_cfg.custom_user), string);
            else if (seq(name, "custom_pass")) scpy(g_cfg.custom_pass, sizeof(g_cfg.custom_pass), string);
            cfg_save();
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_set_str, category, name, string, length);
}

static int get_keys_info_patched(const char *category, SceRegMgrKeysInfo *info, int unk) {
    if (category && sceClibStrncmp(category, "/CONFIG/VITAVPN", 15) == 0) {
        if (info && info->name) {
            if (seq(info->name, "enabled") || seq(info->name, "provider") || seq(info->name, "bypass_lan") || seq(info->name, "ts_use_proxy")) {
                info->type = 0x00040000;
            } else {
                info->type = 0x00030001;
            }
        }
        return 0;
    }
    return TAI_CONTINUE(int, g_ref_key_info, category, info, unk);
}

static int load_xml_patched(int a1, void *xml_buf, int xml_size, int a4) {
    const char *src = (const char *)xml_buf;
    if (src && xml_size > 100 && xml_size < 12000) {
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
                    int snip_len = build_vpn_xml_snippet(g_snip_buf, sizeof(g_snip_buf));
                    if (snip_len > 0 && snip_len < (int)sizeof(g_snip_buf)) {
                        int new_size = xml_size + snip_len;
                        if (new_size < (int)sizeof(g_xml_buf)) {
                            sceClibMemcpy(g_xml_buf, src, (size_t)insert_at);
                            sceClibMemcpy(g_xml_buf + insert_at, g_snip_buf, (size_t)snip_len);
                            sceClibMemcpy(g_xml_buf + insert_at + snip_len, src + insert_at, (size_t)(xml_size - insert_at));
                            xml_buf = (void *)g_xml_buf;
                            xml_size = new_size;
                        }
                    }
                }
            }
        }
    }
    return TAI_CONTINUE(int, g_ref_xml, a1, xml_buf, xml_size, a4);
}

static void release_core_hooks(void) {
    if (g_hooks[2] >= 0) { taiHookRelease(g_hooks[2], g_ref_xml); g_hooks[2] = -1; }
    if (g_hooks[3] >= 0) { taiHookRelease(g_hooks[3], g_ref_init_funcs); g_hooks[3] = -1; }
    if (g_hooks[4] >= 0) { taiHookRelease(g_hooks[4], g_ref_get_int); g_hooks[4] = -1; }
    if (g_hooks[5] >= 0) { taiHookRelease(g_hooks[5], g_ref_set_int); g_hooks[5] = -1; }
    if (g_hooks[6] >= 0) { taiHookRelease(g_hooks[6], g_ref_get_str); g_hooks[6] = -1; }
    if (g_hooks[7] >= 0) { taiHookRelease(g_hooks[7], g_ref_set_str); g_hooks[7] = -1; }
    if (g_hooks[8] >= 0) { taiHookRelease(g_hooks[8], g_ref_key_info); g_hooks[8] = -1; }
}

static SceUID load_start_mod_patched(char *path, SceSize args, void *argp, int flags, SceKernelLMOption *option, int *status) {
    SceUID ret = TAI_CONTINUE(SceUID, g_ref_load, path, args, argp, flags, option, status);
    if (ret >= 0 && path && sceClibStrncmp(path, "vs0:app/NPXS10015/system_settings_core.suprx", 44) == 0) {
        g_core_modid = ret;
        g_hooks[2] = taiHookFunctionImport(&g_ref_xml,        "SceSettings",           0x3D643CE8, 0x19FE55A8, load_xml_patched);
        g_hooks[3] = taiHookFunctionImport(&g_ref_init_funcs, "SceSettings",           0x4D9A9DD0, 0xF5354FEF, init_plugin_funcs_patched);
        g_hooks[4] = taiHookFunctionImport(&g_ref_get_int,    "SceSystemSettingsCore", 0xC436F916, 0x16DDF3DC, get_key_int_patched);
        g_hooks[5] = taiHookFunctionImport(&g_ref_set_int,    "SceSystemSettingsCore", 0xC436F916, 0xD72EA399, set_key_int_patched);
        g_hooks[6] = taiHookFunctionImport(&g_ref_get_str,    "SceSystemSettingsCore", 0xC436F916, 0xE188382F, get_key_str_patched);
        g_hooks[7] = taiHookFunctionImport(&g_ref_set_str,    "SceSystemSettingsCore", 0xC436F916, 0x41D320C5, set_key_str_patched);
        g_hooks[8] = taiHookFunctionImport(&g_ref_key_info,   "SceSystemSettingsCore", 0xC436F916, 0x58421DD1, get_keys_info_patched);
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
    for (int i = 0; i < 9; i++) g_hooks[i] = -1;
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
