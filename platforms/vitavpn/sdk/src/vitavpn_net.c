#include "vitavpn/net.h"
#include "vitavpn/crypto.h"

static void nzmem(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; i++) b[i] = 0;
}

static void ncpy(void *d, const void *s, size_t n) {
    uint8_t *a = (uint8_t *)d;
    const uint8_t *b = (const uint8_t *)s;
    for (size_t i = 0; i < n; i++) a[i] = b[i];
}

static size_t nslen(const char *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static char nlow(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int nseqi(const char *a, const char *b) {
    while (*a && *b && nlow(*a) == nlow(*b)) { a++; b++; }
    return (*a == '\0' && *b == '\0');
}

static void nscpy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < dst_sz) { dst[i] = src[i]; i++; }
    }
    dst[i] = '\0';
}

static int nparse_u16(const char *s) {
    int v = 0;
    if (!s) return 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        if (v > 65535) return 65535;
        s++;
    }
    return v;
}

static size_t append_uint(char *dst, size_t cap, size_t pos, uint32_t v) {
    char tmp[12];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    else {
        while (v > 0 && n < 10) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    }
    while (n > 0 && pos + 1 < cap) dst[pos++] = tmp[--n];
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static size_t append_str(char *dst, size_t cap, size_t pos, const char *s) {
    if (!s) return pos;
    while (*s && pos + 1 < cap) dst[pos++] = *s++;
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

int vvpn_ip_parse(const char *str, uint32_t *out_ip_be) {
    if (!str || !*str || !out_ip_be) return 0;
    uint32_t parts[4] = { 0, 0, 0, 0 };
    int idx = 0;
    const char *p = str;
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
        else if (*p == '/' || *p == ':' || *p == '\0') break;
        else return 0;
    }
    if (idx != 4) return 0;
    *out_ip_be = parts[0] | (parts[1] << 8) | (parts[2] << 16) | (parts[3] << 24);
    return 1;
}

void vvpn_ip_format(uint32_t ip_be, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    size_t pos = 0;
    pos = append_uint(out, out_sz, pos, ip_be & 0xFFu);
    pos = append_str(out, out_sz, pos, ".");
    pos = append_uint(out, out_sz, pos, (ip_be >> 8) & 0xFFu);
    pos = append_str(out, out_sz, pos, ".");
    pos = append_uint(out, out_sz, pos, (ip_be >> 16) & 0xFFu);
    pos = append_str(out, out_sz, pos, ".");
    append_uint(out, out_sz, pos, (ip_be >> 24) & 0xFFu);
}

int vvpn_ip_is_loopback(uint32_t ip_be) {
    uint8_t a = (uint8_t)(ip_be & 0xFFu);
    return (a == 127 || a == 0);
}

int vvpn_ip_is_cgnat(uint32_t ip_be) {
    uint8_t a = (uint8_t)(ip_be & 0xFFu);
    uint8_t b = (uint8_t)((ip_be >> 8) & 0xFFu);
    return (a == 100 && b >= 64 && b <= 127);
}

int vvpn_ip_is_lan(uint32_t ip_be) {
    uint8_t a = (uint8_t)(ip_be & 0xFFu);
    uint8_t b = (uint8_t)((ip_be >> 8) & 0xFFu);
    if (a == 10) return 1;
    if (a == 192 && b == 168) return 1;
    if (a == 172 && b >= 16 && b <= 31) return 1;
    if (a == 169 && b == 254) return 1;
    return 0;
}

int vvpn_ip_should_bypass(uint32_t ip_be, uint32_t vpn_server_ip_be, int bypass_lan) {
    if (vvpn_ip_is_loopback(ip_be)) return 1;
    if (vpn_server_ip_be != 0 && ip_be == vpn_server_ip_be) return 1;
    if (!bypass_lan) return 0;
    if (vvpn_ip_is_cgnat(ip_be)) return 0;
    return vvpn_ip_is_lan(ip_be);
}

size_t vvpn_ipv4_tcp_build(uint8_t *out, uint32_t src_ip_be, uint32_t dst_ip_be,
                           uint16_t src_port, uint16_t dst_port, uint32_t seq, uint32_t ack,
                           uint8_t flags, uint16_t win, const uint8_t *payload, size_t payload_len,
                           uint16_t ip_id) {
    return wg_build_ipv4_tcp(out, src_ip_be, dst_ip_be, src_port, dst_port,
                             seq, ack, flags, win, payload, payload_len, ip_id);
}

int vvpn_ipv4_tcp_parse(const uint8_t *ip_pkt, size_t ip_len, VvpnTcpPacket *out) {
    if (!ip_pkt || !out || ip_len < 40) return -1;
    if ((ip_pkt[0] >> 4) != 4 || ip_pkt[9] != 6) return -2;
    size_t ihl = (size_t)(ip_pkt[0] & 0x0Fu) * 4u;
    if (ihl < 20 || ip_len < ihl + 20) return -3;
    size_t tot = ((size_t)ip_pkt[2] << 8) | ip_pkt[3];
    if (tot < ihl + 20 || tot > ip_len) tot = ip_len;
    const uint8_t *tcp = ip_pkt + ihl;
    size_t doff = (size_t)((tcp[12] >> 4) & 0x0Fu) * 4u;
    if (doff < 20 || ihl + doff > tot) return -4;

    out->src_ip_be = (uint32_t)ip_pkt[12] | ((uint32_t)ip_pkt[13] << 8) |
                     ((uint32_t)ip_pkt[14] << 16) | ((uint32_t)ip_pkt[15] << 24);
    out->dst_ip_be = (uint32_t)ip_pkt[16] | ((uint32_t)ip_pkt[17] << 8) |
                     ((uint32_t)ip_pkt[18] << 16) | ((uint32_t)ip_pkt[19] << 24);
    out->src_port = (uint16_t)(((uint16_t)tcp[0] << 8) | tcp[1]);
    out->dst_port = (uint16_t)(((uint16_t)tcp[2] << 8) | tcp[3]);
    out->seq = ((uint32_t)tcp[4] << 24) | ((uint32_t)tcp[5] << 16) | ((uint32_t)tcp[6] << 8) | tcp[7];
    out->ack = ((uint32_t)tcp[8] << 24) | ((uint32_t)tcp[9] << 16) | ((uint32_t)tcp[10] << 8) | tcp[11];
    out->flags = tcp[13];
    out->payload = tcp + doff;
    out->payload_len = tot - ihl - doff;
    return 0;
}

static int io_write_all(vvpn_io_write_fn wr, void *ctx, const uint8_t *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = wr(ctx, buf + sent, len - sent);
        if (r <= 0) return -1;
        sent += (size_t)r;
    }
    return 0;
}

