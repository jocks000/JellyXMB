# `libvitavpn` — SDK de Desarrollo VPN para PS Vita

> Idiomas: [English](README.md) | [Français](README.fr.md) | [Português](README.pt.md) | **Español**

`libvitavpn` es un conjunto ligero de librerías en C puro, sin dependencias externas, para desarrollar **clientes VPN 100% autónomos y plugins del sistema (`.suprx`)** en **PlayStation Vita** (y en PC para pruebas unitarias). Compila limpiamente con `-O2 -fno-tree-vectorize` y funciona tanto en plugins taiHEN `-nostdlib` como en aplicaciones VitaSDK estándar.

## Módulos incluidos

| Librería | Cabecera | Función |
| :--- | :--- | :--- |
| **`libvitavpn_crypto.a`** | `vitavpn/crypto.h` | RFC 7693 BLAKE2s-256, RFC 7748 X25519, RFC 8439 ChaCha20-Poly1305 AEAD, HKDF, XSalsa20-Poly1305 NaCl Box, Base64/Hex, **WireGuard `Noise_IKpsk2`** y **Tailscale `ts2021` `Noise_IK` + HTTP/2**. |
| **`libvitavpn_net.a`** | `vitavpn/net.h` | Constructor/analizador de paquetes IPv4/TCP en espacio de usuario, filtros de exclusión LAN/CGNAT, descubrimiento **STUN** RFC 5389, handshakes **SOCKS5** y **HTTP CONNECT**, y parser `.conf` de WireGuard. |
| **`libvitavpn_provider.a`** | `vitavpn/provider.h` | Interfaz uniforme `VvpnProvider`, registro de proveedores (`ProtonVPN`, `Tailscale`, `Mullvad`, `NordLynx`, `Headscale`, `SOCKS5`, `HTTP`) y serializador INI para `ux0:data/VitaVPN/config.ini`. |
| **`libvitavpn_i18n.a`** | `vitavpn/i18n.h` | Localización integrada en **Inglés (`en`), Francés (`fr`), Portugués (`pt`) y Español (`es`)** + detección automática del idioma del sistema PS Vita. |
| **`libvitavpn.a`** | `vitavpn/vitavpn.h` | Librería estática todo-en-uno que agrupa los 4 módulos. |

## Inicio Rápido (CMake + VitaSDK)

```cmake
add_subdirectory(platforms/vitavpn/sdk)
target_link_libraries(mi_vpn_vita PRIVATE vitavpn)
```

## Crear un Nuevo Proveedor VPN en 5 Minutos

1. Incluye `<vitavpn/vitavpn.h>`.
2. Implementa los callbacks de `VvpnProvider` (`init`, `authenticate` opcional, `connect_peer`, `send_data`, `recv_data`, `close_channel`).
3. Registra tu proveedor con `vvpn_register_provider(&mi_vpn)`.
4. Revisa [examples/custom_vpn_template.c](examples/custom_vpn_template.c) para ver un ejemplo completo ejecutable.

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

## Compilación (PS Vita y Pruebas en PC)

```bash
# Librerías estáticas PS Vita ARMv7
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-vita
cmake --build platforms/vitavpn/sdk/build-vita

# Ejemplo y pruebas unitarias en PC x86_64
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-host -DVVPN_HOST_BUILD=ON
cmake --build platforms/vitavpn/sdk/build-host
```
