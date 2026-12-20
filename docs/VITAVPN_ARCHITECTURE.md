# VitaVPN Architecture & PS Vita Real-Hardware Engineering Guide

> This document explains the full internals of **VitaVPN** — the first **100% standalone, zero-dependency, pure-C WireGuard + Tailscale (`ts2021` + TLS 1.3 + DERP)** VPN stack running directly on a **PlayStation Vita** (ARM Cortex-A9, 2012) with **no PC and no phone relay**.

## 1. System Architecture

VitaVPN consists of three tiny components working together:

| Component | Target | Size | Role |
| :--- | :--- | :--- | :--- |
| **`vitavpn.suprx`** | `ur0:tai/` (`*ALL`) | `~30 KB` (`-nostdlib`) | Intercepts `SceNet` TCP calls in Vita apps & tunnels traffic over **WireGuard (`mode=2`)**, **Tailscale Direct/DERP (`mode=3`)**, **SOCKS5 (`mode=0`)**, or **HTTP CONNECT (`mode=1`)**. |
| **`vitavpn_settings.suprx`** | `ur0:tai/` (`*NPXS10015`) | `~13 KB` (`-nostdlib`) | Injects a native **Settings → Network → VPN** menu directly into Sony's official Settings app (`network_settings_plugin`). |
| **`VitaVPN-Installer.vpk`** | `ux0:app/VVPN00001` | `~850 KB` | One-click taiHEN installer, one-time QR portal (`:8099`) for WireGuard `.conf` (ProtonVPN/Mullvad/NordLynx), and **direct Tailscale `ts2021` OAuth QR login** (Google/GitHub/Apple/Microsoft) + `/machine/map` peer sync. |

```mermaid
flowchart TD
    App["Any PS Vita App / Homebrew (e.g. JellyXMB)"] -->|"sceNetSocket / Connect / Send / Recv"| Plugin["vitavpn.suprx (*ALL, 33 KB -nostdlib)"]
    Settings["Official PS Vita Settings (*NPXS10015)"] -->|"Settings -> Network -> VPN"| SetPlug["vitavpn_settings.suprx (13 KB)"]
    SetPlug <-->|"ux0:data/VitaVPN/config.ini"| Plugin
    Installer["VitaVPN-Installer.vpk (VVPN00001)"] -->|"Noise_IK + HTTP/2 (port 80)"| TSControl["controlplane.tailscale.com"]
    TSControl -->|"Official OAuth QR + 100.x IP + Peers + DERPMap"| Installer
    Installer -->|"tailscale_keys.ini + tailscale_peers.ini"| Plugin
    Plugin -->|"mode=2: ProtonVPN / Mullvad / WireGuard"| WGPeer["WireGuard Server (UDP 51820)"]
    Plugin -->|"mode=3 fast path: Direct UDP"| TSPeer["Tailscale Peer (UDP 41641)"]
    Plugin -->|"mode=3 NAT fallback: TLS 1.3 + DERP"| DERP["Tailscale DERP Relay (TCP 443)"]
    DERP -->|"NaCl Box + WireGuard Noise_IKpsk2"| TSPeer
    Plugin -->|"mode=0 / mode=1"| Proxy["Custom SOCKS5 / HTTP Proxy"]
```

---

## 2. Protocol Stack (100% Pure C, Zero External Dependencies)

Every cryptographic primitive and protocol layer is implemented in freestanding pure C (`-O2 -fno-tree-vectorize`, `0` NEON `:64` alignment traps):

### 2.1 WireGuard Engine (`wg_core.c`)
- **BLAKE2s-256** (RFC 7693) + HMAC-BLAKE2s + HKDF
- **X25519** Curve25519 scalar multiplication (RFC 7748)
- **ChaCha20-Poly1305 AEAD** (RFC 8439)
- **WireGuard `Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s`**:
  - Initiation (`148 B`, including TAI64N timestamp + `MAC1`), Response (`92 B`), Transport Data (`type=4`, 16-byte padded, LE64 nonce).
- **Userspace IPv4/TCP framing** (`wg_build_ipv4_tcp`, IP/TCP checksums, SYN/SYN-ACK/PSH-ACK/FIN state machine) — allows tunneling any app's TCP stream directly inside WireGuard UDP/DERP packets without needing a kernel TUN driver on PS Vita!

