#include "jellyfin.h"
#include "assets.h"
#include "cJSON.h"
#include "vitavpn/errors.h"

#include <curl/curl.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NET_MEMORY_SIZE (1 * 1024 * 1024)
#define MAX_HTTP_BUF    (2 * 1024 * 1024)

static void   *g_net_mem   = NULL;
static CURL   *g_curl      = NULL;
static SceUID  g_net_mtx   = -1;
static bool    g_net_ready = false;

typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
} MemBuf;

static size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t add = size * nmemb;
    MemBuf *mb = (MemBuf *)userdata;
    if (mb->size + add + 1 > mb->cap) {
        size_t new_cap = (mb->cap == 0) ? 8192 : mb->cap * 2;
        while (new_cap < mb->size + add + 1) new_cap *= 2;
        if (new_cap > MAX_HTTP_BUF) return 0;
        uint8_t *tmp = (uint8_t *)realloc(mb->data, new_cap);
        if (!tmp) return 0;
        mb->data = tmp;
        mb->cap  = new_cap;
    }
    memcpy(mb->data + mb->size, ptr, add);
    mb->size += add;
    mb->data[mb->size] = '\0';
    return add;
}

bool jellyfin_net_init(void) {
    if (g_net_ready) return true;

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);

    g_net_mem = malloc(NET_MEMORY_SIZE);
    if (!g_net_mem) return false;

    SceNetInitParam param;
    param.memory = g_net_mem;
    param.size   = NET_MEMORY_SIZE;
    param.flags  = 0;
    sceNetInit(&param);
    sceNetCtlInit();

    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_curl = curl_easy_init();
    g_net_mtx = sceKernelCreateMutex("vf_net_mtx", 0, 0, NULL);
    g_net_ready = true;
    return true;
}

void jellyfin_net_shutdown(void) {
    if (!g_net_ready) return;
    if (g_net_mtx >= 0) {
        sceKernelDeleteMutex(g_net_mtx);
        g_net_mtx = -1;
    }
    if (g_curl) {
        curl_easy_cleanup(g_curl);
        g_curl = NULL;
    }
    curl_global_cleanup();
    sceNetCtlTerm();
    sceNetTerm();
    free(g_net_mem);
    g_net_mem = NULL;
    g_net_ready = false;
}

static void build_auth_header(const JellyXMBConfig *cfg, char *dst, size_t dst_sz) {
    if (cfg->access_token[0]) {
        snprintf(dst, dst_sz,
            "X-Emby-Authorization: MediaBrowser Client=\"JellyXMB\", Device=\"PS Vita\", "
            "DeviceId=\"%s\", Version=\"0.1.0\", Token=\"%s\"",
            cfg->device_id, cfg->access_token);
    } else {
        snprintf(dst, dst_sz,
            "X-Emby-Authorization: MediaBrowser Client=\"JellyXMB\", Device=\"PS Vita\", "
            "DeviceId=\"%s\", Version=\"0.1.0\"",
            cfg->device_id);
    }
}

static void apply_vitavpn_proxy(CURL *curl, const char *url) {
    FILE *f = fopen("ux0:data/VitaVPN/config.ini", "r");
    if (!f) return;
    int enabled = 0, mode = 0, bypass_lan = 1, port = 0;
    char ip[48] = {0}, user[64] = {0}, pass[64] = {0}, line[192];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (strcmp(k, "enabled") == 0) enabled = atoi(v);
        else if (strcmp(k, "mode") == 0) mode = atoi(v);
        else if (strcmp(k, "bypass_lan") == 0) bypass_lan = atoi(v);
        else if (strcmp(k, "server_ip") == 0) snprintf(ip, sizeof(ip), "%s", v);
        else if (strcmp(k, "server_port") == 0) port = atoi(v);
        else if (strcmp(k, "username") == 0) snprintf(user, sizeof(user), "%s", v);
        else if (strcmp(k, "password") == 0) snprintf(pass, sizeof(pass), "%s", v);
    }
    fclose(f);
    if (!enabled || (mode != 0 && mode != 1) || !ip[0] || port <= 0) return;
    if (bypass_lan && url) {
        const char *h = strstr(url, "://");
        h = h ? (h + 3) : url;
        if (strncmp(h, "192.168.", 8) == 0 || strncmp(h, "10.", 3) == 0 ||
            strncmp(h, "127.", 4) == 0 || strncmp(h, "localhost", 9) == 0) {
            return;
        }
    }
    char proxy_url[96];
    snprintf(proxy_url, sizeof(proxy_url), "%s://%s:%d", (mode == 1) ? "http" : "socks5h", ip, port);
    curl_easy_setopt(curl, CURLOPT_PROXY, proxy_url);
    if (user[0]) {
        char up[144];
        snprintf(up, sizeof(up), "%s:%s", user, pass);
        curl_easy_setopt(curl, CURLOPT_PROXYUSERPWD, up);
    }
}

static void build_clean_url(const char *server_url, const char *path, char *out, size_t out_sz) {
    char clean[256];
    const char *s = server_url ? server_url : "";
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    snprintf(clean, sizeof(clean), "%s", s);
    size_t len = strlen(clean);
    while (len > 0 && (clean[len - 1] == ' ' || clean[len - 1] == '\t' || clean[len - 1] == '\r' || clean[len - 1] == '\n' || clean[len - 1] == '/')) {
        clean[--len] = '\0';
    }
    if (strstr(clean, "://") == NULL) {
        snprintf(out, out_sz, "http://%s%s", clean, path ? path : "");
    } else {
        snprintf(out, out_sz, "%s%s", clean, path ? path : "");
    }
}

