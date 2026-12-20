# `libvitavpn` Developer Guide (English)

> Languages: **English** | [Français](DEVELOPER_GUIDE.fr.md) | SDK Quickstarts: [EN](../platforms/vitavpn/sdk/README.md) · [FR](../platforms/vitavpn/sdk/README.fr.md) · [PT](../platforms/vitavpn/sdk/README.pt.md) · [ES](../platforms/vitavpn/sdk/README.es.md) · [Error Codes (`VF-xxxx`)](../platforms/vitavpn/sdk/ERRORS.md)

`libvitavpn` is a modular, zero-dependency, pure-C SDK for **PlayStation Vita** (and host x86_64/Linux testing) that lets you:
1. **Add new standalone VPN protocols or providers** (Mullvad, NordLynx, IVPN, Headscale, ZeroTier, Shadowsocks, custom tunnels) in minutes.
2. **Make any PS Vita homebrew VPN-aware** with unified `VF-xxxx` diagnostics and 4-language (**EN / FR / PT / ES**) UI strings.
3. **Reuse battle-tested pure-C crypto & networking** inside `-nostdlib` taiHEN `.suprx` plugins (`NEON_:64 = 0`).

---

## 1. Installation

### Option A: Prebuilt Release Archive (Fastest)
Download **`libvitavpn-sdk-v1.3.0.zip`** from the [GitHub Releases](https://github.com/jocks000/JellyXMB/releases) page and extract it into your VitaSDK project:

```text
third_party/libvitavpn/
├── include/
│   ├── vitavpn/
│   │   ├── vitavpn.h       # Umbrella header
│   │   ├── crypto.h        # BLAKE2s, X25519, ChaCha20-Poly1305, WireGuard, ts2021, TLS 1.3 + DERP
│   │   ├── net.h           # IPv4/TCP, LAN/CGNAT filters, STUN, SOCKS5, HTTP CONNECT, .conf parser
│   │   ├── provider.h      # VvpnProvider registry & config.ini serializer
│   │   ├── i18n.h          # EN / FR / PT / ES localization
│   │   └── errors.h        # Unified VF-xxxx error codes
│   ├── wg_core.h
│   ├── ts_core.h
│   └── ts_derp.h
└── lib/psvita/
    ├── libvitavpn.a            # All-in-one archive
    ├── libvitavpn_crypto.a
    ├── libvitavpn_net.a
    ├── libvitavpn_provider.a
    └── libvitavpn_i18n.a
```

Link in your `CMakeLists.txt`:
```cmake
target_include_directories(my_app PRIVATE third_party/libvitavpn/include)
target_link_libraries(my_app PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libvitavpn/lib/psvita/libvitavpn.a"
)
```

### Option B: CMake Subdirectory (Build From Source)
```cmake
add_subdirectory(platforms/vitavpn/sdk)
target_link_libraries(my_app PRIVATE vitavpn)
# Or link only the modules you need:
# target_link_libraries(my_plugin PRIVATE vitavpn_crypto vitavpn_net)
```

---

## 2. API Reference & Code Examples

### 2.1 Parsing a WireGuard `.conf` & Running a Standalone Handshake (`crypto.h` + `net.h`)
Works with **ProtonVPN, Mullvad, NordLynx, IVPN, WireGuard self-hosted**, etc.:

```c
#include "vitavpn/vitavpn.h"

VvpnWgConf conf;
if (vvpn_wg_conf_parse(conf_text, &conf) == 0) {
    uint8_t priv[32], pub[32], psk[32], rand32[32], init148[148];
    vvpn_b64_decode(conf.privkey_b64, priv, 32);
    vvpn_b64_decode(conf.pubkey_b64,  pub,  32);
    int has_psk = (conf.psk_b64[0] && vvpn_b64_decode(conf.psk_b64, psk, 32) == 32);

    VvpnWgSession wg;
    vvpn_wg_init(&wg, priv, pub, has_psk ? psk : NULL);
    vvpn_wg_build_initiation(&wg, init148, rand32, local_idx, unix_sec, nsec);
    /* Send init148 over UDP to conf.endpoint_host:conf.endpoint_port,
       receive 92-byte response, then call vvpn_wg_consume_response(&wg, resp92) */
}
```

### 2.2 Tunneling WireGuard Through NAT via Pure-C TLS 1.3 + Tailscale DERP (`ts_derp.h`)
```c
#include "vitavpn/crypto.h"

VvpnDerpConn derp;
if (ts_derp_connect(&derp, my_tcp_read, my_tcp_write, &tcp_sock,
                    "derp18b.tailscale.com", my_node_priv, rand88) == 0) {
    ts_derp_send_packet(&derp, peer_node_pub, wg_pkt, wg_len);
    uint8_t src_pub[32], rx_pkt[1600];
    int n = ts_derp_recv_packet(&derp, src_pub, rx_pkt, sizeof(rx_pkt));
}
```

### 2.3 Registering a New VPN Provider (`provider.h`)
See [platforms/vitavpn/sdk/examples/custom_vpn_template.c](../platforms/vitavpn/sdk/examples/custom_vpn_template.c) for a complete runnable project.

```c
#include "vitavpn/vitavpn.h"

static const VvpnProvider g_my_vpn = {
    .id           = "mullvad",
    .display_name = "Mullvad VPN (WireGuard)",
    .protocol     = VVPN_PROTO_WIREGUARD,
    .auth_type    = VVPN_AUTH_WG_CONF,
    .default_port = 51820,
    .init         = my_vpn_init,
    .authenticate = NULL,
    .connect_peer = my_vpn_connect,
    .send_data    = my_vpn_send,
    .recv_data    = my_vpn_recv,
    .close_channel = my_vpn_close,
    .shutdown     = my_vpn_shutdown
};

void setup_providers(void) {
    vvpn_register_builtin_presets();
    vvpn_register_provider(&g_my_vpn);
}
```

### 2.4 Localization in EN / FR / PT / ES (`i18n.h`)
```c
#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include "vitavpn/i18n.h"

int sys_lang = 1;
if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys_lang) >= 0) {
    vvpn_i18n_set_lang(vvpn_i18n_from_vita_syslang(sys_lang));
}
const char *title = vvpn_tr(VVPN_STR_APP_TITLE);
vvpn_i18n_next_lang(); /* Cycles EN -> FR -> PT -> ES */
```

### 2.5 Unified Error Codes (`errors.h`)
```c
#include "vitavpn/errors.h"

char err_msg[160];
vvpn_err_format(VF_ERR_TCP_CONNECT, "100.64.0.10:8096", err_msg, sizeof(err_msg));
/* EN: "[VF-1004] TCP connect failed (100.64.0.10:8096)"
   FR: "[VF-1004] Connexion TCP echouee (100.64.0.10:8096)"
   PT: "[VF-1004] Falha na ligacao TCP (100.64.0.10:8096)"
   ES: "[VF-1004] Fallo de conexion TCP (100.64.0.10:8096)" */
```
Full error code catalog: [ERRORS.md](../platforms/vitavpn/sdk/ERRORS.md).

---

## 3. Making Your PS Vita Homebrew Automatically Compatible With VitaVPN

Any PS Vita app works transparently through `vitavpn.suprx` if you follow 3 simple rules:
1. **Use blocking `sceNetSocket` / `sceNetConnect` / `sceNetSend` / `sceNetRecv` / `sceNetSocketClose`** for plain TCP / HTTP connections (`vitavpn.suprx` hooks all 5 calls right after `sceSysmoduleLoadModule(SCE_SYSMODULE_NET)`).
2. **If you also use `libcurl`**: set `CURLOPT_IPRESOLVE = CURL_IPRESOLVE_V4` and `CURLOPT_NOSIGNAL = 1L`, and **do not** force `CURLOPT_PROXY` when `ux0:data/VitaVPN/config.ini` has `mode=2` (WireGuard) or `mode=3` (Tailscale).
3. **Optional — surface exact VPN errors**: when `sceNetConnect` returns `< 0`, read `ux0:data/VitaVPN/last_error.txt` to show `[VF-4002]` / `[VF-4006]` / `[VF-4008]` directly in your UI!