### 2.2 Tailscale Control Plane (`ts_core.c`)
- Connects directly from the PS Vita to `controlplane.tailscale.com:80` via `POST /ts2021` (`Upgrade: tailscale-control-protocol`, `X-Tailscale-Handshake: <base64(101B)>`).
- Runs **`Noise_IK_25519_ChaChaPoly_BLAKE2s`** with prologue `"Tailscale Control Protocol v109"` and **big-endian 64-bit record nonces** (`00000000 || BE64(nonce)`).
- Skips Tailscale's **`EarlyPayload`** preamble (`0xFF 0xFF 0xFF 'T' 'S' <uint32 BE len> <JSON>`).
- Runs a minimal streaming **HTTP/2** client (`SETTINGS`, `WINDOW_UPDATE`, `PING`, `HEADERS`, `DATA`):
  1. `POST /machine/register` → returns official `https://login.tailscale.com/a/...` URL (rendered as a QR code on Vita).
  2. `POST /machine/register` with `"Followup": "<AuthURL>"` → long-polls until the user approves via Google/GitHub/Apple/Microsoft on their phone.
  3. **2-step `POST /machine/map`**:
     - Step 1 (`Stream: false, OmitPeers: false`): fetches PS Vita's `100.x.y.z` IP, full `Peers[]` list (`Key`, `Addresses`, `Endpoints`, `HomeDERP`, `AllowedIPs`), and `DERPMap.Regions`.
     - Step 2 (`Stream: true, KeepAlive: true, OmitPeers: true`, with `DiscoKey` + `Hostinfo.NetInfo.PreferredDERP` + `DERPLatency`): registers the Vita in peers' `MagicSock` (`InMagicSock: true`, persistent `Relay: "par"`).

### 2.3 Pure-C TLS 1.3 + Tailscale DERP Relay (`ts_derp.c`)
When a Tailscale peer is behind a NAT router or firewall (e.g., home box or 4G hotspot), direct UDP port 41641 is dropped. `vitavpn.suprx` automatically falls back to **Tailscale DERP over TLS 1.3**:
- **SHA-256 + HMAC-SHA256 + RFC 8446 `HKDF-Expand-Label`**
- **TLS 1.3 Client (`TLS_CHACHA20_POLY1305_SHA256 = 0x1303` + `X25519 = 0x001D`)** reusing `wg_x25519` and `wg_aead_encrypt_n12`!
- Full **16,384-byte RFC 8446 record buffer** (`rx_buf[16384]`) stored in static BSS (zero stack bloat!).
- **DERP Binary Protocol**:
  - `GET /derp` (`Upgrade: DERP`) → `HTTP/1.1 101 Switching Protocols`
  - Reads `FrameServerKey (0x01)` (`8B magic + 32B server_pub`)
  - Sends `FrameClientInfo (0x02)` encrypted with pure-C **XSalsa20-Poly1305 NaCl Box (`ts_nacl_box`)**
  - Reads `FrameServerInfo (0x03)`
  - Sends **`FrameNotePreferred (0x07, len=1, val=1)`** so the DERP server delivers incoming packets to our `node_pub`
  - Exchanges WireGuard packets via `FrameSendPacket (0x04)` / `FrameRecvPacket (0x05)` while auto-replying to `FramePing (0x12)` with `FramePong (0x13)`.

---

## 3. On-Disk Configuration & IPC Files (`ux0:data/VitaVPN/`)

Any third-party PS Vita app or plugin can read or write these plain-text files:

### `ux0:data/VitaVPN/config.ini`
```ini
enabled=1
provider=1
mode=3
bypass_lan=1
server_ip=185.159.157.1
server_port=51820
wg_address=10.2.0.2
wg_pubkey=<base64>
wg_privkey=<base64>
wg_psk=<base64>
ts_user=user@example.com
ts_self_ip=100.x.y.z
ts_use_proxy=0
profile_name=Tailscale-Autonome
```
- `mode`: `0` = SOCKS5, `1` = HTTP CONNECT, `2` = Standalone WireGuard, `3` = Standalone Tailscale (Direct UDP + DERP fallback).
- `vitavpn.suprx` reloads `config.ini` automatically every 2 seconds (no reboot needed when toggling VPN ON/OFF or switching providers!).

### `ux0:data/VitaVPN/tailscale_keys.ini`
```ini
mach_priv=<64-hex>
node_priv=<64-hex>
self_ip=100.x.y.z
login=user@example.com
```

### `ux0:data/VitaVPN/tailscale_peers.ini`
Pipe-delimited (`|`), up to 32 peers (zero-malloc parsing inside `-nostdlib` plugin):
```text
<ts_ip>|<64-hex-node-pubkey>|<ep1_ip:port>|<ep2_ip:port>|<derp_region_id>|<is_exit>|<hostname>|<derp_ipv4>|<derp_hostname>
```