static bool mb_append(MemBuf *mb, const void *ptr, size_t add) {
    if (add == 0) return true;
    if (mb->size + add + 1 > mb->cap) {
        size_t new_cap = (mb->cap == 0) ? 8192 : mb->cap * 2;
        while (new_cap < mb->size + add + 1) new_cap *= 2;
        if (new_cap > MAX_HTTP_BUF) return false;
        uint8_t *tmp = (uint8_t *)realloc(mb->data, new_cap);
        if (!tmp) return false;
        mb->data = tmp;
        mb->cap  = new_cap;
    }
    memcpy(mb->data + mb->size, ptr, add);
    mb->size += add;
    mb->data[mb->size] = '\0';
    return true;
}

static int scenet_resolve_v4(const char *host, SceNetInAddr *out) {
    if (sceNetInetPton(SCE_NET_AF_INET, host, out) == 1) return 0;
    int rid = sceNetResolverCreate("vf_dns", NULL, 0);
    if (rid < 0) return -1;
    int r = sceNetResolverStartNtoa(rid, host, out, 0, 0, 0);
    sceNetResolverDestroy(rid);
    return (r >= 0) ? 0 : -1;
}

static bool scenet_send_all(int sock, const uint8_t *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = sceNetSend(sock, buf + sent, (unsigned int)(len - sent), 0);
        if (r <= 0) return false;
        sent += (size_t)r;
    }
    return true;
}

static void decode_chunked_inplace(MemBuf *mb) {
    if (!mb->data || mb->size == 0) return;
    uint8_t *src = mb->data;
    size_t slen = mb->size;
    size_t rpos = 0, wpos = 0;
    while (rpos < slen) {
        size_t csz = 0;
        bool got_hex = false;
        while (rpos < slen) {
            char c = (char)src[rpos];
            if (c >= '0' && c <= '9') { csz = (csz << 4) | (size_t)(c - '0'); got_hex = true; rpos++; }
            else if (c >= 'a' && c <= 'f') { csz = (csz << 4) | (size_t)(c - 'a' + 10); got_hex = true; rpos++; }
            else if (c >= 'A' && c <= 'F') { csz = (csz << 4) | (size_t)(c - 'A' + 10); got_hex = true; rpos++; }
            else break;
        }
        while (rpos < slen && src[rpos] != '\n') rpos++;
        if (rpos < slen) rpos++;
        if (!got_hex || csz == 0) break;
        if (rpos + csz > slen) csz = slen - rpos;
        memmove(src + wpos, src + rpos, csz);
        wpos += csz;
        rpos += csz;
        if (rpos < slen && src[rpos] == '\r') rpos++;
        if (rpos < slen && src[rpos] == '\n') rpos++;
    }
    mb->size = wpos;
    src[wpos] = '\0';
}

static bool read_vpn_last_err(char *out, size_t out_sz) {
    out[0] = '\0';
    FILE *f = fopen("ux0:data/VitaVPN/last_error.txt", "r");
    if (!f) return false;
    size_t n = fread(out, 1, out_sz - 1, f);
    fclose(f);
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\r' || out[n - 1] == '\n' || out[n - 1] == ' ')) out[--n] = '\0';
    return (out[0] && strcmp(out, "VF-0000") != 0);
}

