#include "vitavpn/errors.h"

const char *vvpn_err_code(VvpnErr err) {
    switch (err) {
        case VF_OK:                    return "VF-0000";
        case VF_ERR_WIFI_DISCONNECTED: return "VF-1001";
        case VF_ERR_DNS_FAILED:        return "VF-1002";
        case VF_ERR_SOCKET_CREATE:     return "VF-1003";
        case VF_ERR_TCP_CONNECT:       return "VF-1004";
        case VF_ERR_HTTP_SEND:         return "VF-1005";
        case VF_ERR_HTTP_EMPTY:        return "VF-1006";
        case VF_ERR_TLS_TRANSPORT:     return "VF-1007";
        case VF_ERR_INVALID_URL:       return "VF-1008";
        case VF_ERR_JF_HTTP:           return "VF-2001";
        case VF_ERR_JF_JSON:           return "VF-2002";
        case VF_ERR_JF_AUTH_REJECTED:  return "VF-2003";
        case VF_ERR_JF_NO_TOKEN:       return "VF-2004";
        case VF_ERR_JF_VIEWS:          return "VF-2005";
        case VF_ERR_MEDIA_VIDEO:       return "VF-3001";
        case VF_ERR_MEDIA_HLS:         return "VF-3002";
        case VF_ERR_MEDIA_AUDIO:       return "VF-3003";
        case VF_ERR_VPN_WG_CONF:       return "VF-4001";
        case VF_ERR_VPN_WG_HANDSHAKE:  return "VF-4002";
        case VF_ERR_VPN_TS_NOISE:      return "VF-4003";
        case VF_ERR_VPN_TS_AUTH:       return "VF-4004";
        case VF_ERR_VPN_TS_MAP:        return "VF-4005";
        case VF_ERR_VPN_TS_PEER_UDP:   return "VF-4006";
        case VF_ERR_VPN_PROXY_HS:      return "VF-4007";
        case VF_ERR_VPN_TS_NO_PEER:    return "VF-4008";
        case VF_ERR_SYS_TAI_COPY:      return "VF-5001";
        case VF_ERR_SYS_TAI_CONFIG:    return "VF-5002";
        case VF_ERR_SYS_IO:            return "VF-5003";
        case VF_ERR_SYS_OOM:           return "VF-5004";
        default:                       return "VF-9999";
    }
}

static const char *pick4(VvpnLang l, const char *en, const char *fr, const char *pt, const char *es) {
    if (l == VVPN_LANG_FR) return fr;
    if (l == VVPN_LANG_PT) return pt;
    if (l == VVPN_LANG_ES) return es;
    return en;
}

