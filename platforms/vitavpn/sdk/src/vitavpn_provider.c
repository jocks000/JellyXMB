#include "vitavpn/provider.h"

static const VvpnProvider *g_providers[VVPN_MAX_PROVIDERS];
static int g_provider_cnt = 0;

static void pzmem(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; i++) b[i] = 0;
}

static int pseq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b && *a == *b) { a++; b++; }
    return (*a == '\0' && *b == '\0');
}

static void pscpy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < dst_sz) { dst[i] = src[i]; i++; }
    }
    dst[i] = '\0';
}

static int pparse_int(const char *s) {
    int v = 0;
    if (!s) return 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

static size_t papp_str(char *dst, size_t cap, size_t pos, const char *s) {
    if (!s) return pos;
    while (*s && pos + 1 < cap) dst[pos++] = *s++;
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static size_t papp_u32(char *dst, size_t cap, size_t pos, uint32_t v) {
    char tmp[12];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    else {
        while (v > 0 && n < 10) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    }
    while (n > 0 && pos + 1 < cap) dst[pos++] = tmp[--n];
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static size_t papp_kv_s(char *dst, size_t cap, size_t pos, const char *k, const char *v) {
    pos = papp_str(dst, cap, pos, k);
    pos = papp_str(dst, cap, pos, "=");
    pos = papp_str(dst, cap, pos, v ? v : "");
    return papp_str(dst, cap, pos, "\n");
}

static size_t papp_kv_u(char *dst, size_t cap, size_t pos, const char *k, uint32_t v) {
    pos = papp_str(dst, cap, pos, k);
    pos = papp_str(dst, cap, pos, "=");
    pos = papp_u32(dst, cap, pos, v);
    return papp_str(dst, cap, pos, "\n");
}

void vvpn_registry_reset(void) {
    g_provider_cnt = 0;
    for (int i = 0; i < VVPN_MAX_PROVIDERS; i++) g_providers[i] = NULL;
}

int vvpn_register_provider(const VvpnProvider *provider) {
    if (!provider || !provider->id || !provider->id[0]) return -1;
    for (int i = 0; i < g_provider_cnt; i++) {
        if (pseq(g_providers[i]->id, provider->id)) {
            g_providers[i] = provider;
            return i;
        }
    }
    if (g_provider_cnt >= VVPN_MAX_PROVIDERS) return -2;
    g_providers[g_provider_cnt] = provider;
    return g_provider_cnt++;
}

const VvpnProvider *vvpn_find_provider(const char *id) {
    if (!id) return NULL;
    for (int i = 0; i < g_provider_cnt; i++) {
        if (pseq(g_providers[i]->id, id)) return g_providers[i];
    }
    return NULL;
}

int vvpn_list_providers(const VvpnProvider **out_list, int max_count) {
    if (!out_list || max_count <= 0) return g_provider_cnt;
    int n = (g_provider_cnt < max_count) ? g_provider_cnt : max_count;
    for (int i = 0; i < n; i++) out_list[i] = g_providers[i];
    return n;
}

static const VvpnProvider g_preset_proton = {
    "protonvpn", "ProtonVPN (WireGuard)", VVPN_PROTO_WIREGUARD, VVPN_AUTH_WG_CONF, 51820,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const VvpnProvider g_preset_tailscale = {
    "tailscale", "Tailscale (ts2021 + WireGuard)", VVPN_PROTO_TAILSCALE, VVPN_AUTH_OAUTH_QR, 41641,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const VvpnProvider g_preset_mullvad = {
    "mullvad", "Mullvad VPN (WireGuard)", VVPN_PROTO_WIREGUARD, VVPN_AUTH_WG_CONF, 51820,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const VvpnProvider g_preset_nordlynx = {
    "nordlynx", "NordVPN / NordLynx (WireGuard)", VVPN_PROTO_WIREGUARD, VVPN_AUTH_WG_CONF, 51820,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const VvpnProvider g_preset_headscale = {
    "headscale", "Headscale (Self-Hosted Tailscale)", VVPN_PROTO_TAILSCALE, VVPN_AUTH_OAUTH_QR, 41641,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const VvpnProvider g_preset_socks5 = {
    "socks5", "Custom SOCKS5 Proxy", VVPN_PROTO_SOCKS5, VVPN_AUTH_USER_PASS, 1080,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const VvpnProvider g_preset_http = {
    "http", "Custom HTTP CONNECT Proxy", VVPN_PROTO_HTTP, VVPN_AUTH_USER_PASS, 8080,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL
};

void vvpn_register_builtin_presets(void) {
    vvpn_register_provider(&g_preset_proton);
    vvpn_register_provider(&g_preset_tailscale);
    vvpn_register_provider(&g_preset_mullvad);
    vvpn_register_provider(&g_preset_nordlynx);
    vvpn_register_provider(&g_preset_headscale);
    vvpn_register_provider(&g_preset_socks5);
    vvpn_register_provider(&g_preset_http);
}

void vvpn_config_defaults(VvpnConfig *cfg) {
    if (!cfg) return;
    pzmem(cfg, sizeof(*cfg));
    cfg->enabled = 0;
    cfg->provider_id = 0;
    cfg->mode = VVPN_PROTO_WIREGUARD;
    cfg->bypass_lan = 1;
    cfg->server_port = 51820;
    pscpy(cfg->wg_address, sizeof(cfg->wg_address), "10.2.0.2");
    pscpy(cfg->profile_name, sizeof(cfg->profile_name), "WireGuard");
}

int vvpn_config_parse_ini(const char *ini_text, VvpnConfig *cfg) {
    if (!ini_text || !cfg) return -1;
    vvpn_config_defaults(cfg);
    const char *p = ini_text;
    while (*p) {
        const char *ls = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        size_t ll = (size_t)(p - ls);
        while (*p == '\n' || *p == '\r') p++;
        if (ll == 0 || ls[0] == '#' || ls[0] == ';') continue;

        const char *eq = NULL;
        for (size_t i = 0; i < ll; i++) { if (ls[i] == '=') { eq = ls + i; break; } }
        if (!eq) continue;

        char k[32], v[128];
        size_t kl = (size_t)(eq - ls);
        if (kl >= sizeof(k)) kl = sizeof(k) - 1;
        for (size_t i = 0; i < kl; i++) k[i] = ls[i];
        k[kl] = '\0';
        size_t vl = ll - (size_t)(eq + 1 - ls);
        if (vl >= sizeof(v)) vl = sizeof(v) - 1;
        for (size_t i = 0; i < vl; i++) v[i] = eq[1 + i];
        v[vl] = '\0';

        if (pseq(k, "enabled")) cfg->enabled = pparse_int(v);
        else if (pseq(k, "provider")) cfg->provider_id = pparse_int(v);
        else if (pseq(k, "mode")) cfg->mode = pparse_int(v);
        else if (pseq(k, "bypass_lan")) cfg->bypass_lan = pparse_int(v);
        else if (pseq(k, "server_ip")) pscpy(cfg->server_ip, sizeof(cfg->server_ip), v);
        else if (pseq(k, "server_port")) cfg->server_port = (uint16_t)pparse_int(v);
        else if (pseq(k, "username")) pscpy(cfg->username, sizeof(cfg->username), v);
        else if (pseq(k, "password")) pscpy(cfg->password, sizeof(cfg->password), v);
        else if (pseq(k, "wg_address")) pscpy(cfg->wg_address, sizeof(cfg->wg_address), v);
        else if (pseq(k, "wg_pubkey")) pscpy(cfg->wg_pubkey, sizeof(cfg->wg_pubkey), v);
        else if (pseq(k, "wg_privkey")) pscpy(cfg->wg_privkey, sizeof(cfg->wg_privkey), v);
        else if (pseq(k, "wg_psk")) pscpy(cfg->wg_psk, sizeof(cfg->wg_psk), v);
        else if (pseq(k, "ts_user")) pscpy(cfg->ts_user, sizeof(cfg->ts_user), v);
        else if (pseq(k, "ts_self_ip")) pscpy(cfg->ts_self_ip, sizeof(cfg->ts_self_ip), v);
        else if (pseq(k, "profile_name")) pscpy(cfg->profile_name, sizeof(cfg->profile_name), v);
        else if (pseq(k, "custom_extra")) pscpy(cfg->custom_extra, sizeof(cfg->custom_extra), v);
    }
    return 0;
}

int vvpn_config_format_ini(const VvpnConfig *cfg, char *out_buf, size_t out_cap) {
    if (!cfg || !out_buf || out_cap == 0) return -1;
    size_t pos = 0;
    pos = papp_kv_u(out_buf, out_cap, pos, "enabled", (uint32_t)cfg->enabled);
    pos = papp_kv_u(out_buf, out_cap, pos, "provider", (uint32_t)cfg->provider_id);
    pos = papp_kv_u(out_buf, out_cap, pos, "mode", (uint32_t)cfg->mode);
    pos = papp_kv_u(out_buf, out_cap, pos, "bypass_lan", (uint32_t)cfg->bypass_lan);
    pos = papp_kv_s(out_buf, out_cap, pos, "server_ip", cfg->server_ip);
    pos = papp_kv_u(out_buf, out_cap, pos, "server_port", (uint32_t)cfg->server_port);
    pos = papp_kv_s(out_buf, out_cap, pos, "username", cfg->username);
    pos = papp_kv_s(out_buf, out_cap, pos, "password", cfg->password);
    pos = papp_kv_s(out_buf, out_cap, pos, "wg_address", cfg->wg_address);
    pos = papp_kv_s(out_buf, out_cap, pos, "wg_pubkey", cfg->wg_pubkey);
    pos = papp_kv_s(out_buf, out_cap, pos, "wg_privkey", cfg->wg_privkey);
    pos = papp_kv_s(out_buf, out_cap, pos, "wg_psk", cfg->wg_psk);
    pos = papp_kv_s(out_buf, out_cap, pos, "ts_user", cfg->ts_user);
    pos = papp_kv_s(out_buf, out_cap, pos, "ts_self_ip", cfg->ts_self_ip);
    pos = papp_kv_s(out_buf, out_cap, pos, "profile_name", cfg->profile_name);
    if (cfg->custom_extra[0]) pos = papp_kv_s(out_buf, out_cap, pos, "custom_extra", cfg->custom_extra);
    return (int)pos;
}