static long http_request_scenet(const JellyXMBConfig *cfg, const char *method, const char *full_url,
                                const char *post_body, MemBuf *out, char *err_buf, size_t err_sz) {
    if (strncasecmp(full_url, "http://", 7) != 0) return -2;
    const char *hp = full_url + 7;
    const char *slash = strchr(hp, '/');
    const char *req_path = slash ? slash : "/";
    size_t hplen = slash ? (size_t)(slash - hp) : strlen(hp);
    if (hplen == 0 || hplen >= 128) {
        if (err_buf && err_sz > 0) vvpn_err_format(VF_ERR_INVALID_URL, cfg->server_url, err_buf, err_sz);
        return -1;
    }

    char host[128];
    int port = 80;
    const char *col = NULL;
    for (size_t i = 0; i < hplen; i++) {
        if (hp[i] == ':') col = hp + i;
    }
    if (col) {
        size_t hl = (size_t)(col - hp);
        if (hl == 0 || hl >= sizeof(host)) {
            if (err_buf && err_sz > 0) vvpn_err_format(VF_ERR_INVALID_URL, cfg->server_url, err_buf, err_sz);
            return -1;
        }
        memcpy(host, hp, hl);
        host[hl] = '\0';
        port = atoi(col + 1);
        if (port <= 0 || port > 65535) port = 80;
    } else {
        memcpy(host, hp, hplen);
        host[hplen] = '\0';
    }

    int net_state = 0;
    if (sceNetCtlInetGetState(&net_state) >= 0 && net_state != SCE_NETCTL_STATE_CONNECTED) {
        if (err_buf && err_sz > 0) vvpn_err_format(VF_ERR_WIFI_DISCONNECTED, NULL, err_buf, err_sz);
        return -1;
    }

    SceNetInAddr ip;
    if (scenet_resolve_v4(host, &ip) < 0) {
        if (err_buf && err_sz > 0) vvpn_err_format(VF_ERR_DNS_FAILED, host, err_buf, err_sz);
        return -1;
    }

    int sock = sceNetSocket("vf_http", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (sock < 0) {
        if (err_buf && err_sz > 0) vvpn_err_format(VF_ERR_SOCKET_CREATE, NULL, err_buf, err_sz);
        return -1;
    }

    int tmo = 6000000;
    sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));

    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)port);
    sa.sin_addr = ip;

    int cr = sceNetConnect(sock, (const SceNetSockaddr *)&sa, sizeof(sa));
    if (cr < 0) {
        sceNetSocketClose(sock);
        if (err_buf && err_sz > 0) {
            char vpn_err[24], det[160];
            if (read_vpn_last_err(vpn_err, sizeof(vpn_err))) {
                VvpnErr ve = VF_ERR_TCP_CONNECT;
                if (strcmp(vpn_err, "VF-4002") == 0) ve = VF_ERR_VPN_WG_HANDSHAKE;
                else if (strcmp(vpn_err, "VF-4006") == 0) ve = VF_ERR_VPN_TS_PEER_UDP;
                else if (strcmp(vpn_err, "VF-4007") == 0) ve = VF_ERR_VPN_PROXY_HS;
                else if (strcmp(vpn_err, "VF-4008") == 0) ve = VF_ERR_VPN_TS_NO_PEER;
                snprintf(det, sizeof(det), "%s:%d", host, port);
                vvpn_err_format(ve, det, err_buf, err_sz);
            } else {
                snprintf(det, sizeof(det), "%s:%d 0x%08X", host, port, (unsigned int)cr);
                vvpn_err_format(VF_ERR_TCP_CONNECT, det, err_buf, err_sz);
            }
        }
        return -1;
    }

    char auth_hdr[384];
    build_auth_header(cfg, auth_hdr, sizeof(auth_hdr));
    size_t blen = post_body ? strlen(post_body) : 0;

    char req[1536];
    int rlen = snprintf(req, sizeof(req),
        "%s %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "%s\r\n"
        "Accept: application/json\r\n"
        "Accept-Encoding: identity\r\n"
        "Connection: close\r\n",
        method, req_path, host, port, auth_hdr);
    if (cfg->access_token[0]) {
        rlen += snprintf(req + rlen, sizeof(req) - (size_t)rlen, "X-Emby-Token: %s\r\n", cfg->access_token);
    }
    if (post_body) {
        rlen += snprintf(req + rlen, sizeof(req) - (size_t)rlen,
            "Content-Type: application/json\r\nContent-Length: %u\r\n", (unsigned int)blen);
    }
    rlen += snprintf(req + rlen, sizeof(req) - (size_t)rlen, "\r\n");

    bool ok_send = scenet_send_all(sock, (const uint8_t *)req, (size_t)rlen);
    if (ok_send && post_body && blen > 0) {
        ok_send = scenet_send_all(sock, (const uint8_t *)post_body, blen);
    }
    if (!ok_send) {
        sceNetSocketClose(sock);
        if (err_buf && err_sz > 0) vvpn_err_format(VF_ERR_HTTP_SEND, host, err_buf, err_sz);
        return -1;
    }

    MemBuf raw;
    memset(&raw, 0, sizeof(raw));
    uint8_t tmp[4096];
    int hdr_end = -1;
    long content_len = -1;
    bool chunked = false;
    while (1) {
        int r = sceNetRecv(sock, tmp, sizeof(tmp), 0);
        if (r <= 0) break;
        if (!mb_append(&raw, tmp, (size_t)r)) break;
        if (hdr_end < 0 && raw.size >= 4) {
            char *eoh = strstr((char *)raw.data, "\r\n\r\n");
            if (eoh) {
                hdr_end = (int)(eoh - (char *)raw.data) + 4;
                char *cl = strstr((char *)raw.data, "Content-Length:");
                if (!cl) cl = strstr((char *)raw.data, "content-length:");
                if (cl && cl < eoh) content_len = atol(cl + 15);
                char *te = strstr((char *)raw.data, "Transfer-Encoding:");
                if (!te) te = strstr((char *)raw.data, "transfer-encoding:");
                if (te && te < eoh) {
                    char *chk = strstr(te, "chunked");
                    if (chk && chk < eoh) chunked = true;
                }
            }
        }
        if (hdr_end >= 0 && content_len >= 0 && (long)(raw.size - (size_t)hdr_end) >= content_len) {
            break;
        }
    }
    sceNetSocketClose(sock);

    if (hdr_end < 0 || !raw.data) {
        free(raw.data);
        if (err_buf && err_sz > 0) vvpn_err_format(VF_ERR_HTTP_EMPTY, host, err_buf, err_sz);
        return -1;
    }

    long http_code = 0;
    const char *sp = strchr((const char *)raw.data, ' ');
    if (sp) http_code = atol(sp + 1);

    size_t body_len = raw.size - (size_t)hdr_end;
    if (content_len >= 0 && (size_t)content_len < body_len) body_len = (size_t)content_len;
    if (body_len > 0) {
        mb_append(out, raw.data + hdr_end, body_len);
        if (chunked) decode_chunked_inplace(out);
    }
    free(raw.data);
    return http_code;
}

