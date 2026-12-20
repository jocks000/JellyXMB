#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <taihen.h>

#include <stdint.h>
#include <string.h>

#include "wg_core.h"
#include "ts_derp.h"

#define SCESYSMOD_LIB_NID    0x03FCF19Du
#define SCESYSMOD_LOAD_NID   0x79A0160Au
#define SCENET_LIB_NID       0x6BF8B2A2u
#define SCENET_SOCKET_NID    0xF084FCE3u
#define SCENET_CONNECT_NID   0x11E5B6F6u
#define SCENET_SEND_NID      0xE3DD8CD9u
#define SCENET_RECV_NID      0x023643B7u
#define SCENET_CLOSE_NID     0x29822B4Du

#define VPN_CFG_PATH         "ux0:data/VitaVPN/config.ini"
#define VPN_TS_KEYS_PATH     "ux0:data/VitaVPN/tailscale_keys.ini"
#define VPN_TS_PEERS_PATH    "ux0:data/VitaVPN/tailscale_peers.ini"
#define VPN_LOG_PATH         "ux0:data/VitaVPN/last_tunnel.txt"
#define VPN_ERR_PATH         "ux0:data/VitaVPN/last_error.txt"
#define MAX_TRACKED_SOCKS    64
#define MAX_WG_CONNS         4
#define MAX_TS_PEERS         32
#define WG_RX_BUF_SZ         16384

#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10

typedef struct {
    int      enabled;
    int      mode;
    int      bypass_lan;
    uint32_t proxy_ip_be;
    uint16_t proxy_port;
    char     proxy_ip_str[32];
    char     username[64];
    char     password[64];
    char     wg_priv_b64[64];
    char     wg_pub_b64[64];
    char     wg_psk_b64[64];
    uint32_t wg_addr_be;
} VpnPluginCfg;

typedef struct {
    int      in_use;
    int      app_sock;
    uint32_t dst_ip_be;
    uint16_t dst_port;
    uint16_t src_port;
    uint32_t seq;
    uint32_t ack;
    uint16_t ip_id;
    int      closed;
    uint8_t  rx_buf[WG_RX_BUF_SZ];
    size_t   rx_head;
    size_t   rx_tail;
} WgTcpConn;

typedef struct {
    uint32_t ts_ip_be;
    uint8_t  pub[32];
    uint32_t ep1_ip;
    uint16_t ep1_port;
    uint32_t ep2_ip;
    uint16_t ep2_port;
    int      derp_id;
    int      is_exit;
    uint32_t derp_ip;
    char     derp_host[40];
} TsPeer;

static SceUID g_hook_sysmod  = -1;
static SceUID g_hook_socket  = -1;
static SceUID g_hook_connect = -1;
static SceUID g_hook_send    = -1;
static SceUID g_hook_recv    = -1;
static SceUID g_hook_close   = -1;
static tai_hook_ref_t g_ref_sysmod;
static tai_hook_ref_t g_ref_socket;
static tai_hook_ref_t g_ref_connect;
static tai_hook_ref_t g_ref_send;
static tai_hook_ref_t g_ref_recv;
static tai_hook_ref_t g_ref_close;

static int          g_tcp_socks[MAX_TRACKED_SOCKS];
static VpnPluginCfg g_cfg;
static uint64_t     g_last_cfg_us = 0;
static uint32_t     g_tunnel_cnt  = 0;
static volatile int g_in_hook     = 0;

static uint8_t      g_ts_node_priv[32];
static uint32_t     g_ts_self_ip  = 0;
static int          g_ts_has_keys = 0;
static TsPeer       g_ts_peers[MAX_TS_PEERS];
static int          g_ts_peer_cnt = 0;

static WgSession    g_wg;
static int          g_wg_udp      = -1;
static int          g_wg_via_derp = 0;
static int          g_derp_sock   = -1;
static TsDerpConn   g_derp;
static uint64_t     g_wg_hs_us    = 0;
static uint32_t     g_wg_ep_ip    = 0;
static uint16_t     g_wg_ep_port  = 0;
static uint32_t     g_wg_local_ip = 0;
static uint8_t      g_wg_peer_pub[32];
static uint16_t     g_wg_next_port = 41000;
static WgTcpConn    g_wg_conns[MAX_WG_CONNS];

void *memcpy(void *dst, const void *src, size_t n) { return sceClibMemcpy(dst, src, n); }
void *memset(void *dst, int c, size_t n) { return sceClibMemset(dst, c, n); }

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
        else if (*p == '/' || *p == '\0') break;
        else return 0;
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

static int hex_decode(const char *h, uint8_t *out, size_t n) {
    if (!h || !out) return 0;
    for (size_t i = 0; i < n; i++) {
        char c1 = h[2 * i], c2 = h[2 * i + 1];
        if (!c1 || !c2) return 0;
        int v1 = (c1 >= '0' && c1 <= '9') ? (c1 - '0') : ((c1 >= 'a' && c1 <= 'f') ? (c1 - 'a' + 10) : ((c1 >= 'A' && c1 <= 'F') ? (c1 - 'A' + 10) : -1));
        int v2 = (c2 >= '0' && c2 <= '9') ? (c2 - '0') : ((c2 >= 'a' && c2 <= 'f') ? (c2 - 'a' + 10) : ((c2 >= 'A' && c2 <= 'F') ? (c2 - 'A' + 10) : -1));
        if (v1 < 0 || v2 < 0) return 0;
        out[i] = (uint8_t)((v1 << 4) | v2);
    }
    return 1;
}

static void parse_ip_port(const char *s, uint32_t *ip_be, uint16_t *port) {
    *ip_be = 0;
    *port = 0;
    if (!s || !*s) return;
    char ipbuf[32];
    size_t i = 0;
    while (s[i] && s[i] != ':' && i + 1 < sizeof(ipbuf)) { ipbuf[i] = s[i]; i++; }
    ipbuf[i] = '\0';
    if (s[i] != ':') return;
    uint32_t ip = 0;
    int pt = parse_int(s + i + 1);
    if (pt > 0 && pt <= 65535 && parse_ipv4(ipbuf, &ip)) {
        *ip_be = ip;
        *port = (uint16_t)pt;
    }
}

