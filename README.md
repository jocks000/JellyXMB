# VitaFin & VitaVPN

Multi-platform **PlayStation 3 XMB (XrossMediaBar)** **Jellyfin** client + **PS Vita taiHEN VPN plugin & installer**.

## Platforms

| Platform | Target | Location |
|---|---|---|
| **PlayStation Vita** | Native C / VitaSDK (`720p`, `stb_image`, `sceAvPlayer` + `vita2d`, 7 languages) | [src/](src/), [CMakeLists.txt](CMakeLists.txt), [build.ps1](build.ps1) |
| **VitaVPN (PS Vita)** | taiHEN `vitavpn.suprx` system-wide `SceNet` SOCKS5 / HTTP CONNECT tunnel + `vitavpn_settings.suprx` native **Settings -> Network -> VPN** menu (`*NPXS10015`) + `.VPK` Installer (`VVPN00001`) | [platforms/vitavpn/](platforms/vitavpn/) |
| **VitaScale (PS Vita)** | Native **Tailscale** client (`VTSL00001`) — 1-click Wi-Fi PC bridge auto-discovery (`start_tailscale_bridge.ps1`), live Tailnet peers, DERP relay ping & VitaFin auto-config | [platforms/vitascale/](platforms/vitascale/) |
| **VitaProton (PS Vita)** | Native **ProtonVPN** client (`VPVN00001`) — `.conf` / `.ovpn` importer, Free/Plus/SecureCore directory, live IP/Geo check & taiHEN shield | [platforms/vitaproton/](platforms/vitaproton/) |
| **Windows Native PC** | Native C / SDL2 / Cairo / mpv (`1080p`, 7 languages) | [platforms/pc-linux/](platforms/pc-linux/) |
| **Linux Bootable ISO** | Debian 13 + KDE Plasma 6 live/installable `1080p` ISO (auto-fullscreen VitaFin + disk installer with EFI & user data partition) | [platforms/pc-linux/linux-iso/](platforms/pc-linux/linux-iso/) |
| **Android TV** | Kotlin / Media3 ExoPlayer (`1080p`, Leanback D-pad XMB, 7 languages) | [platforms/android-tv/](platforms/android-tv/) |
| **PlayStation 3** | Native C / PSL1GHT / RSX (`1080p`, 3D UV-mapped Gaia visualizer) | [platforms/ps3/](platforms/ps3/) |

## Highlights

- **Authentic PS3 XMB UI**: Animated waves, floating particles, 15 themes (Auto monthly PS3 palette + 12 monthly + Classic Blue + Graphite), PS3 Coldboot + Safe Mode setup, native OS keyboard (`sceImeDialog` on Vita), live clock & battery indicator.
- **Official PS3 Visualizers**: Real *Gaia* (Earth + clouds + specular), *Canyon*, and *XMB Lines* textures driven by live audio spectrum.
- **Jellyfin Playback Engine**: Official `POST /Items/{id}/PlaybackInfo` session resolution, Direct Play & adaptive HLS transcoding, 7 languages (`en`, `fr`, `es`, `pt`, `de`, `it`, `nl`).
- **Real PS Vita Hardware Hardening**: Weak sysmodule stubs (`*_stub_weak`), `-O2 -fno-tree-vectorize` (0 strict NEON alignment traps), `stb_image.h` (`STBI_NO_SIMD`), `vita2d_init_advanced(2 MB)` safe with `SceCommonDialog`.
- **VitaVPN (`vitavpn.suprx` + `VitaVPN-Installer.vpk`)**:
  - Hooks `SceNet` (`sceNetSocket`, `sceNetConnect`, `sceNetSocketClose`) via taiHEN to tunnel non-LAN TCP sockets (including `100.64.0.0/10` Tailscale & public IPs) through SOCKS5 (RFC 1928/1929) or HTTP CONNECT gateways.
  - One-click `.VPK` installer writes `ur0:tai/vitavpn.suprx` and registers it in `ur0:tai/config.txt` (with automatic `config.txt.bak`), manages live ON/OFF toggle (`ux0:data/VitaVPN/config.ini`), imports `.conf` profiles (`ux0:data/VitaVPN/profiles/`), tests gateway handshake/latency, and supports instant reboot.
  - `VitaFin` also auto-detects `ux0:data/VitaVPN/config.ini` in `libcurl` (`socks5h://` remote DNS or `http://`).

## Quick Build

### PS Vita (`VitaFin.vpk`)
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

### PS Vita VPN Plugin & Installer (`vitavpn.suprx` + `VitaVPN-Installer.vpk`)
```powershell
cmake -S platforms/vitavpn/plugin -B platforms/vitavpn/plugin/build -G Ninja
cmake --build platforms/vitavpn/plugin/build
cmake -S platforms/vitavpn/app -B platforms/vitavpn/app/build -G Ninja
cmake --build platforms/vitavpn/app/build
```

### Windows Native PC (`1080p`)
```powershell
powershell -ExecutionPolicy Bypass -File .\platforms\pc-linux\build_pc.ps1
```

### Android TV (`1080p`)
```powershell
cd platforms/android-tv
.\gradlew.bat assembleRelease
```

### PlayStation 3 (`1080p`)
```powershell
powershell -ExecutionPolicy Bypass -File .\platforms\ps3\build_ps3.ps1
```