static long http_request(const JellyXMBConfig *cfg, const char *path, const char *post_body, MemBuf *out, char *err_buf, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    if (g_net_mtx >= 0) sceKernelLockMutex(g_net_mtx, 1, NULL);
    vvpn_i18n_set_lang(vvpn_i18n_from_code(cfg->language));
    char url[512];
    build_clean_url(cfg->server_url, path, url, sizeof(url));

    if (strncasecmp(url, "http://", 7) == 0) {
        long sc = http_request_scenet(cfg, post_body ? "POST" : "GET", url, post_body, out, err_buf, err_sz);
        if (sc != 301 && sc != 302 && sc != 307 && sc != 308) {
            if (g_net_mtx >= 0) sceKernelUnlockMutex(g_net_mtx, 1);
            return sc;
        }
        free(out->data);
        memset(out, 0, sizeof(*out));
    }

    if (!g_curl) g_curl = curl_easy_init();
    if (!g_curl) {
        if (g_net_mtx >= 0) sceKernelUnlockMutex(g_net_mtx, 1);
        return -1;
    }

    curl_easy_reset(g_curl);

    struct curl_slist *headers = NULL;
    char auth_hdr[384];
    build_auth_header(cfg, auth_hdr, sizeof(auth_hdr));
    headers = curl_slist_append(headers, auth_hdr);
    headers = curl_slist_append(headers, "Accept: application/json");
    if (cfg->access_token[0]) {
        char tok_hdr[128];
        snprintf(tok_hdr, sizeof(tok_hdr), "X-Emby-Token: %s", cfg->access_token);
        headers = curl_slist_append(headers, tok_hdr);
    }
    if (post_body) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        curl_easy_setopt(g_curl, CURLOPT_POSTFIELDS, post_body);
    }

    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(g_curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(g_curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(g_curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 12L);
    curl_easy_setopt(g_curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYHOST, 0L);
    apply_vitavpn_proxy(g_curl, url);

    CURLcode res = curl_easy_perform(g_curl);
    long http_code = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &http_code);
    } else if (err_buf && err_sz > 0) {
        vvpn_err_format(VF_ERR_TLS_TRANSPORT, curl_easy_strerror(res), err_buf, err_sz);
    }

    curl_slist_free_all(headers);
    if (g_net_mtx >= 0) sceKernelUnlockMutex(g_net_mtx, 1);
    return (res == CURLE_OK) ? http_code : -1;
}

bool jellyfin_ping(const JellyXMBConfig *cfg, JellyfinStatus *status) {
    memset(status, 0, sizeof(*status));
    vvpn_i18n_set_lang(vvpn_i18n_from_code(cfg->language));
    MemBuf mb;
    long code = http_request(cfg, "/System/Info/Public", NULL, &mb, status->last_error, sizeof(status->last_error));
    if (code != 200 || !mb.data) {
        if (!status->last_error[0]) {
            char hbuf[24];
            snprintf(hbuf, sizeof(hbuf), "HTTP %ld", code);
            vvpn_err_format(VF_ERR_JF_HTTP, hbuf, status->last_error, sizeof(status->last_error));
        }
        free(mb.data);
        return false;
    }

    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) {
        vvpn_err_format(VF_ERR_JF_JSON, NULL, status->last_error, sizeof(status->last_error));
        return false;
    }

    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "ServerName");
    const cJSON *ver  = cJSON_GetObjectItemCaseSensitive(root, "Version");
    if (cJSON_IsString(name) && name->valuestring) snprintf(status->server_name, sizeof(status->server_name), "%s", name->valuestring);
    if (cJSON_IsString(ver) && ver->valuestring)   snprintf(status->server_version, sizeof(status->server_version), "%s", ver->valuestring);

    status->connected = true;
    cJSON_Delete(root);
    return true;
}

bool jellyfin_authenticate(JellyXMBConfig *cfg, JellyfinStatus *status) {
    cJSON *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "Username", cfg->username);
    cJSON_AddStringToObject(body, "Pw",       cfg->password);
    char *body_str = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);

    MemBuf mb;
    long code = http_request(cfg, "/Users/AuthenticateByName", body_str, &mb, status->last_error, sizeof(status->last_error));
    free(body_str);

    if (code != 200 || !mb.data) {
        if (!status->last_error[0]) {
            char hbuf[24];
            snprintf(hbuf, sizeof(hbuf), "HTTP %ld", code);
            vvpn_err_format(VF_ERR_JF_AUTH_REJECTED, hbuf, status->last_error, sizeof(status->last_error));
        }
        free(mb.data);
        return false;
    }

    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) {
        vvpn_err_format(VF_ERR_JF_JSON, NULL, status->last_error, sizeof(status->last_error));
        return false;
    }

    const cJSON *tok  = cJSON_GetObjectItemCaseSensitive(root, "AccessToken");
    const cJSON *user = cJSON_GetObjectItemCaseSensitive(root, "User");
    const cJSON *uid  = user ? cJSON_GetObjectItemCaseSensitive(user, "Id") : NULL;

    bool ok = false;
    if (cJSON_IsString(tok) && tok->valuestring && cJSON_IsString(uid) && uid->valuestring) {
        snprintf(cfg->access_token, sizeof(cfg->access_token), "%s", tok->valuestring);
        snprintf(cfg->user_id,      sizeof(cfg->user_id),      "%s", uid->valuestring);
        config_save(cfg);
        ok = true;
    } else {
        vvpn_err_format(VF_ERR_JF_NO_TOKEN, NULL, status->last_error, sizeof(status->last_error));
    }
    cJSON_Delete(root);
    return ok;
}

