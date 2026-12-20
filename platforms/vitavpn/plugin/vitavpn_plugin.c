#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <taihen.h>

#include <stdint.h>
#include <string.h>

#define SCENET_LIB_NID       0x6BF8B2A2u
#define SCENET_SOCKET_NID    0xF084FCE3u
#define SCENET_CONNECT_NID   0x11E5B6F6u
#define SCENET_CLOSE_NID     0x29822B4Du

#define VPN_CFG_PATH         "ux0:data/VitaVPN/config.ini"
#define VPN_LOG_PATH         "ux0:data/VitaVPN/last_tunnel.txt"
#define MAX_TRACKED_SOCKS    64

typedef struct {
    int      enabled;
    int      mode;
    int      bypass_lan;
    uint32_t proxy_ip_be;
    uint16_t proxy_port;
    char     proxy_ip_str[32];
    char     username[64];
    char     password[64];
} VpnPluginCfg;

static SceUID g_hook_socket  = -1;
static SceUID g_hook_connect = -1;
static SceUID g_hook_close   = -1;
static tai_hook_ref_t g_ref_socket;
static tai_hook_ref_t g_ref_connect;
static tai_hook_ref_t g_ref_close;

static int          g_tcp_socks[MAX_TRACKED_SOCKS];
static VpnPluginCfg g_cfg;
static uint64_t     g_last_cfg_us = 0;
static uint32_t     g_tunnel_cnt  = 0;

static void zmem(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; i++) b[i] = 0;
}

static size_t slen(const char *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static int seq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (*a == '\0' && *b == '\0');
}

static void scpy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < dst_sz) { dst[i] = src[i]; i++; }
    }
    dst[i] = '\0';
}

static int parse_ipv4(const char *s, uint32_t *out_be) {
    uint32_t parts[4] = { 0, 0, 0, 0 };
    int idx = 0;
    const char *p = s;
    if (!p || !*p) return 0;
    while (*p && idx < 4) {
        if (*p < '0' || *p > '9') return 0;
        uint32_t v = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10u + (uint32_t)(*p - '0');
            if (v > 255u) return 0;
            p++;
        }
        parts[idx++] = v;
        if (*p == '.') p++;
        else if (*p != '\0') return 0;
    }
    if (idx != 4) return 0;
    *out_be = (parts[0]) | (parts[1] << 8) | (parts[2] << 16) | (parts[3] << 24);
    return 1;
}

static int parse_int(const char *s) {
    int v = 0;
    if (!s) return 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

static void cfg_reload(void) {
    uint64_t now = sceKernelGetProcessTimeWide();
    if (g_last_cfg_us != 0 && (now - g_last_cfg_us) < 2000000ULL) return;
    g_last_cfg_us = now;

    zmem(&g_cfg, sizeof(g_cfg));
    g_cfg.bypass_lan = 1;

    SceUID fd = sceIoOpen(VPN_CFG_PATH, SCE_O_RDONLY, 0);
    if (fd < 0) return;

    char buf[768];
    SceSSize rd = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (rd <= 0) return;
    buf[rd] = '\0';

    char *p = buf;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';
        while (*p == '\n' || *p == '\r') p++;
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';') continue;

        char *eq = line;
        while (*eq && *eq != '=') eq++;
        if (*eq != '=') continue;
        *eq = '\0';
        const char *k = line;
        const char *v = eq + 1;

        if (seq(k, "enabled")) g_cfg.enabled = parse_int(v);
        else if (seq(k, "mode")) g_cfg.mode = parse_int(v);
        else if (seq(k, "bypass_lan")) g_cfg.bypass_lan = parse_int(v);
        else if (seq(k, "server_ip")) { scpy(g_cfg.proxy_ip_str, sizeof(g_cfg.proxy_ip_str), v); parse_ipv4(v, &g_cfg.proxy_ip_be); }
        else if (seq(k, "server_port")) g_cfg.proxy_port = (uint16_t)parse_int(v);
        else if (seq(k, "username")) scpy(g_cfg.username, sizeof(g_cfg.username), v);
        else if (seq(k, "password")) scpy(g_cfg.password, sizeof(g_cfg.password), v);
    }
}

