#include <stdio.h>
#include <string.h>
#include "vitavpn/vitavpn.h"

typedef struct {
    VvpnWgSession wg;
    uint32_t      endpoint_ip_be;
    uint16_t      endpoint_port;
    uint32_t      tunnel_ip_be;
} CustomWgCtx;

static CustomWgCtx g_ctx;

static int my_vpn_init(void **ctx, const VvpnConfig *cfg) {
    uint8_t priv[32], pub[32], psk[32];
    if (vvpn_b64_decode(cfg->wg_privkey, priv, 32) != 32) return -1;
    if (vvpn_b64_decode(cfg->wg_pubkey, pub, 32) != 32) return -2;
    int has_psk = (cfg->wg_psk[0] && vvpn_b64_decode(cfg->wg_psk, psk, 32) == 32);
    if (!vvpn_ip_parse(cfg->server_ip, &g_ctx.endpoint_ip_be)) return -3;
    if (!vvpn_ip_parse(cfg->wg_address, &g_ctx.tunnel_ip_be)) return -4;
    g_ctx.endpoint_port = cfg->server_port ? cfg->server_port : 51820;
    vvpn_wg_init(&g_ctx.wg, priv, pub, has_psk ? psk : NULL);
    *ctx = &g_ctx;
    return 0;
}

static int my_vpn_connect(void *ctx, uint32_t dst_ip_be, uint16_t dst_port_be) {
    CustomWgCtx *c = (CustomWgCtx *)ctx;
    if (vvpn_ip_should_bypass(dst_ip_be, c->endpoint_ip_be, 1)) return 0;
    uint8_t syn_pkt[64];
    size_t n = vvpn_ipv4_tcp_build(syn_pkt, c->tunnel_ip_be, dst_ip_be,
        42000, (uint16_t)((dst_port_be >> 8) | (dst_port_be << 8)), 1000, 0, 0x02, 32768, NULL, 0, 1);
    return (n >= 40) ? 1 : -1;
}

static const VvpnProvider g_my_provider = {
    "my-wireguard-vpn",
    "My Custom WireGuard VPN",
    VVPN_PROTO_WIREGUARD,
    VVPN_AUTH_WG_CONF,
    51820,
    my_vpn_init,
    NULL,
    my_vpn_connect,
    NULL,
    NULL,
    NULL,
    NULL
};

int main(void) {
    vvpn_register_builtin_presets();
    vvpn_register_provider(&g_my_provider);

    const char *sample_conf =
        "[Interface]\n"
        "PrivateKey = AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=\n"
        "Address = 10.64.0.2/32\n"
        "[Peer]\n"
        "PublicKey = BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB=\n"
        "Endpoint = 198.51.100.10:51820\n";

    VvpnWgConf parsed;
    if (vvpn_wg_conf_parse(sample_conf, &parsed) != 0) return 1;

    VvpnConfig cfg;
    vvpn_config_defaults(&cfg);
    snprintf(cfg.server_ip, sizeof(cfg.server_ip), "%.47s", parsed.endpoint_host);
    cfg.server_port = parsed.endpoint_port;
    snprintf(cfg.wg_address, sizeof(cfg.wg_address), "%s", parsed.address);
    snprintf(cfg.wg_privkey, sizeof(cfg.wg_privkey), "%s", parsed.privkey_b64);
    snprintf(cfg.wg_pubkey, sizeof(cfg.wg_pubkey), "%s", parsed.pubkey_b64);

    const VvpnProvider *p = vvpn_find_provider("my-wireguard-vpn");
    if (!p) return 2;

    void *ctx = NULL;
    if (p->init(&ctx, &cfg) != 0) return 3;

    for (int l = 0; l < VVPN_LANG_COUNT; l++) {
        vvpn_i18n_set_lang((VvpnLang)l);
        printf("[%s] %s -> %s\n", vvpn_i18n_lang_code((VvpnLang)l), p->display_name, vvpn_tr(VVPN_STR_WG_TEST_OK));
    }
    return 0;
}