### Diagnostic IPC Files
- `ux0:data/VitaVPN/last_error.txt`: Last unified error code (`VF-0000`, `VF-4002`, `VF-4006`, `VF-4007`, `VF-4008`) written by `vitavpn.suprx`. Apps can read this when `sceNetConnect` returns `< 0` to display the exact VPN failure reason to the user!
- `ux0:data/VitaVPN/last_tunnel.txt`: Last active tunnel route (`TS-DERP -> 100.x.y.z:8096 (#1)` or `WG -> ...`).
- `ux0:data/VitaVPN/action.txt`: Written by `vitavpn_settings.suprx` (`"ts_oauth"` or `"phone_qr"`) before launching `psgm:play?titleid=VVPN00001`.

---

## 4. taiHEN Hook & NID Reference

### `vitavpn.suprx` (`*ALL`)
| Module / Library | Library NID | Function | Function NID |
| :--- | :--- | :--- | :--- |
| `SceSysmodule` | `0x03FCF19D` | `sceSysmoduleLoadModule` | `0x79A0160A` |
| `SceNet` | `0x6BF8B2A2` | `sceNetSocket` | `0xF084FCE3` |
| `SceNet` | `0x6BF8B2A2` | `sceNetConnect` | `0x11E5B6F6` |
| `SceNet` | `0x6BF8B2A2` | `sceNetSend` | `0xE3DD8CD9` |
| `SceNet` | `0x6BF8B2A2` | `sceNetRecv` | `0x023643B7` |
| `SceNet` | `0x6BF8B2A2` | `sceNetSocketClose` | `0x29822B4D` |

### `vitavpn_settings.suprx` (`*NPXS10015`)
Hooks `SceSettings` (`0xCAE9ACE6` load/unload, `0x3D643CE8` XML loader, `0x4D9A9DD0` plugin function table) and `SceSystemSettingsCore` (`0xC436F916` RegMgr virtual keys under `/CONFIG/VITAVPN/*`) to inject the native **Network → VPN** menu without modifying any system files on `vs0:`.

---

## 5. Hard-Won PS Vita Real-Hardware Lessons (Must-Read for Vita Devs!)

If you build PS Vita networking plugins or VPN apps, follow these rules to avoid real-hardware crashes that **never show up in emulators**:

1. **Always compile with `-O2 -fno-tree-vectorize`**: GCC 15 auto-vectorizes loops into ARM NEON `vld1.64 {..}, [rX:64]` instructions that throw a hardware **Data Abort (`C2-12828-1`)** on unaligned 4-byte stack/heap addresses. Audit every binary with:
   ```bash
   arm-vita-eabi-objdump -d my_plugin | grep ":64\]"
   ```
2. **Deferred `SceNet` Import Hooking (`SceNet_stub_weak`)**: Apps that link `SceNet_stub_weak` resolve their `SceNet` import stubs *after* calling `sceSysmoduleLoadModule(SCE_SYSMODULE_NET)`. Always hook `sceSysmoduleLoadModule`, and release + re-hook `taiHookFunctionImport(TAI_MAIN_MODULE, ...)` right after `SCE_SYSMODULE_NET` loads. **Never** call `taiHookFunctionExport("SceNet", ...)` from a `*ALL` plugin — patching the shared `libnet.suprx` export table across `SceShell`/system threads can crash the entire console!
3. **Never put large TLS/crypto buffers on the stack in `-nostdlib` `.suprx` plugins**: Keep `vitavpn.suprx` stack usage `< 2 KB` by storing 16 KB TLS buffers in static BSS, and always guard network hooks with a re-entrancy flag (`g_in_hook`).
4. **Prevent SGX543MP4+ GPU crashes on app exit**: Always call `vita2d_wait_rendering_done(); sceDisplayWaitVblankStart();` *before* `vita2d_free_font()` and `vita2d_fini()`.
5. **Avoid GCC 15 `libpng` `jmp_buf` mismatch**: Use `stb_image.h` with `#define STBI_NO_SIMD` instead of `vita2d_load_PNG_*`.
6. **Avoid 64-bit `/` and `%` in `-nostdlib` `.suprx` plugins**: ARMv7 emits `__aeabi_uldivmod` calls which fail to link under `-nostdlib`. Use 32-bit math or bitshifts.
7. **Always use full 16,384-byte TLS 1.3 record buffers**: RFC 8446 Application Data records can coalesce multiple DERP/TCP packets up to 16 KB. Smaller receive buffers silently truncate JSON/media payloads.
