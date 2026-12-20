# Unified Error Codes (`VF-xxxx`) — JellyXMB & VitaVPN

All PS Vita apps (`JellyXMB`, `VitaVPN-Installer`) and system plugins (`vitavpn.suprx`) share a unified error code catalog (`vitavpn/errors.h`) localized in **EN / FR / PT / ES**.

| Code | Category | English | Français | Português | Español |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **`VF-0000`** | OK | Success | Succès | Sucesso | Éxito |
| **`VF-1001`** | Network | Wi-Fi not connected | Wi-Fi non connecté | Wi-Fi desligado | Wi-Fi no conectado |
| **`VF-1002`** | Network | DNS resolution failed | Résolution DNS échouée | Falha na resolução DNS | Fallo de resolución DNS |
| **`VF-1003`** | Network | Socket creation failed | Création socket échouée | Falha ao criar socket | Fallo al crear socket |
| **`VF-1004`** | Network | TCP connect failed | Connexion TCP échouée | Falha na ligação TCP | Fallo de conexión TCP |
| **`VF-1005`** | Network | HTTP send failed | Envoi HTTP échoué | Falha ao enviar HTTP | Fallo al enviar HTTP |
| **`VF-1006`** | Network | Empty HTTP response | Réponse HTTP vide | Resposta HTTP vazia | Respuesta HTTP vacía |
| **`VF-1007`** | Network | HTTPS/TLS transport error | Erreur transport HTTPS/TLS | Erro HTTPS/TLS | Error HTTPS/TLS |
| **`VF-1008`** | Network | Invalid server URL/IP | URL ou IP serveur invalide | URL ou IP inválido | URL o IP inválida |
| **`VF-2001`** | Jellyfin | Jellyfin HTTP error | Erreur HTTP Jellyfin | Erro HTTP Jellyfin | Error HTTP Jellyfin |
| **`VF-2002`** | Jellyfin | Invalid Jellyfin JSON | JSON Jellyfin invalide | JSON Jellyfin inválido | JSON Jellyfin inválido |
| **`VF-2003`** | Jellyfin | Jellyfin login rejected | Identifiants refusés | Login rejeitado | Login rechazado |
| **`VF-2004`** | Jellyfin | Missing Jellyfin token | Token Jellyfin absent | Token em falta | Falta token |
| **`VF-2005`** | Jellyfin | Library load failed | Chargement bibliothèque échoué | Falha na biblioteca | Fallo en biblioteca |
| **`VF-3001`** | Media | Video stream failed | Échec lecture vidéo | Falha no vídeo | Fallo de video |
| **`VF-3002`** | Media | HLS transcode failed | Échec transcodage HLS | Falha no HLS | Fallo de HLS |
| **`VF-3003`** | Media | Audio stream failed | Échec lecture audio | Falha no áudio | Fallo de audio |
| **`VF-4001`** | VitaVPN | Invalid WireGuard `.conf` | `.conf` WireGuard invalide | `.conf` WireGuard inválido | `.conf` WireGuard inválido |
| **`VF-4002`** | VitaVPN | WireGuard handshake failed | Handshake WireGuard échoué | Falha handshake WireGuard | Fallo handshake WireGuard |
| **`VF-4003`** | VitaVPN | Tailscale Noise_IK/H2 failed | Noise_IK/H2 Tailscale échoué | Falha Noise_IK/H2 Tailscale | Fallo Noise_IK/H2 Tailscale |
| **`VF-4004`** | VitaVPN | Tailscale OAuth not approved | OAuth Tailscale non validé | OAuth Tailscale não aprovado | OAuth Tailscale no aprobado |
| **`VF-4005`** | VitaVPN | Tailscale `/machine/map` failed | Sync `/machine/map` échouée | Falha `/machine/map` | Fallo `/machine/map` |
| **`VF-4006`** | VitaVPN | No direct Tailscale UDP reply | Pas de réponse UDP directe | Sem resposta UDP direta | Sin respuesta UDP directa |
| **`VF-4007`** | VitaVPN | SOCKS5/HTTP proxy failed | Proxy SOCKS5/HTTP échoué | Falha proxy SOCKS5/HTTP | Fallo proxy SOCKS5/HTTP |
| **`VF-4008`** | VitaVPN | Tailscale peer not found | Appareil Tailscale introuvable | Peer Tailscale não encontrado | Peer Tailscale no encontrado |
| **`VF-5001`** | System | Copy to `ur0:tai/` failed | Copie `ur0:tai/` échouée | Falha ao copiar `ur0:tai/` | Fallo al copiar `ur0:tai/` |
| **`VF-5002`** | System | Write `ur0:tai/config.txt` failed | Écriture `config.txt` échouée | Falha ao gravar `config.txt` | Fallo al escribir `config.txt` |
| **`VF-5003`** | System | Storage I/O error | Erreur stockage | Erro de armazenamento | Error de almacenamiento |
| **`VF-5004`** | System | Out of memory | Mémoire insuffisante | Memória insuficiente | Memoria insuficiente |