const char *vvpn_err_desc_lang(VvpnLang lang, VvpnErr err) {
    if ((unsigned)lang >= (unsigned)VVPN_LANG_COUNT) lang = VVPN_LANG_EN;
    switch (err) {
        case VF_OK:                    return "OK";
        case VF_ERR_WIFI_DISCONNECTED: return pick4(lang, "Wi-Fi not connected", "Wi-Fi non connecte", "Wi-Fi desligado", "Wi-Fi no conectado");
        case VF_ERR_DNS_FAILED:        return pick4(lang, "DNS resolution failed", "Resolution DNS echouee", "Falha na resolucao DNS", "Fallo de resolucion DNS");
        case VF_ERR_SOCKET_CREATE:     return pick4(lang, "Socket creation failed", "Creation socket echouee", "Falha ao criar socket", "Fallo al crear socket");
        case VF_ERR_TCP_CONNECT:       return pick4(lang, "TCP connect failed", "Connexion TCP echouee", "Falha na ligacao TCP", "Fallo de conexion TCP");
        case VF_ERR_HTTP_SEND:         return pick4(lang, "HTTP send failed", "Envoi HTTP echoue", "Falha ao enviar HTTP", "Fallo al enviar HTTP");
        case VF_ERR_HTTP_EMPTY:        return pick4(lang, "Empty HTTP response", "Reponse HTTP vide", "Resposta HTTP vazia", "Respuesta HTTP vacia");
        case VF_ERR_TLS_TRANSPORT:     return pick4(lang, "HTTPS/TLS transport error", "Erreur transport HTTPS/TLS", "Erro de transporte HTTPS/TLS", "Error de transporte HTTPS/TLS");
        case VF_ERR_INVALID_URL:       return pick4(lang, "Invalid server URL/IP", "URL ou IP serveur invalide", "URL ou IP do servidor invalido", "URL o IP del servidor invalida");
        case VF_ERR_JF_HTTP:           return pick4(lang, "Jellyfin HTTP error", "Erreur HTTP Jellyfin", "Erro HTTP do Jellyfin", "Error HTTP de Jellyfin");
        case VF_ERR_JF_JSON:           return pick4(lang, "Invalid Jellyfin JSON", "JSON Jellyfin invalide", "JSON Jellyfin invalido", "JSON de Jellyfin invalido");
        case VF_ERR_JF_AUTH_REJECTED:  return pick4(lang, "Jellyfin login rejected", "Identifiants Jellyfin refuses", "Login Jellyfin rejeitado", "Inicio de sesion rechazado");
        case VF_ERR_JF_NO_TOKEN:       return pick4(lang, "Missing Jellyfin token", "Token Jellyfin absent", "Token Jellyfin em falta", "Falta token de Jellyfin");
        case VF_ERR_JF_VIEWS:          return pick4(lang, "Library load failed", "Chargement bibliotheque echoue", "Falha ao carregar biblioteca", "Fallo al cargar biblioteca");
        case VF_ERR_MEDIA_VIDEO:       return pick4(lang, "Video stream failed", "Echec lecture video", "Falha ao reproduzir video", "Fallo al reproducir video");
        case VF_ERR_MEDIA_HLS:         return pick4(lang, "HLS transcode failed", "Echec transcodage HLS", "Falha na transcodificacao HLS", "Fallo de transcodificacion HLS");
        case VF_ERR_MEDIA_AUDIO:       return pick4(lang, "Audio stream failed", "Echec lecture audio", "Falha ao reproduzir audio", "Fallo al reproducir audio");
        case VF_ERR_VPN_WG_CONF:       return pick4(lang, "Invalid WireGuard .conf", "Fichier .conf WireGuard invalide", "Ficheiro .conf WireGuard invalido", "Archivo .conf WireGuard invalido");
        case VF_ERR_VPN_WG_HANDSHAKE:  return pick4(lang, "WireGuard handshake failed", "Handshake WireGuard echoue", "Falha no handshake WireGuard", "Fallo de handshake WireGuard");
        case VF_ERR_VPN_TS_NOISE:      return pick4(lang, "Tailscale Noise_IK/H2 failed", "Handshake Noise_IK/H2 Tailscale echoue", "Falha Noise_IK/H2 Tailscale", "Fallo Noise_IK/H2 de Tailscale");
        case VF_ERR_VPN_TS_AUTH:       return pick4(lang, "Tailscale OAuth not approved", "Connexion OAuth Tailscale non validee", "OAuth Tailscale nao aprovado", "OAuth de Tailscale no aprobado");
        case VF_ERR_VPN_TS_MAP:        return pick4(lang, "Tailscale /machine/map failed", "Sync /machine/map Tailscale echouee", "Falha em /machine/map Tailscale", "Fallo en /machine/map Tailscale");
        case VF_ERR_VPN_TS_PEER_UDP:   return pick4(lang, "No direct Tailscale UDP reply", "Pas de reponse UDP Tailscale directe", "Sem resposta UDP direta Tailscale", "Sin respuesta UDP directa Tailscale");
        case VF_ERR_VPN_PROXY_HS:      return pick4(lang, "SOCKS5/HTTP proxy failed", "Handshake proxy SOCKS5/HTTP echoue", "Falha no proxy SOCKS5/HTTP", "Fallo en proxy SOCKS5/HTTP");
        case VF_ERR_VPN_TS_NO_PEER:    return pick4(lang, "Tailscale peer not found", "Appareil Tailscale introuvable", "Dispositivo Tailscale nao encontrado", "Dispositivo Tailscale no encontrado");
        case VF_ERR_SYS_TAI_COPY:      return pick4(lang, "Copy to ur0:tai/ failed", "Copie vers ur0:tai/ echouee", "Falha ao copiar para ur0:tai/", "Fallo al copiar en ur0:tai/");
        case VF_ERR_SYS_TAI_CONFIG:    return pick4(lang, "Write ur0:tai/config.txt failed", "Ecriture ur0:tai/config.txt echouee", "Falha ao gravar ur0:tai/config.txt", "Fallo al escribir ur0:tai/config.txt");
        case VF_ERR_SYS_IO:            return pick4(lang, "Storage I/O error", "Erreur lecture/ecriture stockage", "Erro de armazenamento I/O", "Error de lectura/escritura");
        case VF_ERR_SYS_OOM:           return pick4(lang, "Out of memory", "Memoire insuffisante", "Memoria insuficiente", "Memoria insuficiente");
        default:                       return "Unknown error";
    }
}

const char *vvpn_err_desc(VvpnErr err) {
    return vvpn_err_desc_lang(vvpn_i18n_get_lang(), err);
}

static size_t eapp(char *dst, size_t cap, size_t pos, const char *s) {
    if (!s) return pos;
    while (*s && pos + 1 < cap) dst[pos++] = *s++;
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

void vvpn_err_format_lang(VvpnLang lang, VvpnErr err, const char *detail, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    size_t pos = 0;
    pos = eapp(out, out_sz, pos, "[");
    pos = eapp(out, out_sz, pos, vvpn_err_code(err));
    pos = eapp(out, out_sz, pos, "] ");
    pos = eapp(out, out_sz, pos, vvpn_err_desc_lang(lang, err));
    if (detail && detail[0]) {
        pos = eapp(out, out_sz, pos, " (");
        pos = eapp(out, out_sz, pos, detail);
        eapp(out, out_sz, pos, ")");
    }
}

void vvpn_err_format(VvpnErr err, const char *detail, char *out, size_t out_sz) {
    vvpn_err_format_lang(vvpn_i18n_get_lang(), err, detail, out, out_sz);
}
