# JellyXMB, VitaVPN & `libvitavpn` SDK

**100% Standalone PlayStation Vita VPN Stack (Tailscale + WireGuard + TLS 1.3 + DERP + Native `Settings → Network → VPN`)**, reusable **`libvitavpn` C SDK (EN/FR/PT/ES)**, and **multi-platform PS3 XMB Jellyfin client**.

> Verified live on **real PlayStation Vita hardware (ARM Cortex-A9)** with **zero PC and zero phone relay**!

---

## Documentation Hub

| Audience | Guide | Languages |
| :--- | :--- | :--- |
| **PS Vita Developers** | **[`libvitavpn` Developer Guide (API, CMake, Custom VPNs)](docs/LIBVITAVPN_DEVELOPER_GUIDE.md)** | [English](docs/LIBVITAVPN_DEVELOPER_GUIDE.md) · [Français](docs/DEVELOPER_GUIDE.fr.md) |
| **PS Vita Developers** | **[VitaVPN Architecture, Protocols, NIDs & Hardware Lessons](docs/VITAVPN_ARCHITECTURE.md)** | English |
| **SDK Quickstart** | **[`libvitavpn` Modular SDK README](platforms/vitavpn/sdk/README.md)** | [EN](platforms/vitavpn/sdk/README.md) · [FR](platforms/vitavpn/sdk/README.fr.md) · [PT](platforms/vitavpn/sdk/README.pt.md) · [ES](platforms/vitavpn/sdk/README.es.md) |
| **Troubleshooting** | **[Unified `VF-xxxx` Error Codes Reference](platforms/vitavpn/sdk/ERRORS.md)** | EN · FR · PT · ES |
| **Starter Template** | **[Build a Custom VPN in 60 Lines (`custom_vpn_template.c`)](platforms/vitavpn/sdk/examples/custom_vpn_template.c)** | C11 (VitaSDK & Host) |

---

## VitaVPN — 100% Standalone VPN for PlayStation Vita

VitaVPN brings real, standalone VPN networking directly to the PlayStation Vita in a **`33 KB` `-nostdlib` taiHEN plugin** (`vitavpn.suprx`), a native **`Settings → Network → VPN`** menu (`vitavpn_settings.suprx`, `13 KB`), and a single multilingual (**EN / FR / PT / ES**) installer (`VitaVPN-Installer.vpk`):

- **Tailscale (100% Standalone — Zero PC, Zero Phone Relay)**:
  - Pure-C **`ts2021` `Noise_IK_25519_ChaChaPoly_BLAKE2s` + HTTP/2** client connecting directly from the Vita to `controlplane.tailscale.com`.
  - Generates an **official `https://login.tailscale.com/a/...` QR code** on screen — scan **once** on your phone to sign in with **Google, GitHub, Apple, or Microsoft**, then put your phone away forever.
  - Pure-C **TLS 1.3 (`TLS_CHACHA20_POLY1305_SHA256` + X25519) + Tailscale DERP Relay (`NaCl Box` XSalsa20-Poly1305)** automatic fallback when peers are behind NAT routers, firewalls, or 4G hotspots!
- **ProtonVPN / Mullvad / NordLynx / WireGuard (100% Standalone)**:
  - Pure-C **WireGuard `Noise_IKpsk2`** + userspace **IPv4/TCP** stack inside `vitavpn.suprx`.
  - Paste any standard WireGuard `.conf` once via the built-in QR web portal (`http://<vita>:8099`).
- **Native PS Vita Settings Integration (`*NPXS10015`)**:
  - Adds **Settings → Network → VPN** directly inside Sony's official Settings app (ON/OFF toggle, provider switcher, Tailscale OAuth QR, WireGuard QR, LAN bypass, and Advanced Options subfolder).
- **Unified `VF-xxxx` Error Codes**: Shared across `VitaVPN`, `vitavpn.suprx`, `JellyXMB`, and `libvitavpn` in **EN / FR / PT / ES**.