static void fill_default_derp(int derp_id, uint32_t *ip_be, char *host, size_t host_sz) {
    if (derp_id == 18) { parse_ipv4("176.58.90.147", ip_be); scpy(host, host_sz, "derp18b.tailscale.com"); }
    else if (derp_id == 1) { parse_ipv4("199.38.181.104", ip_be); scpy(host, host_sz, "derp1f.tailscale.com"); }
    else if (derp_id == 10) { parse_ipv4("192.73.240.161", ip_be); scpy(host, host_sz, "derp10b.tailscale.com"); }
    else if (derp_id == 9) { parse_ipv4("209.177.156.94", ip_be); scpy(host, host_sz, "derp9d.tailscale.com"); }
    else if (derp_id == 20) { parse_ipv4("103.6.84.152", ip_be); scpy(host, host_sz, "derp20b.tailscale.com"); }
    else { parse_ipv4("176.58.90.147", ip_be); scpy(host, host_sz, "derp18b.tailscale.com"); }
}

static void ts_reload(void) {
    g_ts_has_keys = 0;
    g_ts_self_ip = 0;
    g_ts_peer_cnt = 0;

    SceUID fd = sceIoOpen(VPN_TS_KEYS_PATH, SCE_O_RDONLY, 0);
    if (fd >= 0) {
        char buf[512];
        SceSSize rd = sceIoRead(fd, buf, sizeof(buf) - 1);
        sceIoClose(fd);
        if (rd > 0) {
            buf[rd] = '\0';
            int got_priv = 0;
            char *p = buf;
            while (*p) {
                char *line = p;
                while (*p && *p != '\n' && *p != '\r') p++;
                if (*p) *p++ = '\0';
                while (*p == '\n' || *p == '\r') p++;
                char *eq = line;
                while (*eq && *eq != '=') eq++;
                if (*eq != '=') continue;
                *eq = '\0';
                if (seq(line, "node_priv")) got_priv = hex_decode(eq + 1, g_ts_node_priv, 32);
                else if (seq(line, "self_ip")) parse_ipv4(eq + 1, &g_ts_self_ip);
            }
            if (got_priv && g_ts_self_ip != 0) g_ts_has_keys = 1;
        }
    }

    fd = sceIoOpen(VPN_TS_PEERS_PATH, SCE_O_RDONLY, 0);
    if (fd >= 0) {
        char buf[4096];
        SceSSize rd = sceIoRead(fd, buf, sizeof(buf) - 1);
        sceIoClose(fd);
        if (rd > 0) {
            buf[rd] = '\0';
            char *p = buf;
            while (*p && g_ts_peer_cnt < MAX_TS_PEERS) {
                char *line = p;
                while (*p && *p != '\n' && *p != '\r') p++;
                if (*p) *p++ = '\0';
                while (*p == '\n' || *p == '\r') p++;
                if (line[0] == '\0' || line[0] == '#') continue;

                char *f[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
                int fi = 0;
                f[fi++] = line;
                for (char *q = line; *q && fi < 9; q++) {
                    if (*q == '|') { *q = '\0'; f[fi++] = q + 1; }
                }
                if (fi < 4) continue;
                TsPeer *tp = &g_ts_peers[g_ts_peer_cnt];
                zmem(tp, sizeof(*tp));
                if (!parse_ipv4(f[0], &tp->ts_ip_be)) continue;
                if (!hex_decode(f[1], tp->pub, 32)) continue;
                parse_ip_port(f[2], &tp->ep1_ip, &tp->ep1_port);
                parse_ip_port(f[3], &tp->ep2_ip, &tp->ep2_port);
                if (fi >= 5) tp->derp_id = parse_int(f[4]);
                if (fi >= 6) tp->is_exit = parse_int(f[5]);
                if (fi >= 9 && f[7][0] && f[8][0]) {
                    parse_ipv4(f[7], &tp->derp_ip);
                    scpy(tp->derp_host, sizeof(tp->derp_host), f[8]);
                }
                if (tp->derp_ip == 0) fill_default_derp(tp->derp_id, &tp->derp_ip, tp->derp_host, sizeof(tp->derp_host));
                if (tp->ep1_ip != 0 || tp->ep2_ip != 0 || tp->derp_ip != 0) g_ts_peer_cnt++;
            }
        }
    }
}

static int is_bypass_ip(uint32_t ip_be);

static TsPeer *ts_find_peer(uint32_t dst_ip_be) {
    for (int i = 0; i < g_ts_peer_cnt; i++) {
        if (g_ts_peers[i].ts_ip_be == dst_ip_be) return &g_ts_peers[i];
    }
    if (!is_bypass_ip(dst_ip_be)) {
        for (int i = 0; i < g_ts_peer_cnt; i++) {
            if (g_ts_peers[i].is_exit) return &g_ts_peers[i];
        }
    }
    return NULL;
}

static void cfg_reload(void) {
    uint64_t now = sceKernelGetProcessTimeWide();
    if (g_last_cfg_us != 0 && (now - g_last_cfg_us) < 2000000ULL) return;
    g_last_cfg_us = now;

    zmem(&g_cfg, sizeof(g_cfg));
    g_cfg.bypass_lan = 1;
    parse_ipv4("10.2.0.2", &g_cfg.wg_addr_be);

    SceUID fd = sceIoOpen(VPN_CFG_PATH, SCE_O_RDONLY, 0);
    if (fd < 0) return;

    char buf[1536];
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
        const char *k = line, *v = eq + 1;
        if (seq(k, "enabled")) g_cfg.enabled = parse_int(v);
        else if (seq(k, "mode")) g_cfg.mode = parse_int(v);
        else if (seq(k, "bypass_lan")) g_cfg.bypass_lan = parse_int(v);
        else if (seq(k, "server_ip")) { scpy(g_cfg.proxy_ip_str, sizeof(g_cfg.proxy_ip_str), v); parse_ipv4(v, &g_cfg.proxy_ip_be); }
        else if (seq(k, "server_port")) g_cfg.proxy_port = (uint16_t)parse_int(v);
        else if (seq(k, "username")) scpy(g_cfg.username, sizeof(g_cfg.username), v);
        else if (seq(k, "password")) scpy(g_cfg.password, sizeof(g_cfg.password), v);
        else if (seq(k, "wg_privkey")) scpy(g_cfg.wg_priv_b64, sizeof(g_cfg.wg_priv_b64), v);
        else if (seq(k, "wg_pubkey")) scpy(g_cfg.wg_pub_b64, sizeof(g_cfg.wg_pub_b64), v);
        else if (seq(k, "wg_psk")) scpy(g_cfg.wg_psk_b64, sizeof(g_cfg.wg_psk_b64), v);
        else if (seq(k, "wg_address")) parse_ipv4(v, &g_cfg.wg_addr_be);
    }
    if (g_cfg.mode == 3) ts_reload();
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

static int send_all_raw(int s, const uint8_t *buf, int len) {
    int sent = 0;
    while (sent < len) {
        int r = TAI_CONTINUE(int, g_ref_send, s, buf + sent, (unsigned int)(len - sent), 0);
        if (r <= 0) return -1;
        sent += r;
    }
    return 0;
}

static int recv_all_raw(int s, uint8_t *buf, int len) {
    int got = 0;
    while (got < len) {
        int r = TAI_CONTINUE(int, g_ref_recv, s, buf + got, (unsigned int)(len - got), 0);
        if (r <= 0) return -1;
        got += r;
    }
    return 0;
}

static int socks5_handshake(int s, uint32_t dst_ip_be, uint16_t dst_port_be) {
    int has_auth = (g_cfg.username[0] != '\0');
    uint8_t greet[4];
    int glen = 0;
    greet[0] = 0x05;
    if (has_auth) { greet[1] = 2; greet[2] = 0x00; greet[3] = 0x02; glen = 4; }
    else { greet[1] = 1; greet[2] = 0x00; glen = 3; }
    if (send_all_raw(s, greet, glen) < 0) return -1;
    uint8_t rep[2];
    if (recv_all_raw(s, rep, 2) < 0 || rep[0] != 0x05) return -1;
    if (rep[1] == 0x02) {
        if (!has_auth) return -1;
        size_t ul = slen(g_cfg.username), pl = slen(g_cfg.password);
        if (ul > 63 || pl > 63) return -1;
        uint8_t abuf[132];
        abuf[0] = 0x01; abuf[1] = (uint8_t)ul;
        sceClibMemcpy(abuf + 2, g_cfg.username, ul);
        abuf[2 + ul] = (uint8_t)pl;
        sceClibMemcpy(abuf + 3 + ul, g_cfg.password, pl);
        if (send_all_raw(s, abuf, (int)(3 + ul + pl)) < 0) return -1;
        uint8_t arep[2];
        if (recv_all_raw(s, arep, 2) < 0 || arep[1] != 0x00) return -1;
    } else if (rep[1] != 0x00) {
        return -1;
    }
    uint8_t req[10];
    req[0] = 0x05; req[1] = 0x01; req[2] = 0x00; req[3] = 0x01;
    req[4] = (uint8_t)(dst_ip_be & 0xFFu);
    req[5] = (uint8_t)((dst_ip_be >> 8) & 0xFFu);
    req[6] = (uint8_t)((dst_ip_be >> 16) & 0xFFu);
    req[7] = (uint8_t)((dst_ip_be >> 24) & 0xFFu);
    req[8] = (uint8_t)(dst_port_be & 0xFFu);
    req[9] = (uint8_t)((dst_port_be >> 8) & 0xFFu);
    if (send_all_raw(s, req, 10) < 0) return -1;
    uint8_t cr[4];
    if (recv_all_raw(s, cr, 4) < 0 || cr[0] != 0x05 || cr[1] != 0x00) return -1;
    uint8_t skip[260];
    if (cr[3] == 0x01) { if (recv_all_raw(s, skip, 6) < 0) return -1; }
    else if (cr[3] == 0x03) {
        uint8_t dl = 0;
        if (recv_all_raw(s, &dl, 1) < 0) return -1;
        if (recv_all_raw(s, skip, (int)dl + 2) < 0) return -1;
    } else if (cr[3] == 0x04) { if (recv_all_raw(s, skip, 18) < 0) return -1; }
    else return -1;
    return 0;
}

static size_t b64_encode(const uint8_t *in, size_t len, char *out) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i = 0, o = 0;
    while (i < len) {
        uint32_t a = in[i++];
        uint32_t b = (i < len) ? in[i++] : 0;
        uint32_t c = (i < len) ? in[i++] : 0;
        uint32_t tri = (a << 16) | (b << 8) | c;
        out[o++] = tbl[(tri >> 18) & 63];
        out[o++] = tbl[(tri >> 12) & 63];
        out[o++] = (i > len + 1) ? '=' : tbl[(tri >> 6) & 63];
        out[o++] = (i > len) ? '=' : tbl[tri & 63];
    }
    if (len % 3 == 1) { out[o - 2] = '='; out[o - 1] = '='; }
    else if (len % 3 == 2) { out[o - 1] = '='; }
    out[o] = '\0';
    return o;
}