int jellyfin_get_views(const JellyXMBConfig *cfg, JellyfinView *views, int max_views) {
    if (!cfg->user_id[0] || !cfg->access_token[0]) return 0;

    char path[128];
    snprintf(path, sizeof(path), "/Users/%s/Views", cfg->user_id);
    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return 0;
    }

    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return 0;

    int count = 0;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "Items");
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        if (count >= max_views) break;
        const cJSON *id   = cJSON_GetObjectItemCaseSensitive(it, "Id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "Name");
        const cJSON *ct   = cJSON_GetObjectItemCaseSensitive(it, "CollectionType");
        if (!cJSON_IsString(id) || !cJSON_IsString(name)) continue;

        memset(&views[count], 0, sizeof(views[count]));
        snprintf(views[count].id, sizeof(views[count].id), "%s", id->valuestring);
        snprintf(views[count].name, sizeof(views[count].name), "%s", name->valuestring);
        if (cJSON_IsString(ct) && ct->valuestring) {
            snprintf(views[count].collection_type, sizeof(views[count].collection_type), "%s", ct->valuestring);
        }
        count++;
    }
    cJSON_Delete(root);
    return count;
}

static uint8_t parse_item_type(const char *t) {
    if (!t) return JF_ITEM_UNKNOWN;
    if (strcmp(t, "Movie") == 0)      return JF_ITEM_MOVIE;
    if (strcmp(t, "Series") == 0)     return JF_ITEM_SERIES;
    if (strcmp(t, "Season") == 0)     return JF_ITEM_SEASON;
    if (strcmp(t, "Episode") == 0)    return JF_ITEM_EPISODE;
    if (strcmp(t, "Audio") == 0)      return JF_ITEM_AUDIO;
    if (strcmp(t, "MusicAlbum") == 0) return JF_ITEM_ALBUM;
    return JF_ITEM_FOLDER;
}

