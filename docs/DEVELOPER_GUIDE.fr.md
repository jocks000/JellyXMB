# Guide Développeur `libvitavpn` (Français)

> Langues : [English](LIBVITAVPN_DEVELOPER_GUIDE.md) | **Français** | Architecture : [VITAVPN_ARCHITECTURE.md](VITAVPN_ARCHITECTURE.md) | Codes d'erreur : [ERRORS.md](../platforms/vitavpn/sdk/ERRORS.md)

`libvitavpn` est un SDK C pur, modulaire et sans dépendance externe pour **PlayStation Vita** (et tests PC x86_64/Linux) permettant de :
1. **Créer de nouveaux clients ou plugins VPN 100 % autonomes** (Mullvad, NordLynx, IVPN, Headscale, ZeroTier, Shadowsocks, tunnels custom) en quelques minutes.
2. **Rendre n'importe quel homebrew PS Vita compatible avec VitaVPN**, avec les codes d'erreur unifiés **`VF-xxxx`** et la traduction intégrée **EN / FR / PT / ES**.
3. **Réutiliser une stack crypto & réseau éprouvée sur vraie console** dans les plugins taiHEN `-nostdlib` (`NEON_:64 = 0`, 0 warning).

---

## 1. Installation

### Option A : Archive précompilée (Recommandé)
Télécharge **`libvitavpn-sdk-v1.3.0.zip`** dans les [GitHub Releases](https://github.com/jocks000/JellyXMB/releases) et extrais-le dans ton projet VitaSDK :

```cmake
target_include_directories(mon_app PRIVATE third_party/libvitavpn/include)
target_link_libraries(mon_app PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libvitavpn/lib/psvita/libvitavpn.a"
)
```

### Option B : Sous-dossier CMake (depuis les sources)
```cmake
add_subdirectory(platforms/vitavpn/sdk)
target_link_libraries(mon_app PRIVATE vitavpn)
# Ou uniquement certains modules :
# target_link_libraries(mon_plugin PRIVATE vitavpn_crypto vitavpn_net)
```

---

## 2. Modules & Exemples d'utilisation

### 2.1 Handshake WireGuard autonome à partir d'un `.conf` (`crypto.h` + `net.h`)
Compatible avec **ProtonVPN, Mullvad, NordLynx, IVPN, WireGuard auto-hébergé** :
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
}
```

### 2.2 Tunneliser WireGuard à travers n'importe quel NAT via TLS 1.3 + DERP (`ts_derp.h`)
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

### 2.3 Ajouter un nouveau fournisseur VPN (`provider.h`)
Voir le modèle complet prêt à compiler dans [custom_vpn_template.c](../platforms/vitavpn/sdk/examples/custom_vpn_template.c).
```c
static const VvpnProvider g_mon_vpn = {
    .id           = "mullvad",
    .display_name = "Mullvad VPN (WireGuard)",
    .protocol     = VVPN_PROTO_WIREGUARD,
    .auth_type    = VVPN_AUTH_WG_CONF,
    .default_port = 51820,
    .init         = my_vpn_init,
    .connect_peer = my_vpn_connect
};
vvpn_register_provider(&g_mon_vpn);
```

### 2.4 Localisation EN / FR / PT / ES + Codes d'erreur unifiés `VF-xxxx`
```c
#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include "vitavpn/vitavpn.h"

int sys_lang = 1;
if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys_lang) >= 0) {
    vvpn_i18n_set_lang(vvpn_i18n_from_vita_syslang(sys_lang));
}

char err[160];
vvpn_err_format(VF_ERR_VPN_TS_PEER_UDP, "server", err, sizeof(err));
/* FR: "[VF-4006] Pas de reponse UDP Tailscale directe (server)" */
```

---

## 3. Rendre ton homebrew PS Vita 100 % compatible avec VitaVPN

1. Utilise les appels **`sceNetSocket` / `sceNetConnect` / `sceNetSend` / `sceNetRecv` / `sceNetSocketClose`** bloquants (interceptés automatiquement par `vitavpn.suprx` dès que `sceSysmoduleLoadModule(SCE_SYSMODULE_NET)` se charge).
2. Si tu utilises **`libcurl`**, configure `CURLOPT_IPRESOLVE = CURL_IPRESOLVE_V4` et `CURLOPT_NOSIGNAL = 1L`, et n'applique pas de `CURLOPT_PROXY` en mode `2` (WireGuard) ou `3` (Tailscale).
3. En cas d'échec de `sceNetConnect`, lis `ux0:data/VitaVPN/last_error.txt` pour remonter immédiatement les codes **`VF-400x`** à l'utilisateur !
4. **Règles matérielles PS Vita** : compile toujours avec `-O2 -fno-tree-vectorize` (0 piège NEON `:64`), évite les gros buffers sur la pile dans les `.suprx`, et appelle `vita2d_wait_rendering_done(); sceDisplayWaitVblankStart();` avant de quitter `vita2d`.