static int http_connect_handshake(int s, uint32_t dst_ip_be, uint16_t dst_port_be) {
    uint16_t port = (uint16_t)(((dst_port_be & 0xFFu) << 8) | ((dst_port_be >> 8) & 0xFFu));
    char req[320];
    int len = sceClibSnprintf(req, sizeof(req),
        "CONNECT %u.%u.%u.%u:%u HTTP/1.1\r\nHost: %u.%u.%u.%u:%u\r\n",
        dst_ip_be & 0xFFu, (dst_ip_be >> 8) & 0xFFu, (dst_ip_be >> 16) & 0xFFu, (dst_ip_be >> 24) & 0xFFu, port,
        dst_ip_be & 0xFFu, (dst_ip_be >> 8) & 0xFFu, (dst_ip_be >> 16) & 0xFFu, (dst_ip_be >> 24) & 0xFFu, port);
    if (g_cfg.username[0]) {
        char up[132], b64[184];
        int upl = sceClibSnprintf(up, sizeof(up), "%s:%s", g_cfg.username, g_cfg.password);
        b64_encode((const uint8_t *)up, (size_t)upl, b64);
        len += sceClibSnprintf(req + len, sizeof(req) - (size_t)len, "Proxy-Authorization: Basic %s\r\n", b64);
    }
    len += sceClibSnprintf(req + len, sizeof(req) - (size_t)len, "\r\n");
    if (send_all_raw(s, (const uint8_t *)req, len) < 0) return -1;
    char resp[256];
    int got = 0;
    while (got < (int)sizeof(resp) - 1) {
        int r = TAI_CONTINUE(int, g_ref_recv, s, resp + got, 1, 0);
        if (r <= 0) return -1;
        got++;
        resp[got] = '\0';
        if (got >= 4 && resp[got - 4] == '\r' && resp[got - 3] == '\n' && resp[got - 2] == '\r' && resp[got - 1] == '\n') break;
    }
    if (got < 12 || resp[9] != '2' || resp[10] != '0' || resp[11] != '0') return -1;
    return 0;
}

