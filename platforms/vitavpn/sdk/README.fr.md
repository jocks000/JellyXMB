# `libvitavpn` — SDK de développement VPN pour PS Vita

> Langues : [English](README.md) | **Français** | [Português](README.pt.md) | [Español](README.es.md)

`libvitavpn` est une suite de bibliothèques C pures, légères et sans dépendance externe pour créer des **clients VPN 100 % autonomes et des plugins système (`.suprx`)** sur **PlayStation Vita** (ainsi que sur PC pour les tests unitaires). Elle compile proprement avec `-O2 -fno-tree-vectorize` et fonctionne aussi bien dans les plugins taiHEN `-nostdlib` que dans les homebrews VitaSDK classiques.

## Modules inclus

| Bibliothèque | En-tête | Rôle |
| :--- | :--- | :--- |
| **`libvitavpn_crypto.a`** | `vitavpn/crypto.h` | RFC 7693 BLAKE2s-256, RFC 7748 X25519, RFC 8439 ChaCha20-Poly1305 AEAD, HKDF, XSalsa20-Poly1305 NaCl Box, Base64/Hex, **WireGuard `Noise_IKpsk2`** et **Tailscale `ts2021` `Noise_IK` + HTTP/2**. |
| **`libvitavpn_net.a`** | `vitavpn/net.h` | Construction/analyse de paquets IPv4/TCP en espace utilisateur, filtres LAN/CGNAT, découverte **STUN** RFC 5389, handshakes **SOCKS5** & **HTTP CONNECT**, et parseur WireGuard `.conf`. |
| **`libvitavpn_provider.a`** | `vitavpn/provider.h` | Interface uniforme `VvpnProvider`, registre de fournisseurs (`ProtonVPN`, `Tailscale`, `Mullvad`, `NordLynx`, `Headscale`, `SOCKS5`, `HTTP`), et lecture/écriture INI `ux0:data/VitaVPN/config.ini`. |
| **`libvitavpn_i18n.a`** | `vitavpn/i18n.h` | Localisation intégrée **Anglais (`en`), Français (`fr`), Portugais (`pt`), Espagnol (`es`)** + détection automatique de la langue système PS Vita. |
| **`libvitavpn.a`** | `vitavpn/vitavpn.h` | Archive statique tout-en-un regroupant les 4 modules. |

## Démarrage rapide (CMake + VitaSDK)

```cmake
add_subdirectory(platforms/vitavpn/sdk)
target_link_libraries(mon_vpn_vita PRIVATE vitavpn)
```

## Ajouter un nouveau VPN en 5 minutes

1. Incluez `<vitavpn/vitavpn.h>`.
2. Implémentez les callbacks `VvpnProvider` (`init`, `authenticate` optionnel, `connect_peer`, `send_data`, `recv_data`, `close_channel`).
3. Enregistrez votre fournisseur avec `vvpn_register_provider(&mon_vpn)`.
4. Consultez [examples/custom_vpn_template.c](examples/custom_vpn_template.c) pour un modèle complet prêt à compiler.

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

## Compilation (PS Vita & Tests PC)

```bash
# Bibliothèques statiques PS Vita ARMv7
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-vita
cmake --build platforms/vitavpn/sdk/build-vita

# Exemple & tests unitaires PC x86_64
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-host -DVVPN_HOST_BUILD=ON
cmake --build platforms/vitavpn/sdk/build-host
```
