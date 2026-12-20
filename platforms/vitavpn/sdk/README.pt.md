# `libvitavpn` — SDK de Desenvolvimento VPN para PS Vita

> Idiomas: [English](README.md) | [Français](README.fr.md) | **Português** | [Español](README.es.md)

`libvitavpn` é um conjunto leve de bibliotecas em C puro, sem dependências externas, para criar **clientes VPN 100% autónomos e plugins de sistema (`.suprx`)** na **PlayStation Vita** (e em PC para testes). Compila sem avisos com `-O2 -fno-tree-vectorize` e funciona tanto em plugins taiHEN `-nostdlib` como em aplicações VitaSDK normais.

## Módulos incluídos

| Biblioteca | Cabeçalho | Função |
| :--- | :--- | :--- |
| **`libvitavpn_crypto.a`** | `vitavpn/crypto.h` | RFC 7693 BLAKE2s-256, RFC 7748 X25519, RFC 8439 ChaCha20-Poly1305 AEAD, HKDF, XSalsa20-Poly1305 NaCl Box, Base64/Hex, **WireGuard `Noise_IKpsk2`** e **Tailscale `ts2021` `Noise_IK` + HTTP/2**. |
| **`libvitavpn_net.a`** | `vitavpn/net.h` | Construtor/analisador de pacotes IPv4/TCP em espaço de utilizador, filtros de bypass LAN/CGNAT, descoberta **STUN** RFC 5389, handshakes **SOCKS5** e **HTTP CONNECT**, e leitor de `.conf` WireGuard. |
| **`libvitavpn_provider.a`** | `vitavpn/provider.h` | Interface uniforme `VvpnProvider`, registo de fornecedores (`ProtonVPN`, `Tailscale`, `Mullvad`, `NordLynx`, `Headscale`, `SOCKS5`, `HTTP`) e serializador INI para `ux0:data/VitaVPN/config.ini`. |
| **`libvitavpn_i18n.a`** | `vitavpn/i18n.h` | Localização integrada em **Inglês (`en`), Francês (`fr`), Português (`pt`) e Espanhol (`es`)** + deteção automática do idioma do sistema PS Vita. |
| **`libvitavpn.a`** | `vitavpn/vitavpn.h` | Biblioteca estática tudo-em-um que combina os 4 módulos. |

## Início Rápido (CMake + VitaSDK)

```cmake
add_subdirectory(platforms/vitavpn/sdk)
target_link_libraries(minha_vpn_vita PRIVATE vitavpn)
```

## Criar um Novo Fornecedor VPN em 5 Minutos

1. Inclua `<vitavpn/vitavpn.h>`.
2. Implemente os callbacks de `VvpnProvider` (`init`, `authenticate` opcional, `connect_peer`, `send_data`, `recv_data`, `close_channel`).
3. Registe o fornecedor com `vvpn_register_provider(&meu_vpn)`.
4. Veja [examples/custom_vpn_template.c](examples/custom_vpn_template.c) para um exemplo completo pronto a executar.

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

## Compilação (PS Vita e Testes em PC)

```bash
# Bibliotecas estáticas PS Vita ARMv7
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-vita
cmake --build platforms/vitavpn/sdk/build-vita

# Exemplo e testes unitários PC x86_64
cmake -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-host -DVVPN_HOST_BUILD=ON
cmake --build platforms/vitavpn/sdk/build-host
```