static int is_bypass_ip(uint32_t ip_be) {
    uint8_t a = (uint8_t)(ip_be & 0xFFu);
    uint8_t b = (uint8_t)((ip_be >> 8) & 0xFFu);
    if (a == 127 || a == 0) return 1;
    if (ip_be == g_cfg.proxy_ip_be) return 1;
    if (!g_cfg.bypass_lan) return 0;
    if (a == 100 && (b >= 64 && b <= 127)) return 0;
    if (a == 10) return 1;
    if (a == 192 && b == 168) return 1;
    if (a == 172 && (b >= 16 && b <= 31)) return 1;
    if (a == 169 && b == 254) return 1;
    return 0;
}

static int send_all(int s, const uint8_t *buf, int len) {
    int sent = 0;
    while (sent < len) {
        int r = sceNetSend(s, buf + sent, (unsigned int)(len - sent), 0);
        if (r <= 0) return -1;
        sent += r;
    }
    return 0;
}

static int recv_exact(int s, uint8_t *buf, int len) {
    int got = 0;
    while (got < len) {
        int r = sceNetRecv(s, buf + got, (unsigned int)(len - got), 0);
        if (r <= 0) return -1;
        got += r;
    }
    return 0;
}

static int socks5_handshake(int s, uint32_t dst_ip_be, uint16_t dst_port_be) {
    int has_auth = (g_cfg.username[0] != '\0');
    uint8_t greet[4];
    int glen = 0;
    greet[glen++] = 0x05;
    if (has_auth) {
        greet[glen++] = 0x02;
        greet[glen++] = 0x00;
        greet[glen++] = 0x02;
    } else {
        greet[glen++] = 0x01;
        greet[glen++] = 0x00;
    }
    if (send_all(s, greet, glen) < 0) return -1;

    uint8_t resp[2];
    if (recv_exact(s, resp, 2) < 0) return -1;
    if (resp[0] != 0x05) return -1;

    if (resp[1] == 0x02) {
        size_t ul = slen(g_cfg.username);
        size_t pl = slen(g_cfg.password);
        if (ul > 63 || pl > 63) return -1;
        uint8_t abuf[132];
        int ap = 0;
        abuf[ap++] = 0x01;
        abuf[ap++] = (uint8_t)ul;
        for (size_t i = 0; i < ul; i++) abuf[ap++] = (uint8_t)g_cfg.username[i];
        abuf[ap++] = (uint8_t)pl;
        for (size_t i = 0; i < pl; i++) abuf[ap++] = (uint8_t)g_cfg.password[i];
        if (send_all(s, abuf, ap) < 0) return -1;
        uint8_t aresp[2];
        if (recv_exact(s, aresp, 2) < 0 || aresp[1] != 0x00) return -1;
    } else if (resp[1] != 0x00) {
        return -1;
    }

    uint8_t req[10];
    req[0] = 0x05;
    req[1] = 0x01;
    req[2] = 0x00;
    req[3] = 0x01;
    req[4] = (uint8_t)(dst_ip_be & 0xFFu);
    req[5] = (uint8_t)((dst_ip_be >> 8) & 0xFFu);
    req[6] = (uint8_t)((dst_ip_be >> 16) & 0xFFu);
    req[7] = (uint8_t)((dst_ip_be >> 24) & 0xFFu);
    req[8] = (uint8_t)(dst_port_be & 0xFFu);
    req[9] = (uint8_t)((dst_port_be >> 8) & 0xFFu);
    if (send_all(s, req, 10) < 0) return -1;

    uint8_t hdr[4];
    if (recv_exact(s, hdr, 4) < 0) return -1;
    if (hdr[0] != 0x05 || hdr[1] != 0x00) return -1;

    uint8_t sink[260];
    if (hdr[3] == 0x01) {
        if (recv_exact(s, sink, 6) < 0) return -1;
    } else if (hdr[3] == 0x03) {
        uint8_t dl = 0;
        if (recv_exact(s, &dl, 1) < 0) return -1;
        if (recv_exact(s, sink, (int)dl + 2) < 0) return -1;
    } else if (hdr[3] == 0x04) {
        if (recv_exact(s, sink, 18) < 0) return -1;
    }
    return 0;
}