static void log_err_code(const char *code) {
    SceUID fd = sceIoOpen(VPN_ERR_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) { sceIoWrite(fd, code, (SceSize)slen(code)); sceIoClose(fd); }
}

static void log_tunnel(const char *proto, uint32_t dst_ip_be, uint16_t dst_port_be) {
    log_err_code("VF-0000");
    g_tunnel_cnt++;
    if ((g_tunnel_cnt & 7u) != 1u) return;
    uint16_t port = (uint16_t)(((dst_port_be & 0xFFu) << 8) | ((dst_port_be >> 8) & 0xFFu));
    char msg[128];
    int n = sceClibSnprintf(msg, sizeof(msg), "%s -> %u.%u.%u.%u:%u (#%u)\n",
        proto,
        dst_ip_be & 0xFFu, (dst_ip_be >> 8) & 0xFFu, (dst_ip_be >> 16) & 0xFFu, (dst_ip_be >> 24) & 0xFFu,
        port, g_tunnel_cnt);
    SceUID fd = sceIoOpen(VPN_LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) { sceIoWrite(fd, msg, (SceSize)n); sceIoClose(fd); }
}

static void wg_make_rand32(uint8_t out[32]) {
    uint64_t t = sceKernelGetProcessTimeWide();
    uint32_t seed = (uint32_t)(t ^ (t >> 32) ^ (uint32_t)(uintptr_t)&t ^ (g_tunnel_cnt * 2654435761u));
    for (int i = 0; i < 32; i++) {
        seed = seed * 1664525u + 1013904223u;
        out[i] = (uint8_t)((seed >> 24) ^ (uint8_t)(t >> (i & 31)));
    }
}

static uint64_t wg_get_unix_sec(void) {
    SceDateTime dt;
    zmem(&dt, sizeof(dt));
    if (sceRtcGetCurrentClockUtc(&dt) >= 0) {
        uint32_t y = dt.year, m = dt.month, d = dt.day;
        if (m <= 2) { y--; m += 12; }
        uint32_t days = 365u * y + y / 4u - y / 100u + y / 400u + (153u * m - 457u) / 5u + d - 306u;
        uint32_t epoch_days = (days > 719468u) ? (days - 719468u) : 0u;
        return (uint64_t)epoch_days * 86400ULL + (uint64_t)dt.hour * 3600ULL + (uint64_t)dt.minute * 60ULL + (uint64_t)dt.second;
    }
    return 1760000000ULL + (uint64_t)((uint32_t)(sceKernelGetProcessTimeWide() >> 20));
}

static int wg_send_udp_to(uint32_t ip_be, uint16_t port, const uint8_t *buf, size_t len) {
    if (g_wg_udp < 0 || ip_be == 0 || port == 0) return -1;
    SceNetSockaddrIn ep;
    zmem(&ep, sizeof(ep));
    ep.sin_len = sizeof(ep);
    ep.sin_family = SCE_NET_AF_INET;
    ep.sin_port = (uint16_t)(((port & 0xFFu) << 8) | ((port >> 8) & 0xFFu));
    ep.sin_addr.s_addr = ip_be;
    return sceNetSendto(g_wg_udp, buf, (unsigned int)len, 0, (const SceNetSockaddr *)&ep, sizeof(ep));
}

static int derp_io_rd(void *ctx, uint8_t *buf, size_t len) {
    return TAI_CONTINUE(int, g_ref_recv, *(int *)ctx, buf, (unsigned int)len, 0);
}

static int derp_io_wr(void *ctx, const uint8_t *buf, size_t len) {
    return TAI_CONTINUE(int, g_ref_send, *(int *)ctx, buf, (unsigned int)len, 0);
}

static int wg_send_pkt(const uint8_t *buf, size_t len) {
    if (g_wg_via_derp) {
        return (ts_derp_send_packet(&g_derp, g_wg_peer_pub, buf, len) == 0) ? (int)len : -1;
    }
    return wg_send_udp_to(g_wg_ep_ip, g_wg_ep_port, buf, len);
}

static int wg_recv_pkt(uint8_t *buf, size_t cap) {
    if (g_wg_via_derp) {
        uint8_t spub[32];
        return ts_derp_recv_packet(&g_derp, spub, buf, cap);
    }
    SceNetSockaddrIn from;
    unsigned int flen = sizeof(from);
    return sceNetRecvfrom(g_wg_udp, buf, (unsigned int)cap, 0, (SceNetSockaddr *)&from, &flen);
}

