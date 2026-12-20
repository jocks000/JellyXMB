#ifndef VITAVPN_PROVIDER_H
#define VITAVPN_PROVIDER_H

#include <stdint.h>
#include <stddef.h>

#define VVPN_MAX_PROVIDERS 16

typedef enum {
    VVPN_PROTO_SOCKS5     = 0,
    VVPN_PROTO_HTTP       = 1,
    VVPN_PROTO_WIREGUARD  = 2,
    VVPN_PROTO_TAILSCALE  = 3,
    VVPN_PROTO_CUSTOM     = 4
} VvpnProtocol;

typedef enum {
    VVPN_AUTH_NONE        = 0,
    VVPN_AUTH_WG_CONF     = 1,
    VVPN_AUTH_OAUTH_QR    = 2,
    VVPN_AUTH_USER_PASS   = 3,
    VVPN_AUTH_TOKEN       = 4
} VvpnAuthType;

typedef struct {
    int      enabled;
    int      provider_id;
    int      mode;
    int      bypass_lan;
    char     server_ip[48];
    uint16_t server_port;
    char     username[64];
    char     password[64];
    char     wg_address[32];
    char     wg_pubkey[64];
    char     wg_privkey[64];
    char     wg_psk[64];
    char     ts_user[64];
    char     ts_self_ip[32];
    char     profile_name[64];
    char     custom_extra[128];
} VvpnConfig;

typedef void (*vvpn_auth_status_cb)(const char *qr_or_url, const char *status_msg, int done, void *user_data);

typedef struct VvpnProvider {
    const char   *id;
    const char   *display_name;
    VvpnProtocol  protocol;
    VvpnAuthType  auth_type;
    uint16_t      default_port;
    int  (*init)(void **ctx, const VvpnConfig *cfg);
    int  (*authenticate)(void *ctx, const VvpnConfig *cfg, vvpn_auth_status_cb cb, void *user_data);
    int  (*connect_peer)(void *ctx, uint32_t dst_ip_be, uint16_t dst_port_be);
    int  (*send_data)(void *ctx, int channel, const uint8_t *buf, size_t len);
    int  (*recv_data)(void *ctx, int channel, uint8_t *buf, size_t len);
    void (*close_channel)(void *ctx, int channel);
    void (*shutdown)(void *ctx);
} VvpnProvider;

void                vvpn_registry_reset(void);
int                 vvpn_register_provider(const VvpnProvider *provider);
const VvpnProvider *vvpn_find_provider(const char *id);
int                 vvpn_list_providers(const VvpnProvider **out_list, int max_count);
void                vvpn_register_builtin_presets(void);

void                vvpn_config_defaults(VvpnConfig *cfg);
int                 vvpn_config_parse_ini(const char *ini_text, VvpnConfig *cfg);
int                 vvpn_config_format_ini(const VvpnConfig *cfg, char *out_buf, size_t out_cap);

#endif