static int parse_items_array(const cJSON *root, JellyfinItem *out, int max_items) {
    int count = 0;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "Items");
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        if (count >= max_items) break;
        const cJSON *id   = cJSON_GetObjectItemCaseSensitive(it, "Id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "Name");
        if (!cJSON_IsString(id) || !cJSON_IsString(name)) continue;

        JellyfinItem *dst = &out[count];
        memset(dst, 0, sizeof(*dst));
        snprintf(dst->id, sizeof(dst->id), "%s", id->valuestring);
        snprintf(dst->name, sizeof(dst->name), "%s", name->valuestring);

        const cJSON *type = cJSON_GetObjectItemCaseSensitive(it, "Type");
        dst->type = parse_item_type(cJSON_IsString(type) ? type->valuestring : NULL);

        const cJSON *ov = cJSON_GetObjectItemCaseSensitive(it, "Overview");
        if (cJSON_IsString(ov) && ov->valuestring) snprintf(dst->overview, sizeof(dst->overview), "%s", ov->valuestring);

        const cJSON *yr = cJSON_GetObjectItemCaseSensitive(it, "ProductionYear");
        if (cJSON_IsNumber(yr)) dst->production_year = (int16_t)yr->valueint;

        const cJSON *rt = cJSON_GetObjectItemCaseSensitive(it, "RunTimeTicks");
        if (cJSON_IsNumber(rt)) dst->runtime_ticks = (int64_t)rt->valuedouble;

        const cJSON *ud = cJSON_GetObjectItemCaseSensitive(it, "UserData");
        if (ud) {
            const cJSON *pos = cJSON_GetObjectItemCaseSensitive(ud, "PlaybackPositionTicks");
            if (cJSON_IsNumber(pos)) dst->playback_pos_ticks = (int64_t)pos->valuedouble;
        }

        const cJSON *img_tags = cJSON_GetObjectItemCaseSensitive(it, "ImageTags");
        const cJSON *prim_tag = img_tags ? cJSON_GetObjectItemCaseSensitive(img_tags, "Primary") : NULL;
        if (cJSON_IsString(prim_tag) && prim_tag->valuestring && prim_tag->valuestring[0]) {
            dst->has_primary_image = true;
            snprintf(dst->image_item_id, sizeof(dst->image_item_id), "%s", dst->id);
            snprintf(dst->primary_image_tag, sizeof(dst->primary_image_tag), "%s", prim_tag->valuestring);
        } else {
            const cJSON *ser_id  = cJSON_GetObjectItemCaseSensitive(it, "SeriesId");
            const cJSON *ser_tag = cJSON_GetObjectItemCaseSensitive(it, "SeriesPrimaryImageTag");
            const cJSON *alb_id  = cJSON_GetObjectItemCaseSensitive(it, "AlbumId");
            const cJSON *alb_tag = cJSON_GetObjectItemCaseSensitive(it, "AlbumPrimaryImageTag");
            if (cJSON_IsString(ser_id) && cJSON_IsString(ser_tag) && ser_id->valuestring[0]) {
                dst->has_primary_image = true;
                snprintf(dst->image_item_id, sizeof(dst->image_item_id), "%s", ser_id->valuestring);
                snprintf(dst->primary_image_tag, sizeof(dst->primary_image_tag), "%s", ser_tag->valuestring);
            } else if (cJSON_IsString(alb_id) && cJSON_IsString(alb_tag) && alb_id->valuestring[0]) {
                dst->has_primary_image = true;
                snprintf(dst->image_item_id, sizeof(dst->image_item_id), "%s", alb_id->valuestring);
                snprintf(dst->primary_image_tag, sizeof(dst->primary_image_tag), "%s", alb_tag->valuestring);
            }
        }

        const cJSON *ms_arr  = cJSON_GetObjectItemCaseSensitive(it, "MediaSources");
        const cJSON *ms0     = cJSON_IsArray(ms_arr) ? cJSON_GetArrayItem(ms_arr, 0) : NULL;
        const cJSON *streams = ms0 ? cJSON_GetObjectItemCaseSensitive(ms0, "MediaStreams") : NULL;
        const cJSON *st = NULL;
        cJSON_ArrayForEach(st, streams) {
            const cJSON *stype = cJSON_GetObjectItemCaseSensitive(st, "Type");
            const cJSON *codec = cJSON_GetObjectItemCaseSensitive(st, "Codec");
            if (!cJSON_IsString(stype) || !cJSON_IsString(codec)) continue;

            if (strcmp(stype->valuestring, "Video") == 0 && !dst->video_codec[0]) {
                snprintf(dst->video_codec, sizeof(dst->video_codec), "%s", codec->valuestring);
                const cJSON *prof = cJSON_GetObjectItemCaseSensitive(st, "Profile");
                const cJSON *lvl  = cJSON_GetObjectItemCaseSensitive(st, "Level");
                const cJSON *w    = cJSON_GetObjectItemCaseSensitive(st, "Width");
                const cJSON *h    = cJSON_GetObjectItemCaseSensitive(st, "Height");
                if (cJSON_IsString(prof)) snprintf(dst->video_profile, sizeof(dst->video_profile), "%s", prof->valuestring);
                if (cJSON_IsNumber(lvl))  dst->video_level  = (int16_t)lvl->valueint;
                if (cJSON_IsNumber(w))    dst->video_width  = (int16_t)w->valueint;
                if (cJSON_IsNumber(h))    dst->video_height = (int16_t)h->valueint;
            } else if (strcmp(stype->valuestring, "Audio") == 0 && !dst->audio_codec[0]) {
                snprintf(dst->audio_codec, sizeof(dst->audio_codec), "%s", codec->valuestring);
                const cJSON *ch = cJSON_GetObjectItemCaseSensitive(st, "Channels");
                if (cJSON_IsNumber(ch)) dst->audio_channels = (int8_t)ch->valueint;
            }
        }

        int mins = (int)(dst->runtime_ticks / 600000000LL);
        if (dst->production_year > 0 && mins > 0) {
            snprintf(dst->subtitle, sizeof(dst->subtitle), "%d  |  %dh %02dm", dst->production_year, mins / 60, mins % 60);
        } else if (dst->production_year > 0) {
            snprintf(dst->subtitle, sizeof(dst->subtitle), "%d", dst->production_year);
        } else if (mins > 0) {
            snprintf(dst->subtitle, sizeof(dst->subtitle), "%d min", mins);
        }

        count++;
    }
    return count;
}

int jellyfin_get_items(const JellyXMBConfig *cfg, const char *parent_id, JellyfinItem *items, int max_items) {
    if (!cfg->user_id[0] || !cfg->access_token[0]) return 0;

    char path[384];
    snprintf(path, sizeof(path),
        "/Users/%s/Items?ParentId=%s&SortBy=SortName&SortOrder=Ascending"
        "&Fields=Overview,MediaSources,ProductionYear&Limit=%d",
        cfg->user_id, parent_id, max_items);

    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return 0;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return 0;

    int n = parse_items_array(root, items, max_items);
    cJSON_Delete(root);
    return n;
}

int jellyfin_get_resume(const JellyXMBConfig *cfg, JellyfinItem *items, int max_items) {
    if (!cfg->user_id[0] || !cfg->access_token[0]) return 0;

    char path[256];
    snprintf(path, sizeof(path),
        "/Users/%s/Items/Resume?Limit=%d&MediaTypes=Video&Fields=Overview,MediaSources,ProductionYear",
        cfg->user_id, max_items);

    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return 0;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return 0;

    int n = parse_items_array(root, items, max_items);
    cJSON_Delete(root);
    return n;
}

uint8_t *jellyfin_fetch_poster_raw(const JellyXMBConfig *cfg, const char *image_item_id, const char *image_tag, int max_w, int max_h, size_t *out_size) {
    if (out_size) *out_size = 0;
    if (!cfg || !image_item_id || !image_item_id[0]) return NULL;

    char path[256];
    if (image_tag && image_tag[0]) {
        snprintf(path, sizeof(path),
            "/Items/%s/Images/Primary?tag=%s&maxWidth=%d&maxHeight=%d&format=Jpg&quality=82",
            image_item_id, image_tag, max_w, max_h);
    } else {
        snprintf(path, sizeof(path),
            "/Items/%s/Images/Primary?maxWidth=%d&maxHeight=%d&format=Jpg&quality=82",
            image_item_id, max_w, max_h);
    }

    MemBuf mb;
    if (http_request(cfg, path, NULL, &mb, NULL, 0) != 200 || !mb.data || mb.size < 16) {
        free(mb.data);
        return NULL;
    }
    if (out_size) *out_size = mb.size;
    return mb.data;
}