static void b64_encode(const uint8_t *in, size_t len, char *out) {
    static const char kT[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)in[i]) << 16;
        if (i + 1 < len) v |= ((uint32_t)in[i + 1]) << 8;
        if (i + 2 < len) v |= (uint32_t)in[i + 2];
        out[j++] = kT[(v >> 18) & 63u];
        out[j++] = kT[(v >> 12) & 63u];
        out[j++] = (i + 1 < len) ? kT[(v >> 6) & 63u] : '=';
        out[j++] = (i + 2 < len) ? kT[v & 63u] : '=';
    }
    out[j] = '\0';
}

static int http_connect_handshake(int s, uint32_t dst_ip_be, uint16_t dst_port_be) {
    uint16_t port = (uint16_t)(((dst_port_be & 0xFFu) << 8) | ((dst_port_be >> 8) & 0xFFu));
    char req[384];
    int n = 0;
    if (g_cfg.username[0]) {
        char raw_cred[132], b64[192];
        int cl = sceClibSnprintf(raw_cred, sizeof(raw_cred), "%s:%s", g_cfg.username, g_cfg.password);
        b64_encode((const uint8_t *)raw_cred, (size_t)cl, b64);
        n = sceClibSnprintf(req, sizeof(req),
            "CONNECT %u.%u.%u.%u:%u HTTP/1.1\r\nHost: %u.%u.%u.%u:%u\r\nProxy-Authorization: Basic %s\r\n\r\n",
            dst_ip_be & 255u, (dst_ip_be >> 8) & 255u, (dst_ip_be >> 16) & 255u, (dst_ip_be >> 24) & 255u, port,
            dst_ip_be & 255u, (dst_ip_be >> 8) & 255u, (dst_ip_be >> 16) & 255u, (dst_ip_be >> 24) & 255u, port, b64);
    } else {
        n = sceClibSnprintf(req, sizeof(req),
            "CONNECT %u.%u.%u.%u:%u HTTP/1.1\r\nHost: %u.%u.%u.%u:%u\r\n\r\n",
            dst_ip_be & 255u, (dst_ip_be >> 8) & 255u, (dst_ip_be >> 16) & 255u, (dst_ip_be >> 24) & 255u, port,
            dst_ip_be & 255u, (dst_ip_be >> 8) & 255u, (dst_ip_be >> 16) & 255u, (dst_ip_be >> 24) & 255u, port);
    }
    if (send_all(s, (const uint8_t *)req, n) < 0) return -1;

    char resp[512];
    int got = 0;
    while (got < (int)sizeof(resp) - 1) {
        int r = sceNetRecv(s, resp + got, 1, 0);
        if (r <= 0) return -1;
        got += r;
        resp[got] = '\0';
        if (got >= 4 && resp[got - 4] == '\r' && resp[got - 3] == '\n' && resp[got - 2] == '\r' && resp[got - 1] == '\n') break;
    }
    if (got < 12) return -1;
    if (resp[9] == '2' && resp[10] == '0' && resp[11] == '0') return 0;
    return -1;
}

static void log_tunnel(uint32_t dst_ip_be, uint16_t dst_port_be) {
    g_tunnel_cnt++;
    SceUID fd = sceIoOpen(VPN_LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return;
    uint16_t port = (uint16_t)(((dst_port_be & 0xFFu) << 8) | ((dst_port_be >> 8) & 0xFFu));
    char line[128];
    int n = sceClibSnprintf(line, sizeof(line), "count=%u last=%u.%u.%u.%u:%u via=%s:%u\n",
        g_tunnel_cnt,
        dst_ip_be & 255u, (dst_ip_be >> 8) & 255u, (dst_ip_be >> 16) & 255u, (dst_ip_be >> 24) & 255u,
        port, g_cfg.proxy_ip_str, g_cfg.proxy_port);
    sceIoWrite(fd, line, (SceSize)n);
    sceIoClose(fd);
}

static void track_tcp_add(int s) {
    if (s < 0) return;
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) {
        if (g_tcp_socks[i] == s) return;
    }
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) {
        if (g_tcp_socks[i] < 0) { g_tcp_socks[i] = s; return; }
    }
}