static int mem_eq32(const uint8_t a[32], const uint8_t b[32]) {
    for (int i = 0; i < 32; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static int wg_ensure_session_ex(const uint8_t priv[32], const uint8_t pub[32], const uint8_t *psk,
                                uint32_t local_ip_be, uint32_t ep1_ip, uint16_t ep1_port,
                                uint32_t ep2_ip, uint16_t ep2_port,
                                uint32_t derp_ip, const char *derp_host, int bind_ts_port) {
    uint64_t now = sceKernelGetProcessTimeWide();
    int active_fd = g_wg_via_derp ? g_derp_sock : g_wg_udp;
    if (g_wg.established && active_fd >= 0 && mem_eq32(g_wg_peer_pub, pub) &&
        g_wg_local_ip == local_ip_be && (now - g_wg_hs_us) < 110000000ULL) {
        return 0;
    }

    if (g_wg_udp >= 0) { TAI_CONTINUE(int, g_ref_close, g_wg_udp); g_wg_udp = -1; }
    if (g_derp_sock >= 0) { TAI_CONTINUE(int, g_ref_close, g_derp_sock); g_derp_sock = -1; }
    g_wg_via_derp = 0;

    g_wg_local_ip = local_ip_be;
    sceClibMemcpy(g_wg_peer_pub, pub, 32);

    if (ep1_ip || ep2_ip) {
        g_wg_udp = TAI_CONTINUE(int, g_ref_socket, "wg_udp", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
        if (g_wg_udp >= 0) {
            int tmo = derp_ip ? 650000 : 1200000;
            sceNetSetsockopt(g_wg_udp, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
            sceNetSetsockopt(g_wg_udp, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));
            if (bind_ts_port) {
                SceNetSockaddrIn la;
                zmem(&la, sizeof(la));
                la.sin_len = sizeof(la);
                la.sin_family = SCE_NET_AF_INET;
                la.sin_port = (uint16_t)(((41641u & 0xFFu) << 8) | ((41641u >> 8) & 0xFFu));
                sceNetBind(g_wg_udp, (const SceNetSockaddr *)&la, sizeof(la));
            }
            wg_session_init(&g_wg, priv, pub, psk);
            uint8_t rand32[32], init148[148], resp[256];
            int tries = derp_ip ? 1 : 3;
            for (int attempt = 0; attempt < tries; attempt++) {
                wg_make_rand32(rand32);
                uint32_t lidx = ((uint32_t)rand32[0] << 24) | ((uint32_t)rand32[1] << 16) | ((uint32_t)rand32[2] << 8) | rand32[3];
                wg_build_initiation(&g_wg, init148, rand32, lidx, wg_get_unix_sec(), ((uint32_t)sceKernelGetProcessTimeWide() & 0xFFFFFu) * 900u);
                int sent_any = 0;
                if (ep1_ip && ep1_port && wg_send_udp_to(ep1_ip, ep1_port, init148, 148) == 148) sent_any = 1;
                if (ep2_ip && ep2_port && (ep2_ip != ep1_ip || ep2_port != ep1_port)) {
                    if (wg_send_udp_to(ep2_ip, ep2_port, init148, 148) == 148) sent_any = 1;
                }
                if (!sent_any) continue;
                SceNetSockaddrIn from;
                unsigned int flen = sizeof(from);
                int r = sceNetRecvfrom(g_wg_udp, resp, sizeof(resp), 0, (SceNetSockaddr *)&from, &flen);
                if (r == 92 && wg_consume_response(&g_wg, resp) == 0) {
                    g_wg_ep_ip = from.sin_addr.s_addr;
                    g_wg_ep_port = (uint16_t)(((from.sin_port & 0xFFu) << 8) | ((from.sin_port >> 8) & 0xFFu));
                    g_wg_hs_us = sceKernelGetProcessTimeWide();
                    return 0;
                }
            }
            TAI_CONTINUE(int, g_ref_close, g_wg_udp);
            g_wg_udp = -1;
        }
    }

    if (derp_ip != 0 && derp_host && derp_host[0]) {
        g_derp_sock = TAI_CONTINUE(int, g_ref_socket, "ts_derp", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
        if (g_derp_sock < 0) return -1;
        int dtmo = 4000000;
        sceNetSetsockopt(g_derp_sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &dtmo, sizeof(dtmo));
        sceNetSetsockopt(g_derp_sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &dtmo, sizeof(dtmo));
        SceNetSockaddrIn dsa;
        zmem(&dsa, sizeof(dsa));
        dsa.sin_len = sizeof(dsa);
        dsa.sin_family = SCE_NET_AF_INET;
        dsa.sin_port = (uint16_t)(((443u & 0xFFu) << 8) | ((443u >> 8) & 0xFFu));
        dsa.sin_addr.s_addr = derp_ip;
        if (TAI_CONTINUE(int, g_ref_connect, g_derp_sock, (const SceNetSockaddr *)&dsa, sizeof(dsa)) < 0) {
            TAI_CONTINUE(int, g_ref_close, g_derp_sock); g_derp_sock = -1;
            return -1;
        }
        uint8_t r88[96];
        wg_make_rand32(r88); wg_make_rand32(r88 + 32); wg_make_rand32(r88 + 64);
        if (ts_derp_connect(&g_derp, derp_io_rd, derp_io_wr, &g_derp_sock, derp_host, priv, r88) < 0) {
            TAI_CONTINUE(int, g_ref_close, g_derp_sock); g_derp_sock = -1;
            return -1;
        }
        wg_session_init(&g_wg, priv, pub, psk);
        uint8_t rand32[32], init148[148], resp[256], spub[32];
        wg_make_rand32(rand32);
        uint32_t lidx = ((uint32_t)rand32[0] << 24) | ((uint32_t)rand32[1] << 16) | ((uint32_t)rand32[2] << 8) | rand32[3];
        wg_build_initiation(&g_wg, init148, rand32, lidx, wg_get_unix_sec(), ((uint32_t)sceKernelGetProcessTimeWide() & 0xFFFFFu) * 900u);
        if (ts_derp_send_packet(&g_derp, pub, init148, 148) == 0) {
            for (int k = 0; k < 6; k++) {
                int r = ts_derp_recv_packet(&g_derp, spub, resp, sizeof(resp));
                if (r == 92 && wg_consume_response(&g_wg, resp) == 0) {
                    g_wg_via_derp = 1;
                    g_wg_hs_us = sceKernelGetProcessTimeWide();
                    return 0;
                }
                if (r < 0) break;
            }
        }
        TAI_CONTINUE(int, g_ref_close, g_derp_sock); g_derp_sock = -1;
    }
    return -1;
}

static int wg_ensure_session(void) {
    uint8_t priv[32], pub[32], psk[32];
    if (wg_b64_decode(g_cfg.wg_priv_b64, priv, 32) != 32) return -1;
    if (wg_b64_decode(g_cfg.wg_pub_b64, pub, 32) != 32) return -1;
    int has_psk = (g_cfg.wg_psk_b64[0] && wg_b64_decode(g_cfg.wg_psk_b64, psk, 32) == 32);
    return wg_ensure_session_ex(priv, pub, has_psk ? psk : NULL,
        g_cfg.wg_addr_be, g_cfg.proxy_ip_be, g_cfg.proxy_port, 0, 0, 0, NULL, 0);
}

static WgTcpConn *wg_find_conn(int app_sock) {
    for (int i = 0; i < MAX_WG_CONNS; i++) {
        if (g_wg_conns[i].in_use && g_wg_conns[i].app_sock == app_sock) return &g_wg_conns[i];
    }
    return NULL;
}

static WgTcpConn *wg_alloc_conn(int app_sock, uint32_t dst_ip_be, uint16_t dst_port) {
    for (int i = 0; i < MAX_WG_CONNS; i++) {
        if (!g_wg_conns[i].in_use) {
            zmem(&g_wg_conns[i], sizeof(WgTcpConn));
            g_wg_conns[i].in_use = 1;
            g_wg_conns[i].app_sock = app_sock;
            g_wg_conns[i].dst_ip_be = dst_ip_be;
            g_wg_conns[i].dst_port = dst_port;
            g_wg_conns[i].src_port = g_wg_next_port++;
            if (g_wg_next_port > 60000) g_wg_next_port = 41000;
            g_wg_conns[i].seq = (uint32_t)(sceKernelGetProcessTimeWide() ^ 0x5A3C19F1u);
            return &g_wg_conns[i];
        }
    }
    return NULL;
}

static int wg_send_tcp(WgTcpConn *c, uint8_t flags, const uint8_t *data, size_t len) {
    uint8_t ip_pkt[1440], wg_pkt[1520];
    size_t ip_len = wg_build_ipv4_tcp(ip_pkt, g_wg_local_ip, c->dst_ip_be,
        c->src_port, c->dst_port, c->seq, c->ack, flags, 32768, data, len, ++c->ip_id);
    int wlen = wg_encrypt_transport(&g_wg, wg_pkt, sizeof(wg_pkt), ip_pkt, ip_len);
    if (wlen < 0) return -1;
    if (wg_send_pkt(wg_pkt, (size_t)wlen) != wlen) return -1;
    return 0;
}

static void wg_rx_push(WgTcpConn *c, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        size_t nxt = (c->rx_head + 1) % WG_RX_BUF_SZ;
        if (nxt == c->rx_tail) break;
        c->rx_buf[c->rx_head] = data[i];
        c->rx_head = nxt;
    }
}

static size_t wg_rx_pop(WgTcpConn *c, uint8_t *out, size_t max_len) {
    size_t n = 0;
    while (n < max_len && c->rx_tail != c->rx_head) {
        out[n++] = c->rx_buf[c->rx_tail];
        c->rx_tail = (c->rx_tail + 1) % WG_RX_BUF_SZ;
    }
    return n;
}

static int wg_pump_one(WgTcpConn *want_conn, int *got_synack, int *got_ack) {
    uint8_t raw[1600], ip[1560];
    int r = wg_recv_pkt(raw, sizeof(raw));
    if (r <= 0) return -1;
    int ip_len = wg_decrypt_transport(&g_wg, ip, sizeof(ip), raw, (size_t)r);
    if (ip_len < 40 || (ip[0] >> 4) != 4 || ip[9] != 6) return 0;
    int ihl = (ip[0] & 0x0F) * 4;
    if (ihl < 20 || ip_len < ihl + 20) return 0;
    int tot = ((int)ip[2] << 8) | ip[3];
    if (tot < ihl + 20 || tot > ip_len) tot = ip_len;
    const uint8_t *tcp = ip + ihl;
    int doff = ((tcp[12] >> 4) & 0x0F) * 4;
    if (doff < 20 || ihl + doff > tot) return 0;
    uint16_t sp = (uint16_t)(((uint16_t)tcp[0] << 8) | tcp[1]);
    uint16_t dp = (uint16_t)(((uint16_t)tcp[2] << 8) | tcp[3]);
    uint32_t seq = ((uint32_t)tcp[4] << 24) | ((uint32_t)tcp[5] << 16) | ((uint32_t)tcp[6] << 8) | tcp[7];
    uint8_t flags = tcp[13];
    const uint8_t *pl = tcp + doff;
    size_t pl_len = (size_t)(tot - ihl - doff);

    for (int i = 0; i < MAX_WG_CONNS; i++) {
        WgTcpConn *c = &g_wg_conns[i];
        if (!c->in_use || c->src_port != dp || c->dst_port != sp) continue;
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK)) {
            c->ack = seq + 1;
            if (want_conn == c && got_synack) *got_synack = 1;
            wg_send_tcp(c, TCP_ACK, NULL, 0);
        } else {
            if (flags & TCP_RST) c->closed = 1;
            if (pl_len > 0 && seq == c->ack) {
                wg_rx_push(c, pl, pl_len);
                c->ack += (uint32_t)pl_len;
                wg_send_tcp(c, TCP_ACK, NULL, 0);
            } else if (pl_len > 0) {
                wg_send_tcp(c, TCP_ACK, NULL, 0);
            }
            if (flags & TCP_FIN) {
                c->ack += 1;
                c->closed = 1;
                wg_send_tcp(c, TCP_ACK, NULL, 0);
            }
            if ((flags & TCP_ACK) && want_conn == c && got_ack) *got_ack = 1;
        }
        return 1;
    }
    return 0;
}

static int wg_tcp_open_channel(int app_sock, uint32_t dst_ip_be, uint16_t dst_port_be, const char *tag) {
    uint16_t dp = (uint16_t)(((dst_port_be & 0xFFu) << 8) | ((dst_port_be >> 8) & 0xFFu));
    WgTcpConn *c = wg_alloc_conn(app_sock, dst_ip_be, dp);
    if (!c) return -1;
    int synack = 0;
    for (int tries = 0; tries < 3 && !synack; tries++) {
        if (wg_send_tcp(c, TCP_SYN, NULL, 0) < 0) { c->in_use = 0; return -1; }
        c->seq += 1;
        for (int p = 0; p < 6 && !synack; p++) {
            if (wg_pump_one(c, &synack, NULL) < 0) break;
        }
        if (!synack) c->seq -= 1;
    }
    if (!synack) { c->in_use = 0; return -1; }
    log_tunnel(tag, dst_ip_be, dst_port_be);
    return 0;
}

static int wg_tcp_connect(int app_sock, uint32_t dst_ip_be, uint16_t dst_port_be) {
    if (wg_ensure_session() < 0) { log_err_code("VF-4002"); return -1; }
    int r = wg_tcp_open_channel(app_sock, dst_ip_be, dst_port_be, "WG");
    if (r < 0) log_err_code("VF-1004");
    return r;
}

static int ts_tcp_connect(int app_sock, uint32_t dst_ip_be, uint16_t dst_port_be, const TsPeer *peer) {
    if (wg_ensure_session_ex(g_ts_node_priv, peer->pub, NULL, g_ts_self_ip,
                             peer->ep1_ip, peer->ep1_port, peer->ep2_ip, peer->ep2_port,
                             peer->derp_ip, peer->derp_host, 1) < 0) {
        log_err_code("VF-4006");
        return -1;
    }
    int r = wg_tcp_open_channel(app_sock, dst_ip_be, dst_port_be, g_wg_via_derp ? "TS-DERP" : "TS-WG");
    if (r < 0) log_err_code("VF-1004");
    return r;
}

static void track_tcp_add(int s) {
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) {
        if (g_tcp_socks[i] == s) return;
        if (g_tcp_socks[i] < 0) { g_tcp_socks[i] = s; return; }
    }
}