vita2d_texture *jellyfin_fetch_poster(const JellyXMBConfig *cfg, const JellyfinItem *item, int max_w, int max_h) {
    if (!item || !item->has_primary_image || !item->image_item_id[0]) return NULL;
    size_t sz = 0;
    uint8_t *raw = jellyfin_fetch_poster_raw(cfg, item->image_item_id, item->primary_image_tag, max_w, max_h, &sz);
    if (!raw) return NULL;
    vita2d_texture *tex = assets_load_image_mem(raw, sz);
    free(raw);
    return tex;
}

bool jellyfin_dashboard_scan_libraries(const JellyXMBConfig *cfg) {
    if (!cfg || !cfg->access_token[0]) return false;
    MemBuf mb;
    long code = http_request(cfg, "/Library/Refresh", "", &mb, NULL, 0);
    free(mb.data);
    return (code >= 200 && code < 300);
}

int jellyfin_dashboard_get_sessions(const JellyXMBConfig *cfg, char *summary, size_t sum_sz) {
    if (summary && sum_sz > 0) summary[0] = '\0';
    if (!cfg || !cfg->access_token[0]) return 0;
    MemBuf mb;
    if (http_request(cfg, "/Sessions?ActiveWithinSeconds=300", NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return 0;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); return 0; }
    int total = cJSON_GetArraySize(root);
    int playing = 0;
    char playing_names[160] = "";
    for (int i = 0; i < total; i++) {
        cJSON *s = cJSON_GetArrayItem(root, i);
        cJSON *np = cJSON_GetObjectItemCaseSensitive(s, "NowPlayingItem");
        if (np) {
            playing++;
            cJSON *nm = cJSON_GetObjectItemCaseSensitive(np, "Name");
            if (cJSON_IsString(nm) && nm->valuestring[0]) {
                if (playing_names[0] && strlen(playing_names) + 4 < sizeof(playing_names)) strcat(playing_names, ", ");
                size_t rem = sizeof(playing_names) - 1 - strlen(playing_names);
                if (rem > 2) strncat(playing_names, nm->valuestring, rem);
            }
        }
    }
    if (summary && sum_sz > 0) {
        if (playing > 0) snprintf(summary, sum_sz, "%d active | %d playing: %.120s", total, playing, playing_names);
        else snprintf(summary, sum_sz, "%d active session(s) | 0 playing", total);
    }
    cJSON_Delete(root);
    return total;
}

bool jellyfin_dashboard_get_system_info(const JellyXMBConfig *cfg, char *os_out, size_t os_sz, char *arch_out, size_t arch_sz) {
    if (os_out && os_sz > 0) os_out[0] = '\0';
    if (arch_out && arch_sz > 0) arch_out[0] = '\0';
    if (!cfg || !cfg->access_token[0]) return false;
    MemBuf mb;
    if (http_request(cfg, "/System/Info", NULL, &mb, NULL, 0) != 200 || !mb.data) {
        free(mb.data);
        return false;
    }
    cJSON *root = cJSON_Parse((const char *)mb.data);
    free(mb.data);
    if (!root) return false;
    cJSON *os = cJSON_GetObjectItemCaseSensitive(root, "OperatingSystemDisplayName");
    if (!cJSON_IsString(os)) os = cJSON_GetObjectItemCaseSensitive(root, "OperatingSystem");
    cJSON *ar = cJSON_GetObjectItemCaseSensitive(root, "SystemArchitecture");
    if (cJSON_IsString(os) && os_out) snprintf(os_out, os_sz, "%s", os->valuestring);
    if (cJSON_IsString(ar) && arch_out) snprintf(arch_out, arch_sz, "%s", ar->valuestring);
    cJSON_Delete(root);
    return true;
}

bool jellyfin_can_direct_play(const JellyfinItem *item) {
    bool v_ok = (strcasecmp(item->video_codec, "h264") == 0) &&
                (item->video_level <= 41) &&
                (item->video_width > 0 && item->video_width <= 1280) &&
                (item->video_height > 0 && item->video_height <= 720);
    bool a_ok = (strcasecmp(item->audio_codec, "aac") == 0) &&
                (item->audio_channels > 0 && item->audio_channels <= 2);
    return v_ok && a_ok;
}

