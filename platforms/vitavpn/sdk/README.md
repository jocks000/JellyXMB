# `libvitavpn` — PS Vita VPN Development SDK

> Languages: **English** | [Français](README.fr.md) | [Português](README.pt.md) | [Español](README.es.md)

`libvitavpn` is a lightweight, zero-dependency, pure-C library suite for building **100% standalone VPN clients and system plugins (`.suprx`)** on **PlayStation Vita** (and host platforms for testing). It compiles cleanly with `-O2 -fno-tree-vectorize` and works inside `-nostdlib` taiHEN plugins as well as standard VitaSDK applications.

## Modules Included

| Library | Header | Purpose |
| :--- | :--- | :--- |
| **`libvitavpn_crypto.a`** | `vitavpn/crypto.h` | RFC 7693 BLAKE2s-256, RFC 7748 X25519, RFC 8439 ChaCha20-Poly1305 AEAD, HKDF, XSalsa20-Poly1305 NaCl Box, Base64/Hex, **WireGuard `Noise_IKpsk2`**, and **Tailscale `ts2021` `Noise_IK` + HTTP/2**. |
| **`libvitavpn_net.a`** | `vitavpn/net.h` | Userspace IPv4/TCP packet builder & parser, LAN/CGNAT bypass filters, RFC 5389 **STUN** discovery, **SOCKS5** & **HTTP CONNECT** handshakes, and WireGuard `.conf` parser. |
| **`libvitavpn_provider.a`** | `vitavpn/provider.h` | Uniform `VvpnProvider` plugin interface, provider registry (`ProtonVPN`, `Tailscale`, `Mullvad`, `NordLynx`, `Headscale`, `SOCKS5`, `HTTP`), and `ux0:data/VitaVPN/config.ini` INI serializer. |
| **`libvitavpn_i18n.a`** | `vitavpn/i18n.h` | Built-in **English (`en`), French (`fr`), Portuguese (`pt`), Spanish (`es`)** localization + PS Vita OS language auto-detection. |
| **`libvitavpn.a`** | `vitavpn/vitavpn.h` | All-in-one static archive combining all four modules. |

## Quick Start (CMake + VitaSDK)

```cmake
add_subdirectory(platforms/vitavpn/sdk)
target_link_libraries(my_vita_vpn PRIVATE vitavpn)
```

## Creating a New VPN Provider in 5 Minutes

1. Include `<vitavpn/vitavpn.h>`.
2. Implement the `VvpnProvider` callbacks (`init`, optional `authenticate`, `connect_peer`, `send_data`, `recv_data`, `close_channel`).
3. Register your provider with `vvpn_register_provider(&my_provider)`.
4. See [examples/custom_vpn_template.c](examples/custom_vpn_template.c) for a complete runnable starter.

```c
#include "vitavpn/vitavpn.h"

static const VvpnProvider g_mullvad_custom = {
    .id           = "mullvad-custom",
    .display_name = "Mullvad WireGuard",
    .protocol     = VVPN_PROTO_WIREGUARD,
    .auth_type    = VVPN_AUTH_WG_CONF,
    .default_port = 51820,
    .init         = my_vpn_init,
    .connect_peer = my_vpn_connect
};
```

## Building for PS Vita & Host Tests

```bash
# PS Vita ARMv7 static libraries
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-vita
cmake --build platforms/vitavpn/sdk/build-vita

# Host x86_64 unit test & example
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-host -DVVPN_HOST_BUILD=ON
cmake --build platforms/vitavpn/sdk/build-host
```