static int track_tcp_has(int s) {
    if (s < 0) return 0;
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) if (g_tcp_socks[i] == s) return 1;
    return 0;
}

static void track_tcp_del(int s) {
    if (s < 0) return;
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) if (g_tcp_socks[i] == s) g_tcp_socks[i] = -1;
}

static int hook_sceNetSocket(const char *name, int domain, int type, int protocol) {
    int s = TAI_CONTINUE(int, g_ref_socket, name, domain, type, protocol);
    if (!g_in_hook && s >= 0 && domain == SCE_NET_AF_INET && type == SCE_NET_SOCK_STREAM) track_tcp_add(s);
    return s;
}

static int hook_sceNetSend(int s, const void *msg, unsigned int len, int flags) {
    if (g_in_hook) return TAI_CONTINUE(int, g_ref_send, s, msg, len, flags);
    WgTcpConn *c = wg_find_conn(s);
    if (!c) return TAI_CONTINUE(int, g_ref_send, s, msg, len, flags);
    if (c->closed) return -1;
    g_in_hook = 1;
    const uint8_t *p = (const uint8_t *)msg;
    size_t sent = 0;
    while (sent < len) {
        size_t chunk = (len - sent > 1200) ? 1200 : (len - sent);
        if (wg_send_tcp(c, TCP_PSH | TCP_ACK, p + sent, chunk) < 0) { g_in_hook = 0; return -1; }
        c->seq += (uint32_t)chunk;
        sent += chunk;
    }
    g_in_hook = 0;
    return (int)sent;
}

