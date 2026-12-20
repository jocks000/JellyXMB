#ifndef VITAVPN_ERRORS_H
#define VITAVPN_ERRORS_H

#include <stddef.h>
#include "vitavpn/i18n.h"

typedef enum {
    VF_OK                    = 0,
    VF_ERR_WIFI_DISCONNECTED = 1001,
    VF_ERR_DNS_FAILED        = 1002,
    VF_ERR_SOCKET_CREATE     = 1003,
    VF_ERR_TCP_CONNECT       = 1004,
    VF_ERR_HTTP_SEND         = 1005,
    VF_ERR_HTTP_EMPTY        = 1006,
    VF_ERR_TLS_TRANSPORT     = 1007,
    VF_ERR_INVALID_URL       = 1008,
    VF_ERR_JF_HTTP           = 2001,
    VF_ERR_JF_JSON           = 2002,
    VF_ERR_JF_AUTH_REJECTED  = 2003,
    VF_ERR_JF_NO_TOKEN       = 2004,
    VF_ERR_JF_VIEWS          = 2005,
    VF_ERR_MEDIA_VIDEO       = 3001,
    VF_ERR_MEDIA_HLS         = 3002,
    VF_ERR_MEDIA_AUDIO       = 3003,
    VF_ERR_VPN_WG_CONF       = 4001,
    VF_ERR_VPN_WG_HANDSHAKE  = 4002,
    VF_ERR_VPN_TS_NOISE      = 4003,
    VF_ERR_VPN_TS_AUTH       = 4004,
    VF_ERR_VPN_TS_MAP        = 4005,
    VF_ERR_VPN_TS_PEER_UDP   = 4006,
    VF_ERR_VPN_PROXY_HS      = 4007,
    VF_ERR_VPN_TS_NO_PEER    = 4008,
    VF_ERR_SYS_TAI_COPY      = 5001,
    VF_ERR_SYS_TAI_CONFIG    = 5002,
    VF_ERR_SYS_IO            = 5003,
    VF_ERR_SYS_OOM           = 5004
} VvpnErr;

const char *vvpn_err_code(VvpnErr err);
const char *vvpn_err_desc(VvpnErr err);
const char *vvpn_err_desc_lang(VvpnLang lang, VvpnErr err);
void        vvpn_err_format(VvpnErr err, const char *detail, char *out, size_t out_sz);
void        vvpn_err_format_lang(VvpnLang lang, VvpnErr err, const char *detail, char *out, size_t out_sz);

#endif