### Quick Install on PS Vita
1. Download **`VitaVPN-Installer.vpk`** (and **`JellyXMB-PSVita-720p.vpk`**) from [GitHub Releases](https://github.com/jocks000/JellyXMB/releases).
2. Enable **Unsafe Homebrew** in *Settings → HENkaku Settings*, install the `.vpk` in VitaShell, and open **VitaVPN**.
3. Pick **Tailscale** (scan the official OAuth QR code once) or **ProtonVPN / WireGuard** (paste your `.conf` once via QR).
4. Press **`START`** to reboot and load `ur0:tai/vitavpn.suprx` + `ur0:tai/vitavpn_settings.suprx`.
5. Manage anytime in **Settings → Network → VPN**!

---

## `libvitavpn` — Reusable C SDK for PS Vita VPN Developers

Want to add **Mullvad, NordLynx, IVPN, Headscale, Shadowsocks, or your own custom VPN** to PS Vita — or make your homebrew VPN-aware? Download **`libvitavpn-sdk-v1.3.0.zip`** from [Releases](https://github.com/jocks000/JellyXMB/releases) or link via CMake:

```cmake
add_subdirectory(platforms/vitavpn/sdk)
target_link_libraries(my_vita_vpn PRIVATE vitavpn)
```

| Static Library | Header | Features |
| :--- | :--- | :--- |
| **`libvitavpn_crypto.a`** | `vitavpn/crypto.h` | BLAKE2s-256, X25519, ChaCha20-Poly1305 AEAD, HKDF, XSalsa20-Poly1305 NaCl Box, WireGuard `Noise_IKpsk2`, Tailscale `ts2021` `Noise_IK` + HTTP/2, **TLS 1.3 + DERP**. |
| **`libvitavpn_net.a`** | `vitavpn/net.h` | Userspace IPv4/TCP framing, LAN/CGNAT bypass filters, RFC 5389 STUN, SOCKS5 & HTTP CONNECT handshakes, WireGuard `.conf` parser. |
| **`libvitavpn_provider.a`** | `vitavpn/provider.h` | Uniform `VvpnProvider` plugin registry + `ux0:data/VitaVPN/config.ini` INI serializer. |
| **`libvitavpn_i18n.a`** | `vitavpn/i18n.h`, `vitavpn/errors.h` | Built-in **EN / FR / PT / ES** localization, PS Vita OS language auto-detection, and unified **`VF-xxxx`** error codes. |
| **`libvitavpn.a`** | `vitavpn/vitavpn.h` | All-in-one static library combining all modules (`-O2 -fno-tree-vectorize`, `0` NEON `:64` traps, `-nostdlib` compatible). |

See **[docs/LIBVITAVPN_DEVELOPER_GUIDE.md](docs/LIBVITAVPN_DEVELOPER_GUIDE.md)** ([version française](docs/DEVELOPER_GUIDE.fr.md)) and **[docs/VITAVPN_ARCHITECTURE.md](docs/VITAVPN_ARCHITECTURE.md)** for full API docs, taiHEN NIDs, and PS Vita hardware gotchas.

---

## JellyXMB — Multi-Platform PS3 XMB Jellyfin Client

| Platform | Stack | Location |
| :--- | :--- | :--- |
| **PlayStation Vita** | Native C / VitaSDK (`720p`, blocking `SceNet` HTTP/1.1 + `libcurl` HTTPS, `stb_image`, `sceAvPlayer` + `vita2d`, 7 languages, VitaVPN-ready) | [src/](src/), [CMakeLists.txt](CMakeLists.txt), [build.ps1](build.ps1) |
| **VitaVPN & `libvitavpn` SDK** | Pure-C WireGuard + Tailscale (`ts2021` + TLS 1.3 + DERP) + Settings plugin + modular SDK | [platforms/vitavpn/](platforms/vitavpn/) |
| **Windows Native PC** | Native C / SDL2 / Cairo / mpv (`1080p`, 7 languages) | [platforms/pc-linux/](platforms/pc-linux/) |
| **Linux Bootable ISO** | Debian 13 + KDE Plasma 6 live/installable `1080p` ISO (auto-fullscreen JellyXMB + disk installer) | [platforms/pc-linux/linux-iso/](platforms/pc-linux/linux-iso/) |
| **Android TV** | Kotlin / Media3 ExoPlayer (`1080p`, Leanback D-pad XMB, 7 languages) | [platforms/android-tv/](platforms/android-tv/) |
| **PlayStation 3** | Native C / PSL1GHT / RSX (`1080p`, 3D UV-mapped Gaia visualizer) | [platforms/ps3/](platforms/ps3/) |

### JellyXMB Highlights
- **Authentic PS3 XMB UI**: Animated waves, particles, 15 monthly/classic themes, PS3 Coldboot & Safe Mode setup, native OS keyboard (`sceImeDialog`), live clock & battery indicator.
- **Official PS3 Visualizers**: Real *Gaia* (Earth + clouds + specular), *Canyon*, and *XMB Lines* textures driven by live audio spectrum.
- **Jellyfin Playback Engine**: Direct Play + adaptive 720p/1080p HLS transcoding via `/Items/{id}/PlaybackInfo`, 7 languages (`en`, `fr`, `es`, `pt`, `de`, `it`, `nl`).

---

## Building From Source

### VitaVPN Plugins, Installer & `libvitavpn` SDK (VitaSDK + Ninja)
```bash
# 1. System network plugin (vitavpn.suprx, 33 KB -nostdlib)
cmake -G Ninja -S platforms/vitavpn/plugin -B platforms/vitavpn/plugin/build
cmake --build platforms/vitavpn/plugin/build

# 2. Native Settings -> Network -> VPN plugin (vitavpn_settings.suprx, 13 KB)
cmake -G Ninja -S platforms/vitavpn/settings_plugin -B platforms/vitavpn/settings_plugin/build
cmake --build platforms/vitavpn/settings_plugin/build

# 3. Single installer & setup app (VitaVPN-Installer.vpk)
cmake -G Ninja -S platforms/vitavpn/app -B platforms/vitavpn/app/build
cmake --build platforms/vitavpn/app/build

# 4. Modular libvitavpn SDK (PS Vita ARMv7 + Host x86_64 test)
cmake -G Ninja -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-vita
cmake --build platforms/vitavpn/sdk/build-vita
cmake -G Ninja -S platforms/vitavpn/sdk -B platforms/vitavpn/sdk/build-host -DVVPN_HOST_BUILD=ON
cmake --build platforms/vitavpn/sdk/build-host
```

### JellyXMB PS Vita (`JellyXMB.vpk`)
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```