static int hook_sceNetRecv(int s, void *buf, unsigned int len, int flags) {
    if (g_in_hook) return TAI_CONTINUE(int, g_ref_recv, s, buf, len, flags);
    WgTcpConn *c = wg_find_conn(s);
    if (!c) return TAI_CONTINUE(int, g_ref_recv, s, buf, len, flags);
    size_t got = wg_rx_pop(c, (uint8_t *)buf, len);
    if (got > 0) return (int)got;
    if (c->closed) return 0;
    g_in_hook = 1;
    for (int tries = 0; tries < 24; tries++) {
        int r = wg_pump_one(c, NULL, NULL);
        got = wg_rx_pop(c, (uint8_t *)buf, len);
        if (got > 0) { g_in_hook = 0; return (int)got; }
        if (c->closed) { g_in_hook = 0; return 0; }
        if (r < 0) break;
    }
    g_in_hook = 0;
    return -1;
}

static int hook_sceNetSocketClose(int s) {
    if (!g_in_hook) {
        WgTcpConn *c = wg_find_conn(s);
        if (c) {
            g_in_hook = 1;
            if (!c->closed) wg_send_tcp(c, TCP_FIN | TCP_ACK, NULL, 0);
            c->in_use = 0;
            g_in_hook = 0;
        }
        track_tcp_del(s);
    }
    return TAI_CONTINUE(int, g_ref_close, s);
}