static int io_read_all(vvpn_io_read_fn rd, void *ctx, uint8_t *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        int r = rd(ctx, buf + got, len - got);
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

int vvpn_socks5_handshake(vvpn_io_read_fn rd, vvpn_io_write_fn wr, void *ctx,
                          uint32_t dst_ip_be, uint16_t dst_port_be,
                          const char *username, const char *password) {
    int has_auth = (username && username[0] != '\0');
    uint8_t greet[4];
    size_t glen = 0;
    greet[0] = 0x05;
    if (has_auth) { greet[1] = 2; greet[2] = 0x00; greet[3] = 0x02; glen = 4; }
    else { greet[1] = 1; greet[2] = 0x00; glen = 3; }
    if (io_write_all(wr, ctx, greet, glen) < 0) return -1;

    uint8_t rep[2];
    if (io_read_all(rd, ctx, rep, 2) < 0 || rep[0] != 0x05) return -2;
    if (rep[1] == 0x02) {
        if (!has_auth) return -3;
        size_t ul = nslen(username), pl = nslen(password ? password : "");
        if (ul > 63 || pl > 63) return -3;
        uint8_t abuf[132];
        abuf[0] = 0x01; abuf[1] = (uint8_t)ul;
        ncpy(abuf + 2, username, ul);
        abuf[2 + ul] = (uint8_t)pl;
        if (pl) ncpy(abuf + 3 + ul, password, pl);
        if (io_write_all(wr, ctx, abuf, 3 + ul + pl) < 0) return -4;
        uint8_t arep[2];
        if (io_read_all(rd, ctx, arep, 2) < 0 || arep[1] != 0x00) return -5;
    } else if (rep[1] != 0x00) {
        return -6;
    }

    uint8_t req[10];
    req[0] = 0x05; req[1] = 0x01; req[2] = 0x00; req[3] = 0x01;
    req[4] = (uint8_t)(dst_ip_be & 0xFFu);
    req[5] = (uint8_t)((dst_ip_be >> 8) & 0xFFu);
    req[6] = (uint8_t)((dst_ip_be >> 16) & 0xFFu);
    req[7] = (uint8_t)((dst_ip_be >> 24) & 0xFFu);
    req[8] = (uint8_t)(dst_port_be & 0xFFu);
    req[9] = (uint8_t)((dst_port_be >> 8) & 0xFFu);
    if (io_write_all(wr, ctx, req, 10) < 0) return -7;

    uint8_t cr[4];
    if (io_read_all(rd, ctx, cr, 4) < 0 || cr[0] != 0x05 || cr[1] != 0x00) return -8;
    uint8_t skip[260];
    if (cr[3] == 0x01) { if (io_read_all(rd, ctx, skip, 6) < 0) return -9; }
    else if (cr[3] == 0x03) {
        uint8_t dl = 0;
        if (io_read_all(rd, ctx, &dl, 1) < 0) return -9;
        if (io_read_all(rd, ctx, skip, (size_t)dl + 2u) < 0) return -9;
    } else if (cr[3] == 0x04) { if (io_read_all(rd, ctx, skip, 18) < 0) return -9; }
    else return -9;
    return 0;
}

int vvpn_http_connect_handshake(vvpn_io_read_fn rd, vvpn_io_write_fn wr, void *ctx,
                                uint32_t dst_ip_be, uint16_t dst_port_be,
                                const char *username, const char *password) {
    uint16_t port = (uint16_t)(((dst_port_be & 0xFFu) << 8) | ((dst_port_be >> 8) & 0xFFu));
    char ipstr[20];
    vvpn_ip_format(dst_ip_be, ipstr, sizeof(ipstr));
    char req[360];
    size_t pos = 0;
    pos = append_str(req, sizeof(req), pos, "CONNECT ");
    pos = append_str(req, sizeof(req), pos, ipstr);
    pos = append_str(req, sizeof(req), pos, ":");
    pos = append_uint(req, sizeof(req), pos, port);
    pos = append_str(req, sizeof(req), pos, " HTTP/1.1\r\nHost: ");
    pos = append_str(req, sizeof(req), pos, ipstr);
    pos = append_str(req, sizeof(req), pos, ":");
    pos = append_uint(req, sizeof(req), pos, port);
    pos = append_str(req, sizeof(req), pos, "\r\n");
    if (username && username[0]) {
        char up[132], b64[184];
        size_t upos = 0;
        upos = append_str(up, sizeof(up), upos, username);
        upos = append_str(up, sizeof(up), upos, ":");
        upos = append_str(up, sizeof(up), upos, password ? password : "");
        vvpn_b64_encode((const uint8_t *)up, upos, b64);
        pos = append_str(req, sizeof(req), pos, "Proxy-Authorization: Basic ");
        pos = append_str(req, sizeof(req), pos, b64);
        pos = append_str(req, sizeof(req), pos, "\r\n");
    }
    pos = append_str(req, sizeof(req), pos, "\r\n");
    if (io_write_all(wr, ctx, (const uint8_t *)req, pos) < 0) return -1;

    char resp[256];
    size_t got = 0;
    while (got + 1 < sizeof(resp)) {
        uint8_t ch = 0;
        if (io_read_all(rd, ctx, &ch, 1) < 0) return -2;
        resp[got++] = (char)ch;
        resp[got] = '\0';
        if (got >= 4 && resp[got - 4] == '\r' && resp[got - 3] == '\n' &&
            resp[got - 2] == '\r' && resp[got - 1] == '\n') break;
    }
    if (got < 12 || resp[9] != '2' || resp[10] != '0' || resp[11] != '0') return -3;
    return 0;
}

size_t vvpn_stun_build_request(uint8_t out20[20], const uint8_t txid12[12]) {
    out20[0] = 0x00; out20[1] = 0x01;
    out20[2] = 0x00; out20[3] = 0x00;
    out20[4] = 0x21; out20[5] = 0x12; out20[6] = 0xA4; out20[7] = 0x42;
    if (txid12) ncpy(out20 + 8, txid12, 12);
    else {
        static const uint8_t def_id[12] = { 0x56, 0x56, 0x50, 0x4E, 0x53, 0x54, 0x55, 0x4E, 0x01, 0x02, 0x03, 0x04 };
        ncpy(out20 + 8, def_id, 12);
    }
    return 20;
}

int vvpn_stun_parse_response(const uint8_t *resp, size_t resp_len,
                             uint32_t *out_ip_be, uint16_t *out_port) {
    if (!resp || resp_len < 28 || resp[0] != 0x01 || resp[1] != 0x01) return -1;
    size_t off = 20;
    while (off + 4 <= resp_len) {
        uint16_t atype = (uint16_t)(((uint16_t)resp[off] << 8) | resp[off + 1]);
        uint16_t alen  = (uint16_t)(((uint16_t)resp[off + 2] << 8) | resp[off + 3]);
        off += 4;
        if (off + alen > resp_len) break;
        if (atype == 0x0020 && alen >= 8 && resp[off + 1] == 0x01) {
            uint16_t xport = (uint16_t)((((uint16_t)resp[off + 2] << 8) | resp[off + 3]) ^ 0x2112u);
            uint32_t a = resp[off + 4] ^ 0x21u;
            uint32_t b = resp[off + 5] ^ 0x12u;
            uint32_t c = resp[off + 6] ^ 0xA4u;
            uint32_t d = resp[off + 7] ^ 0x42u;
            if (out_ip_be) *out_ip_be = a | (b << 8) | (c << 16) | (d << 24);
            if (out_port)  *out_port  = xport;
            return 0;
        }
        off += (alen + 3u) & ~3u;
    }
    return -2;
}

static void trim_copy(const char *s, size_t len, char *out, size_t out_sz) {
    size_t a = 0, b = len;
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    size_t n = b - a;
    if (n + 1 > out_sz) n = out_sz - 1;
    ncpy(out, s + a, n);
    out[n] = '\0';
}

int vvpn_wg_conf_parse(const char *conf_text, VvpnWgConf *out) {
    if (!conf_text || !out) return -1;
    nzmem(out, sizeof(*out));
    out->endpoint_port = 51820;
    int got_priv = 0, got_pub = 0, got_ep = 0;

    const char *p = conf_text;
    while (*p) {
        const char *ls = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        size_t ll = (size_t)(p - ls);
        while (*p == '\n' || *p == '\r') p++;

        const char *eq = NULL;
        for (size_t i = 0; i < ll; i++) {
            if (ls[i] == '#' || ls[i] == ';') { ll = i; break; }
            if (ls[i] == '=' && !eq) eq = ls + i;
        }
        if (!eq) continue;

        char k[32], v[96];
        trim_copy(ls, (size_t)(eq - ls), k, sizeof(k));
        trim_copy(eq + 1, ll - (size_t)(eq + 1 - ls), v, sizeof(v));
        if (!k[0] || !v[0]) continue;

        if (nseqi(k, "PrivateKey")) { nscpy(out->privkey_b64, sizeof(out->privkey_b64), v); got_priv = 1; }
        else if (nseqi(k, "PublicKey")) { nscpy(out->pubkey_b64, sizeof(out->pubkey_b64), v); got_pub = 1; }
        else if (nseqi(k, "PresharedKey")) { nscpy(out->psk_b64, sizeof(out->psk_b64), v); }
        else if (nseqi(k, "Address")) {
            for (size_t i = 0; v[i]; i++) if (v[i] == '/' || v[i] == ',') { v[i] = '\0'; break; }
            trim_copy(v, nslen(v), out->address, sizeof(out->address));
        } else if (nseqi(k, "DNS")) {
            for (size_t i = 0; v[i]; i++) if (v[i] == ',') { v[i] = '\0'; break; }
            trim_copy(v, nslen(v), out->dns, sizeof(out->dns));
        } else if (nseqi(k, "Endpoint")) {
            size_t vl = nslen(v);
            size_t col = vl;
            for (size_t i = vl; i > 0; i--) { if (v[i - 1] == ':') { col = i - 1; break; } }
            if (col < vl) {
                trim_copy(v, col, out->endpoint_host, sizeof(out->endpoint_host));
                int pt = nparse_u16(v + col + 1);
                out->endpoint_port = (pt > 0) ? (uint16_t)pt : 51820;
            } else {
                nscpy(out->endpoint_host, sizeof(out->endpoint_host), v);
                out->endpoint_port = 51820;
            }
            got_ep = 1;
        }
    }
    return (got_priv && got_pub && got_ep) ? 0 : -2;
}