void jellyfin_resolve_hls(const JellyXMBConfig *cfg, const JellyfinItem *item, char *out_session_id, size_t sess_sz, char *out_ms_id, size_t ms_sz, char *out_url, size_t out_sz) {
    snprintf(out_ms_id, ms_sz, "%s", item->id);
    if (cfg->user_id[0] && cfg->access_token[0]) {
        char pb_path[192];
        snprintf(pb_path, sizeof(pb_path), "/Items/%s/PlaybackInfo?UserId=%s", item->id, cfg->user_id);
        cJSON *req = cJSON_CreateObject();
        cJSON_AddStringToObject(req, "UserId", cfg->user_id);
        cJSON_AddNumberToObject(req, "MaxStreamingBitrate", cfg->max_video_bitrate);
        cJSON_AddBoolToObject(req, "EnableDirectPlay", false);
        cJSON_AddBoolToObject(req, "EnableDirectStream", true);
        cJSON_AddBoolToObject(req, "EnableTranscoding", true);
        char *body = cJSON_PrintUnformatted(req);
        cJSON_Delete(req);

        MemBuf mb;
        if (http_request(cfg, pb_path, body, &mb, NULL, 0) == 200 && mb.data) {
            cJSON *root = cJSON_Parse((const char *)mb.data);
            if (root) {
                const cJSON *ps = cJSON_GetObjectItemCaseSensitive(root, "PlaySessionId");
                if (cJSON_IsString(ps) && ps->valuestring && ps->valuestring[0]) {
                    snprintf(out_session_id, sess_sz, "%s", ps->valuestring);
                }
                const cJSON *sources = cJSON_GetObjectItemCaseSensitive(root, "MediaSources");
                const cJSON *ms0 = cJSON_IsArray(sources) ? cJSON_GetArrayItem(sources, 0) : NULL;
                const cJSON *msid = ms0 ? cJSON_GetObjectItemCaseSensitive(ms0, "Id") : NULL;
                if (cJSON_IsString(msid) && msid->valuestring && msid->valuestring[0]) {
                    snprintf(out_ms_id, ms_sz, "%s", msid->valuestring);
                }
                cJSON_Delete(root);
            }
        }
        free(mb.data);
        free(body);
    }

    char hls_path[640];
    snprintf(hls_path, sizeof(hls_path),
        "/Videos/%s/master.m3u8?mediaSourceId=%s&videoCodec=h264&audioCodec=aac"
        "&maxWidth=1280&maxHeight=720&videoBitRate=%d&audioBitRate=192000"
        "&audioChannels=2&audioSampleRate=48000&profile=high&level=41"
        "&segmentContainer=mp4&minSegments=1&breakOnNonKeyFrames=true"
        "&transcodingMaxAudioChannels=2&playSessionId=%s&deviceId=%s&api_key=%s",
        item->id, out_ms_id,
        cfg->max_video_bitrate, out_session_id, cfg->device_id, cfg->access_token);
    build_clean_url(cfg->server_url, hls_path, out_url, out_sz);
}

void jellyfin_report_playback(const JellyXMBConfig *cfg, const char *item_id, const char *ms_id, const char *play_session_id, bool started) {
    if (!cfg->access_token[0] || !item_id || !item_id[0]) return;
    cJSON *req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "ItemId", item_id);
    cJSON_AddStringToObject(req, "MediaSourceId", (ms_id && ms_id[0]) ? ms_id : item_id);
    cJSON_AddStringToObject(req, "PlaySessionId", play_session_id ? play_session_id : "");
    char *body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    MemBuf mb;
    http_request(cfg, started ? "/Sessions/Playing" : "/Sessions/Playing/Stopped", body, &mb, NULL, 0);
    free(mb.data);
    free(body);
}

void jellyfin_stop_transcode(const JellyXMBConfig *cfg, const char *play_session_id) {
    if (!cfg->server_url[0]) return;
    char path[256], url[512];
    snprintf(path, sizeof(path),
        "/Videos/ActiveEncodings?DeviceId=%s&PlaySessionId=%s",
        cfg->device_id, play_session_id ? play_session_id : "");
    build_clean_url(cfg->server_url, path, url, sizeof(url));

    if (strncasecmp(url, "http://", 7) == 0) {
        MemBuf mb;
        memset(&mb, 0, sizeof(mb));
        http_request_scenet(cfg, "DELETE", url, NULL, &mb, NULL, 0);
        free(mb.data);
        return;
    }

    if (!g_curl) return;
    char auth_hdr[320];
    build_auth_header(cfg, auth_hdr, sizeof(auth_hdr));

    struct curl_slist *hdrs = NULL;
    hdrs = curl_slist_append(hdrs, auth_hdr);
    if (cfg->access_token[0]) {
        char tok_hdr[128];
        snprintf(tok_hdr, sizeof(tok_hdr), "X-Emby-Token: %s", cfg->access_token);
        hdrs = curl_slist_append(hdrs, tok_hdr);
    }

    curl_easy_reset(g_curl);
    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_CUSTOMREQUEST, "DELETE");
    curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(g_curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(g_curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(g_curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 4L);
    apply_vitavpn_proxy(g_curl, url);
    curl_easy_perform(g_curl);
    curl_slist_free_all(hdrs);
}

void jellyfin_build_audio_url(const JellyXMBConfig *cfg, const JellyfinItem *item, char *out_url, size_t out_sz) {
    char aud_path[256];
    snprintf(aud_path, sizeof(aud_path),
        "/Audio/%s/stream.wav?static=false&AudioCodec=pcm_s16le"
        "&AudioSampleRate=48000&AudioChannels=2&DeviceId=%s&api_key=%s",
        item->id, cfg->device_id, cfg->access_token);
    build_clean_url(cfg->server_url, aud_path, out_url, out_sz);
}