static int hook_sceNetConnect(int s, const SceNetSockaddr *addr, unsigned int addrlen) {
    if (g_in_hook) return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
    cfg_reload();
    if (!g_cfg.enabled || !addr || addrlen < sizeof(SceNetSockaddrIn)) {
        return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
    }
    if (!track_tcp_has(s)) return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);

    const SceNetSockaddrIn *dst = (const SceNetSockaddrIn *)addr;
    if (dst->sin_family != SCE_NET_AF_INET) {
        return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
    }

    if (g_cfg.mode == 3) {
        if (!g_ts_has_keys || g_ts_peer_cnt == 0) {
            uint8_t a = (uint8_t)(dst->sin_addr.s_addr & 0xFFu);
            uint8_t b = (uint8_t)((dst->sin_addr.s_addr >> 8) & 0xFFu);
            if (a == 100 && b >= 64 && b <= 127) log_err_code("VF-4008");
            return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
        }
        TsPeer *peer = ts_find_peer(dst->sin_addr.s_addr);
        if (!peer) {
            uint8_t a = (uint8_t)(dst->sin_addr.s_addr & 0xFFu);
            uint8_t b = (uint8_t)((dst->sin_addr.s_addr >> 8) & 0xFFu);
            if (a == 100 && b >= 64 && b <= 127) log_err_code("VF-4008");
            return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
        }
        g_in_hook = 1;
        int tr = ts_tcp_connect(s, dst->sin_addr.s_addr, dst->sin_port, peer);
        g_in_hook = 0;
        return tr;
    }

    if (g_cfg.proxy_ip_be == 0 || g_cfg.proxy_port == 0 || is_bypass_ip(dst->sin_addr.s_addr)) {
        return TAI_CONTINUE(int, g_ref_connect, s, addr, addrlen);
    }

    if (g_cfg.mode == 2) {
        g_in_hook = 1;
        int wr = wg_tcp_connect(s, dst->sin_addr.s_addr, dst->sin_port);
        g_in_hook = 0;
        return wr;
    }

    SceNetSockaddrIn proxy_addr;
    zmem(&proxy_addr, sizeof(proxy_addr));
    proxy_addr.sin_len         = sizeof(proxy_addr);
    proxy_addr.sin_family      = SCE_NET_AF_INET;
    proxy_addr.sin_port        = (uint16_t)(((g_cfg.proxy_port & 0xFFu) << 8) | ((g_cfg.proxy_port >> 8) & 0xFFu));
    proxy_addr.sin_addr.s_addr = g_cfg.proxy_ip_be;

    int nb_off = 0;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &nb_off, sizeof(nb_off));
    int rc = TAI_CONTINUE(int, g_ref_connect, s, (const SceNetSockaddr *)&proxy_addr, sizeof(proxy_addr));
    if (rc < 0) return rc;

    int hr = (g_cfg.mode == 0)
        ? socks5_handshake(s, dst->sin_addr.s_addr, dst->sin_port)
        : http_connect_handshake(s, dst->sin_addr.s_addr, dst->sin_port);
    if (hr < 0) { log_err_code("VF-4007"); return -1; }

    log_tunnel(g_cfg.mode == 0 ? "SOCKS5" : "HTTP", dst->sin_addr.s_addr, dst->sin_port);
    return 0;
}

static void install_net_hooks(void) {
    if (g_hook_socket < 0)  g_hook_socket  = taiHookFunctionImport(&g_ref_socket,  TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_SOCKET_NID,  hook_sceNetSocket);
    if (g_hook_connect < 0) g_hook_connect = taiHookFunctionImport(&g_ref_connect, TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_CONNECT_NID, hook_sceNetConnect);
    if (g_hook_send < 0)    g_hook_send    = taiHookFunctionImport(&g_ref_send,    TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_SEND_NID,    hook_sceNetSend);
    if (g_hook_recv < 0)    g_hook_recv    = taiHookFunctionImport(&g_ref_recv,    TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_RECV_NID,    hook_sceNetRecv);
    if (g_hook_close < 0)   g_hook_close   = taiHookFunctionImport(&g_ref_close,   TAI_MAIN_MODULE, SCENET_LIB_NID, SCENET_CLOSE_NID,   hook_sceNetSocketClose);
}

static void release_net_hooks(void) {
    if (g_hook_connect >= 0) { taiHookRelease(g_hook_connect, g_ref_connect); g_hook_connect = -1; }
    if (g_hook_send    >= 0) { taiHookRelease(g_hook_send,    g_ref_send);    g_hook_send = -1; }
    if (g_hook_recv    >= 0) { taiHookRelease(g_hook_recv,    g_ref_recv);    g_hook_recv = -1; }
    if (g_hook_socket  >= 0) { taiHookRelease(g_hook_socket,  g_ref_socket);  g_hook_socket = -1; }
    if (g_hook_close   >= 0) { taiHookRelease(g_hook_close,   g_ref_close);   g_hook_close = -1; }
}

static int hook_sceSysmoduleLoadModule(SceSysmoduleModuleId id) {
    int r = TAI_CONTINUE(int, g_ref_sysmod, id);
    if (r >= 0 && id == SCE_SYSMODULE_NET) {
        release_net_hooks();
        install_net_hooks();
    }
    return r;
}

int _start(SceSize args, const void *argp) __attribute__((weak, alias("module_start")));

int module_start(SceSize args, const void *argp) {
    (void)args; (void)argp;
    for (int i = 0; i < MAX_TRACKED_SOCKS; i++) g_tcp_socks[i] = -1;
    zmem(g_wg_conns, sizeof(g_wg_conns));

    char titleid[16];
    zmem(titleid, sizeof(titleid));
    if (sceAppMgrAppParamGetString(0, 12, titleid, sizeof(titleid)) >= 0) {
        if (seq(titleid, "VITASHELL") || seq(titleid, "VVPN00001") ||
            seq(titleid, "NPXS10000") || seq(titleid, "NPXS10015")) {
            return SCE_KERNEL_START_SUCCESS;
        }
    }

    g_hook_sysmod = taiHookFunctionImport(&g_ref_sysmod, TAI_MAIN_MODULE, SCESYSMOD_LIB_NID, SCESYSMOD_LOAD_NID, hook_sceSysmoduleLoadModule);
    install_net_hooks();
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, const void *argp) {
    (void)args; (void)argp;
    if (g_wg_udp >= 0) { sceNetSocketClose(g_wg_udp); g_wg_udp = -1; }
    if (g_derp_sock >= 0) { sceNetSocketClose(g_derp_sock); g_derp_sock = -1; }
    if (g_hook_sysmod  >= 0) taiHookRelease(g_hook_sysmod,  g_ref_sysmod);
    if (g_hook_connect >= 0) taiHookRelease(g_hook_connect, g_ref_connect);
    if (g_hook_send    >= 0) taiHookRelease(g_hook_send,    g_ref_send);
    if (g_hook_recv    >= 0) taiHookRelease(g_hook_recv,    g_ref_recv);
    if (g_hook_socket  >= 0) taiHookRelease(g_hook_socket,  g_ref_socket);
    if (g_hook_close   >= 0) taiHookRelease(g_hook_close,   g_ref_close);
    return SCE_KERNEL_STOP_SUCCESS;
}