static int track_tcp_has(int s) {
    if (s < 0) return 0;
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) {
        if (g_tcp_socks[i] == s) return 1;
    }
    return 0;
}

static void track_tcp_del(int s) {
    if (s < 0) return;
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) {
        if (g_tcp_socks[i] == s) g_tcp_socks[i] = -1;
    }
}

static int hook_sceNetSocket(const char *name, int domain, int type, int protocol) {
    int s = TAI_CONTINUE(int, g_ref_socket, name, domain, type, protocol);
    if (s >= 0 && domain == SCE_NET_AF_INET && type == SCE_NET_SOCK_STREAM) {
        track_tcp_add(s);
    }
    return s;
}

static int hook_sceNetSocketClose(int s) {
    track_tcp_del(s);
    return TAI_CONTINUE(int, g_ref_close, s);
}

static int hook_sceNetConnect(int s, const SceNetSockaddr *addr, unsigned int addrlen) {
    cfg_reload();
    if (!g_cfg.enabled || g_cfg.mode > 1 || g_cfg.proxy_ip_be == 0 || g_cfg.proxy_port == 0 || !addr || addrlen < sizeof(SceNetSockaddrIn)) {
        return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
    }
    if (!track_tcp_has(s)) {
        return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
    }

    const SceNetSockaddrIn *dst = (const SceNetSockaddrIn *)addr;
    if (dst->sin_family != SCE_NET_AF_INET || is_bypass_ip(dst->sin_addr.s_addr)) {
        return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
    }

    SceNetSockaddrIn proxy_addr;
    zmem(&proxy_addr, sizeof(proxy_addr));
    proxy_addr.sin_len         = sizeof(proxy_addr);
    proxy_addr.sin_family      = SCE_NET_AF_INET;
    proxy_addr.sin_port        = (uint16_t)(((g_cfg.proxy_port & 0xFFu) << 8) | ((g_cfg.proxy_port >> 8) & 0xFFu));
    proxy_addr.sin_addr.s_addr = g_cfg.proxy_ip_be;

    int rc = TAI_CONTINUE(int, g_ref_connect, s, (const SceNetSockaddr *)&proxy_addr, sizeof(proxy_addr));
    if (rc < 0) return rc;

    int hr = (g_cfg.mode == 0)
        ? socks5_handshake(s, dst->sin_addr.s_addr, dst->sin_port)
        : http_connect_handshake(s, dst->sin_addr.s_addr, dst->sin_port);
    if (hr < 0) return -1;

    log_tunnel(dst->sin_addr.s_addr, dst->sin_port);
    return 0;
}

void _start() __attribute__((weak, alias("module_start")));

int module_start(SceSize args, const void *argp) {
    (void)args; (void)argp;
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) g_tcp_socks[i] = -1;

    char titleid[16];
    zmem(titleid, sizeof(titleid));
    if (sceAppMgrAppParamGetString(0, 12, titleid, sizeof(titleid)) >= 0) {
        if (seq(titleid, "VITASHELL") || seq(titleid, "VVPN00001") ||
            seq(titleid, "VTSL00001") || seq(titleid, "VPVN00001") ||
            seq(titleid, "NPXS10000") || seq(titleid, "NPXS10015")) {
            return SCE_KERNEL_START_SUCCESS;
        }
    }

    g_hook_socket  = taiHookFunctionImport(&g_ref_socket,  TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_SOCKET_NID,  hook_sceNetSocket);
    g_hook_connect = taiHookFunctionImport(&g_ref_connect, TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_CONNECT_NID, hook_sceNetConnect);
    g_hook_close   = taiHookFunctionImport(&g_ref_close,   TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_CLOSE_NID,   hook_sceNetSocketClose);
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, const void *argp) {
    (void)args; (void)argp;
    if (g_hook_connect >= 0) taiHookRelease(g_hook_connect, g_ref_connect);
    if (g_hook_socket  >= 0) taiHookRelease(g_hook_socket,  g_ref_socket);
    if (g_hook_close   >= 0) taiHookRelease(g_hook_close,   g_ref_close);
    return SCE_KERNEL_STOP_SUCCESS;
}
