#include "ts_core.h"
#include "wg_core.h"

static void tzmem(void *p, size_t n) { uint8_t *b = (uint8_t *)p; for (size_t i = 0; i < n; i++) b[i] = 0; }
static void tcpy(void *d, const void *s, size_t n) { uint8_t *a = (uint8_t *)d; const uint8_t *b = (const uint8_t *)s; for (size_t i = 0; i < n; i++) a[i] = b[i]; }
static size_t tslen(const char *s) { size_t n = 0; while (s && s[n]) n++; return n; }

static void st16_be(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFFu); }
static uint16_t ld16_be(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static void st24_be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)((v >> 16) & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu); p[2] = (uint8_t)(v & 0xFFu); }
static uint32_t ld24_be(const uint8_t *p) { return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]; }
static void st32_be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)((v >> 16) & 0xFFu); p[2] = (uint8_t)((v >> 8) & 0xFFu); p[3] = (uint8_t)(v & 0xFFu); }
static uint32_t ld32_be(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static void st64_be(uint8_t *p, uint64_t v) { for (int i = 7; i >= 0; i--) { p[i] = (uint8_t)(v & 0xFFu); v >>= 8; } }
static uint32_t ld32_le(const uint8_t *p) { return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void st32_le(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu); p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu); }

int ts_hex_decode(const char *hex, uint8_t *out, size_t out_len) {
    if (!hex || !out) return -1;
    for (size_t i = 0; i < out_len; i++) {
        char c1 = hex[2 * i], c2 = hex[2 * i + 1];
        if (!c1 || !c2) return -1;
        int v1 = (c1 >= '0' && c1 <= '9') ? (c1 - '0') : ((c1 >= 'a' && c1 <= 'f') ? (c1 - 'a' + 10) : ((c1 >= 'A' && c1 <= 'F') ? (c1 - 'A' + 10) : -1));
        int v2 = (c2 >= '0' && c2 <= '9') ? (c2 - '0') : ((c2 >= 'a' && c2 <= 'f') ? (c2 - 'a' + 10) : ((c2 >= 'A' && c2 <= 'F') ? (c2 - 'A' + 10) : -1));
        if (v1 < 0 || v2 < 0) return -1;
        out[i] = (uint8_t)((v1 << 4) | v2);
    }
    return 0;
}

void ts_hex_encode(char *out, const uint8_t *in, size_t len) {
    static const char hx[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[2 * i] = hx[in[i] >> 4];
        out[2 * i + 1] = hx[in[i] & 15];
    }
    out[2 * len] = '\0';
}

size_t ts_b64_encode(const uint8_t *in, size_t len, char *out) {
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

static void mix_hash(uint8_t h[32], const uint8_t *data, size_t len) {
    uint8_t tmp[128];
    if (32 + len > sizeof(tmp)) return;
    tcpy(tmp, h, 32);
    if (data && len) tcpy(tmp + 32, data, len);
    wg_blake2s(h, 32, NULL, 0, tmp, 32 + len);
}

static size_t format_prologue(uint16_t ver, uint8_t out[40]) {
    static const char pfx[] = "Tailscale Control Protocol v";
    size_t n = 28;
    tcpy(out, pfx, n);
    char digits[8];
    int dn = 0;
    uint16_t v = ver;
    if (v == 0) digits[dn++] = '0';
    else {
        while (v > 0 && dn < 6) { digits[dn++] = (char)('0' + (v % 10)); v /= 10; }
    }
    while (dn > 0) out[n++] = (uint8_t)digits[--dn];
    return n;
}

void ts_noise_init_handshake(TsNoiseConn *c, const uint8_t mach_priv[32], const uint8_t ctrl_pub[32],
                             const uint8_t rand32[32], uint16_t proto_ver, uint8_t out_init101[101]) {
    static const char PNAME[] = "Noise_IK_25519_ChaChaPoly_BLAKE2s";
    static const uint8_t ZERO12[12] = {0};

    tzmem(c, sizeof(*c));
    c->proto_ver = proto_ver;
    c->next_stream_id = 1;
    tcpy(c->mach_priv, mach_priv, 32);
    wg_x25519_base(c->mach_pub, c->mach_priv);
    tcpy(c->ephem_priv, rand32, 32);
    wg_x25519_base(c->ephem_pub, c->ephem_priv);
    tcpy(c->ctrl_pub, ctrl_pub, 32);

    wg_blake2s(c->h, 32, NULL, 0, (const uint8_t *)PNAME, 33);
    tcpy(c->ck, c->h, 32);

    uint8_t pro[40];
    size_t pro_len = format_prologue(proto_ver, pro);
    mix_hash(c->h, pro, pro_len);
    mix_hash(c->h, c->ctrl_pub, 32);

    st16_be(out_init101 + 0, proto_ver);
    out_init101[2] = 1;
    st16_be(out_init101 + 3, 96);
    tcpy(out_init101 + 5, c->ephem_pub, 32);
    mix_hash(c->h, c->ephem_pub, 32);

    uint8_t dh[32], k[32];
    wg_x25519(dh, c->ephem_priv, c->ctrl_pub);
    wg_hkdf2(c->ck, k, c->ck, dh, 32);
    wg_aead_encrypt_n12(out_init101 + 37, c->mach_pub, 32, c->h, 32, k, ZERO12);
    mix_hash(c->h, out_init101 + 37, 48);

    wg_x25519(dh, c->mach_priv, c->ctrl_pub);
    wg_hkdf2(c->ck, k, c->ck, dh, 32);
    wg_aead_encrypt_n12(out_init101 + 85, NULL, 0, c->h, 32, k, ZERO12);
    mix_hash(c->h, out_init101 + 85, 16);
}

static int raw_read_exact(TsNoiseConn *c, uint8_t *buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        int r = c->rd(c->io_ctx, buf + got, n - got);
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static int raw_write_exact(TsNoiseConn *c, const uint8_t *buf, size_t n) {
    size_t sent = 0;
    while (sent < n) {
        int r = c->wr(c->io_ctx, buf + sent, n - sent);
        if (r <= 0) return -1;
        sent += (size_t)r;
    }
    return 0;
}

int ts_noise_finish_handshake(TsNoiseConn *c, ts_read_fn rd, ts_write_fn wr, void *io_ctx) {
    static const uint8_t ZERO12[12] = {0};
    c->rd = rd;
    c->wr = wr;
    c->io_ctx = io_ctx;

    uint8_t hdr[3];
    if (raw_read_exact(c, hdr, 3) < 0) return -1;
    uint16_t plen = ld16_be(hdr + 1);
    if (hdr[0] != 2 || plen != 48) return -2;

    uint8_t payload[48];
    if (raw_read_exact(c, payload, 48) < 0) return -3;

    const uint8_t *srv_eph = payload;
    const uint8_t *tag = payload + 32;
    mix_hash(c->h, srv_eph, 32);

    uint8_t dh[32], k[32];
    wg_x25519(dh, c->ephem_priv, srv_eph);
    wg_hkdf2(c->ck, k, c->ck, dh, 32);

    wg_x25519(dh, c->mach_priv, srv_eph);
    wg_hkdf2(c->ck, k, c->ck, dh, 32);

    if (wg_aead_decrypt_n12(NULL, tag, 16, c->h, 32, k, ZERO12) < 0) return -4;
    mix_hash(c->h, tag, 16);

    wg_hkdf2(c->tx_key, c->rx_key, c->ck, NULL, 0);
    c->tx_nonce = 0;
    c->rx_nonce = 0;
    c->established = 1;
    return 0;
}

int ts_noise_write(TsNoiseConn *c, const uint8_t *data, size_t len) {
    if (!c->established) return -1;
    size_t off = 0;
    uint8_t pkt[3 + 4000 + 16];
    while (off < len) {
        size_t chunk = (len - off > 3800) ? 3800 : (len - off);
        uint8_t n12[12];
        tzmem(n12, 4);
        st64_be(n12 + 4, c->tx_nonce++);
        pkt[0] = 4;
        st16_be(pkt + 1, (uint16_t)(chunk + 16));
        wg_aead_encrypt_n12(pkt + 3, data + off, chunk, NULL, 0, c->tx_key, n12);
        if (raw_write_exact(c, pkt, 3 + chunk + 16) < 0) return -1;
        off += chunk;
    }
    return 0;
}

int ts_noise_read_exact(TsNoiseConn *c, uint8_t *out, size_t len) {
    if (!c->established) return -1;
    size_t got = 0;
    while (got < len) {
        if (c->rx_off < c->rx_len) {
            size_t avail = c->rx_len - c->rx_off;
            size_t take = (len - got < avail) ? (len - got) : avail;
            tcpy(out + got, c->rx_plain + c->rx_off, take);
            c->rx_off += take;
            got += take;
            continue;
        }
        uint8_t hdr[3];
        if (raw_read_exact(c, hdr, 3) < 0) return -1;
        if (hdr[0] != 4) return -2;
        uint16_t clen = ld16_be(hdr + 1);
        if (clen < 16 || clen > sizeof(c->rx_plain) + 16) return -3;
        uint8_t ct[4096 + 16];
        if (raw_read_exact(c, ct, clen) < 0) return -4;
        uint8_t n12[12];
        tzmem(n12, 4);
        st64_be(n12 + 4, c->rx_nonce++);
        int plen = wg_aead_decrypt_n12(c->rx_plain, ct, clen, NULL, 0, c->rx_key, n12);
        if (plen < 0) return -5;
        c->rx_off = 0;
        c->rx_len = (size_t)plen;
    }
    return 0;
}

static size_t hpack_lit(uint8_t *out, uint8_t name_idx, const char *name, const char *val) {
    size_t o = 0;
    if (name_idx > 0) {
        out[o++] = name_idx;
    } else {
        out[o++] = 0x00;
        size_t nl = tslen(name);
        out[o++] = (uint8_t)nl;
        tcpy(out + o, name, nl);
        o += nl;
    }
    size_t vl = tslen(val);
    out[o++] = (uint8_t)vl;
    tcpy(out + o, val, vl);
    o += vl;
    return o;
}

static int h2_send_frame(TsNoiseConn *c, uint8_t type, uint8_t flags, uint32_t sid, const uint8_t *pl, size_t len) {
    uint8_t hdr[9];
    st24_be(hdr + 0, (uint32_t)len);
    hdr[3] = type;
    hdr[4] = flags;
    st32_be(hdr + 5, sid & 0x7FFFFFFFu);
    if (ts_noise_write(c, hdr, 9) < 0) return -1;
    if (pl && len > 0) {
        if (ts_noise_write(c, pl, len) < 0) return -1;
    }
    return 0;
}

int ts_h2_init(TsNoiseConn *c) {
    static const char PREFACE[] = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
    if (ts_noise_write(c, (const uint8_t *)PREFACE, 24) < 0) return -1;
    uint8_t set_pl[12] = {
        0x00, 0x03, 0x00, 0x00, 0x00, 0x64,
        0x00, 0x04, 0x00, 0x04, 0x00, 0x00
    };
    if (h2_send_frame(c, 4, 0, 0, set_pl, 12) < 0) return -1;
    uint8_t wu0[4] = { 0x00, 0x04, 0x00, 0x00 };
    if (h2_send_frame(c, 8, 0, 0, wu0, 4) < 0) return -1;

    uint8_t peek[9];
    if (ts_noise_read_exact(c, peek, 9) < 0) return -1;
    if (peek[0] == 0xFF && peek[1] == 0xFF && peek[2] == 0xFF && peek[3] == 'T' && peek[4] == 'S') {
        uint32_t elen = ld32_be(peek + 5);
        uint8_t skip[256];
        while (elen > 0) {
            size_t ch = elen > sizeof(skip) ? sizeof(skip) : elen;
            if (ts_noise_read_exact(c, skip, ch) < 0) return -1;
            elen -= (uint32_t)ch;
        }
        return 0;
    }
    uint32_t flen = ld24_be(peek + 0);
    uint8_t ftype = peek[3], fflags = peek[4];
    uint8_t skip[256];
    while (flen > 0) {
        size_t ch = flen > sizeof(skip) ? sizeof(skip) : flen;
        if (ts_noise_read_exact(c, skip, ch) < 0) return -1;
        flen -= (uint32_t)ch;
    }
    if (ftype == 4 && !(fflags & 0x01)) h2_send_frame(c, 4, 0x01, 0, NULL, 0);
    return 0;
}

static int ts_h2_post_internal(TsNoiseConn *c, const char *authority, const char *path,
                               const char *json_body, char *resp_buf, size_t resp_cap,
                               int *out_http_status, int stop_first_lenprefixed) {
    uint32_t sid = c->next_stream_id;
    c->next_stream_id += 2;

    uint8_t hblk[512];
    size_t hl = 0;
    hblk[hl++] = 0x83;
    hblk[hl++] = 0x87;
    hl += hpack_lit(hblk + hl, 0x04, NULL, path);
    hl += hpack_lit(hblk + hl, 0x01, NULL, authority);
    hl += hpack_lit(hblk + hl, 0x00, "content-type", "application/json");
    hl += hpack_lit(hblk + hl, 0x00, "user-agent", "VitaVPN/1.3");

    size_t blen = tslen(json_body);
    if (h2_send_frame(c, 1, 0x04, sid, hblk, hl) < 0) return -1;
    if (h2_send_frame(c, 0, 0x01, sid, (const uint8_t *)json_body, blen) < 0) return -1;

    size_t resp_len = 0;
    if (out_http_status) *out_http_status = 0;
    if (resp_buf && resp_cap > 0) resp_buf[0] = '\0';

    uint8_t chunk[1024];
    for (int iter = 0; iter < 512; iter++) {
        uint8_t fhdr[9];
        if (ts_noise_read_exact(c, fhdr, 9) < 0) return -2;
        uint32_t flen = ld24_be(fhdr + 0);
        uint8_t ftype = fhdr[3];
        uint8_t fflags = fhdr[4];
        uint32_t fsid = ld32_be(fhdr + 5) & 0x7FFFFFFFu;

        if (ftype == 0 && fsid == sid) {
            uint8_t pad = 0;
            uint32_t rem = flen;
            if ((fflags & 0x08) && rem > 0) {
                if (ts_noise_read_exact(c, &pad, 1) < 0) return -4;
                rem--;
            }
            uint32_t data_rem = (rem > pad) ? (rem - pad) : 0;
            uint32_t data_tot = data_rem;
            while (data_rem > 0) {
                size_t ch = (data_rem > sizeof(chunk)) ? sizeof(chunk) : data_rem;
                if (ts_noise_read_exact(c, chunk, ch) < 0) return -4;
                if (resp_buf && resp_len + 1 < resp_cap) {
                    size_t avail = resp_cap - 1 - resp_len;
                    size_t take = (ch < avail) ? ch : avail;
                    tcpy(resp_buf + resp_len, chunk, take);
                    resp_len += take;
                    resp_buf[resp_len] = '\0';
                }
                data_rem -= (uint32_t)ch;
            }
            uint32_t pad_rem = (rem > data_tot) ? (rem - data_tot) : 0;
            while (pad_rem > 0) {
                size_t ch = (pad_rem > sizeof(chunk)) ? sizeof(chunk) : pad_rem;
                if (ts_noise_read_exact(c, chunk, ch) < 0) return -4;
                pad_rem -= (uint32_t)ch;
            }
            if (flen > 0) {
                uint8_t wu[4];
                st32_be(wu, flen);
                h2_send_frame(c, 8, 0, 0, wu, 4);
                h2_send_frame(c, 8, 0, sid, wu, 4);
            }
            if (stop_first_lenprefixed && resp_buf && resp_len >= 4) {
                uint32_t want = 4u + ld32_le((const uint8_t *)resp_buf);
                if (want > 4u && want < 262144u && resp_len >= (size_t)want) break;
            }
            if (fflags & 0x01) break;
            continue;
        }

        uint8_t first8[8];
        tzmem(first8, 8);
        uint32_t rem = flen;
        uint32_t read_off = 0;
        while (rem > 0) {
            size_t ch = (rem > sizeof(chunk)) ? sizeof(chunk) : rem;
            if (ts_noise_read_exact(c, chunk, ch) < 0) return -4;
            if (read_off < 8) {
                size_t cp = (ch < (8 - read_off)) ? ch : (8 - read_off);
                tcpy(first8 + read_off, chunk, cp);
            }
            read_off += (uint32_t)ch;
            rem -= (uint32_t)ch;
        }

        if (ftype == 4 && !(fflags & 0x01)) {
            h2_send_frame(c, 4, 0x01, 0, NULL, 0);
        } else if (ftype == 6 && !(fflags & 0x01) && flen == 8) {
            h2_send_frame(c, 6, 0x01, 0, first8, 8);
        } else if (ftype == 1 && fsid == sid) {
            if (out_http_status && flen > 0) {
                if (first8[0] == 0x88) *out_http_status = 200;
                else if (first8[0] == 0x8C) *out_http_status = 400;
                else if (first8[0] == 0x8D) *out_http_status = 404;
                else if (first8[0] == 0x8E) *out_http_status = 500;
                else *out_http_status = 200;
            }
            if (fflags & 0x01) break;
        } else if (ftype == 3 && fsid == sid) {
            return -5;
        } else if (ftype == 7) {
            break;
        }
    }
    return (int)resp_len;
}

int ts_h2_post_json(TsNoiseConn *c, const char *authority, const char *path,
                    const char *json_body, char *resp_buf, size_t resp_cap, int *out_http_status) {
    return ts_h2_post_internal(c, authority, path, json_body, resp_buf, resp_cap, out_http_status, 0);
}

int ts_h2_post_map_stream(TsNoiseConn *c, const char *authority, const char *path,
                          const char *json_body, char *resp_buf, size_t resp_cap, int *out_http_status) {
    return ts_h2_post_internal(c, authority, path, json_body, resp_buf, resp_cap, out_http_status, 1);
}

static uint32_t srotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

static void salsa20_core(uint8_t out[64], const uint8_t in[16], const uint8_t k[32], int hsalsa) {
    static const uint32_t SIG[4] = { 0x61707865u, 0x3320646Eu, 0x79622D32u, 0x6B206574u };
    uint32_t x[16], j[16];
    j[0] = SIG[0]; j[5] = SIG[1]; j[10] = SIG[2]; j[15] = SIG[3];
    j[1] = ld32_le(k + 0);  j[2] = ld32_le(k + 4);  j[3] = ld32_le(k + 8);  j[4] = ld32_le(k + 12);
    j[11] = ld32_le(k + 16); j[12] = ld32_le(k + 20); j[13] = ld32_le(k + 24); j[14] = ld32_le(k + 28);
    j[6] = ld32_le(in + 0); j[7] = ld32_le(in + 4); j[8] = ld32_le(in + 8); j[9] = ld32_le(in + 12);
    for (int i = 0; i < 16; i++) x[i] = j[i];
    for (int r = 0; r < 10; r++) {
        x[4] ^= srotl(x[0] + x[12], 7);  x[8] ^= srotl(x[4] + x[0], 9);   x[12] ^= srotl(x[8] + x[4], 13);  x[0] ^= srotl(x[12] + x[8], 18);
        x[9] ^= srotl(x[5] + x[1], 7);   x[13] ^= srotl(x[9] + x[5], 9);  x[1] ^= srotl(x[13] + x[9], 13);  x[5] ^= srotl(x[1] + x[13], 18);
        x[14] ^= srotl(x[10] + x[6], 7); x[2] ^= srotl(x[14] + x[10], 9); x[6] ^= srotl(x[2] + x[14], 13);  x[10] ^= srotl(x[6] + x[2], 18);
        x[3] ^= srotl(x[15] + x[11], 7); x[7] ^= srotl(x[3] + x[15], 9);  x[11] ^= srotl(x[7] + x[3], 13);  x[15] ^= srotl(x[11] + x[7], 18);
        x[1] ^= srotl(x[0] + x[3], 7);   x[2] ^= srotl(x[1] + x[0], 9);   x[3] ^= srotl(x[2] + x[1], 13);   x[0] ^= srotl(x[3] + x[2], 18);
        x[6] ^= srotl(x[5] + x[4], 7);   x[7] ^= srotl(x[6] + x[5], 9);   x[4] ^= srotl(x[7] + x[6], 13);   x[5] ^= srotl(x[4] + x[7], 18);
        x[11] ^= srotl(x[10] + x[9], 7); x[8] ^= srotl(x[11] + x[10], 9); x[9] ^= srotl(x[8] + x[11], 13);  x[10] ^= srotl(x[9] + x[8], 18);
        x[12] ^= srotl(x[15] + x[14], 7); x[13] ^= srotl(x[12] + x[15], 9); x[14] ^= srotl(x[13] + x[12], 13); x[15] ^= srotl(x[14] + x[13], 18);
    }
    if (hsalsa) {
        st32_le(out + 0, x[0]);  st32_le(out + 4, x[5]);  st32_le(out + 8, x[10]); st32_le(out + 12, x[15]);
        st32_le(out + 16, x[6]); st32_le(out + 20, x[7]); st32_le(out + 24, x[8]); st32_le(out + 28, x[9]);
    } else {
        for (int i = 0; i < 16; i++) st32_le(out + 4 * i, x[i] + j[i]);
    }
}

static void poly1305_onetime(uint8_t mac[16], const uint8_t *m, size_t bytes, const uint8_t key[32]) {
    uint32_t r0 = ld32_le(key + 0) & 0x03ffffffu;
    uint32_t r1 = (ld32_le(key + 3) >> 2) & 0x03ffff03u;
    uint32_t r2 = (ld32_le(key + 6) >> 4) & 0x03ffc0ffu;
    uint32_t r3 = (ld32_le(key + 9) >> 6) & 0x03f03fffu;
    uint32_t r4 = (ld32_le(key + 12) >> 8) & 0x000fffffu;
    uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = 0, h1 = 0, h2 = 0, h3 = 0, h4 = 0;
    size_t off = 0;
    while (off < bytes) {
        uint8_t blk[16];
        size_t take = (bytes - off >= 16) ? 16 : (bytes - off);
        uint32_t hibit = (take == 16) ? (1u << 24) : 0u;
        tzmem(blk, 16);
        tcpy(blk, m + off, take);
        if (take < 16) blk[take] = 1;
        h0 += ld32_le(blk + 0) & 0x03ffffffu;
        h1 += (ld32_le(blk + 3) >> 2) & 0x03ffffffu;
        h2 += (ld32_le(blk + 6) >> 4) & 0x03ffffffu;
        h3 += (ld32_le(blk + 9) >> 6) & 0x03ffffffu;
        h4 += (ld32_le(blk + 12) >> 8) | hibit;
        uint64_t d0 = (uint64_t)h0*r0 + (uint64_t)h1*s4 + (uint64_t)h2*s3 + (uint64_t)h3*s2 + (uint64_t)h4*s1;
        uint64_t d1 = (uint64_t)h0*r1 + (uint64_t)h1*r0 + (uint64_t)h2*s4 + (uint64_t)h3*s3 + (uint64_t)h4*s2;
        uint64_t d2 = (uint64_t)h0*r2 + (uint64_t)h1*r1 + (uint64_t)h2*r0 + (uint64_t)h3*s4 + (uint64_t)h4*s3;
        uint64_t d3 = (uint64_t)h0*r3 + (uint64_t)h1*r2 + (uint64_t)h2*r1 + (uint64_t)h3*r0 + (uint64_t)h4*s4;
        uint64_t d4 = (uint64_t)h0*r4 + (uint64_t)h1*r3 + (uint64_t)h2*r2 + (uint64_t)h3*r1 + (uint64_t)h4*r0;
        uint32_t c;
        c = (uint32_t)(d0 >> 26); h0 = (uint32_t)d0 & 0x03ffffffu; d1 += c;
        c = (uint32_t)(d1 >> 26); h1 = (uint32_t)d1 & 0x03ffffffu; d2 += c;
        c = (uint32_t)(d2 >> 26); h2 = (uint32_t)d2 & 0x03ffffffu; d3 += c;
        c = (uint32_t)(d3 >> 26); h3 = (uint32_t)d3 & 0x03ffffffu; d4 += c;
        c = (uint32_t)(d4 >> 26); h4 = (uint32_t)d4 & 0x03ffffffu; h0 += c * 5;
        c = (h0 >> 26); h0 &= 0x03ffffffu; h1 += c;
        off += take;
    }
    uint32_t c = h1 >> 26; h1 &= 0x03ffffffu; h2 += c;
    c = h2 >> 26; h2 &= 0x03ffffffu; h3 += c;
    c = h3 >> 26; h3 &= 0x03ffffffu; h4 += c;
    c = h4 >> 26; h4 &= 0x03ffffffu; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x03ffffffu; h1 += c;
    uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x03ffffffu;
    uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x03ffffffu;
    uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x03ffffffu;
    uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x03ffffffu;
    uint32_t g4 = h4 + c - (1u << 26);
    uint32_t mask = (g4 >> 31) - 1u;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;
    h0 = (h0 | (h1 << 26)) & 0xffffffffu;
    h1 = ((h1 >> 6) | (h2 << 20)) & 0xffffffffu;
    h2 = ((h2 >> 12) | (h3 << 14)) & 0xffffffffu;
    h3 = ((h3 >> 18) | (h4 << 8)) & 0xffffffffu;
    uint64_t f;
    f = (uint64_t)h0 + ld32_le(key + 16); h0 = (uint32_t)f;
    f = (uint64_t)h1 + ld32_le(key + 20) + (f >> 32); h1 = (uint32_t)f;
    f = (uint64_t)h2 + ld32_le(key + 24) + (f >> 32); h2 = (uint32_t)f;
    f = (uint64_t)h3 + ld32_le(key + 28) + (f >> 32); h3 = (uint32_t)f;
    st32_le(mac + 0, h0); st32_le(mac + 4, h1); st32_le(mac + 8, h2); st32_le(mac + 12, h3);
}

void ts_nacl_box(uint8_t *ct, const uint8_t *pt, size_t pt_len, const uint8_t nonce24[24],
                 const uint8_t peer_pub[32], const uint8_t my_priv[32]) {
    uint8_t shared[32], z16[16], shared_k[64], sub_k[64];
    tzmem(z16, 16);
    wg_x25519(shared, my_priv, peer_pub);
    salsa20_core(shared_k, z16, shared, 1);
    salsa20_core(sub_k, nonce24, shared_k, 1);

    uint8_t in16[16], blk[64], poly_key[32];
    tcpy(in16, nonce24 + 16, 8);
    tzmem(in16 + 8, 8);
    salsa20_core(blk, in16, sub_k, 0);
    tcpy(poly_key, blk, 32);

    size_t i = 0;
    size_t first = (pt_len < 32) ? pt_len : 32;
    for (size_t k = 0; k < first; k++) ct[16 + k] = pt[k] ^ blk[32 + k];
    i = first;
    uint32_t cnt = 1;
    while (i < pt_len) {
        st32_le(in16 + 8, cnt++);
        salsa20_core(blk, in16, sub_k, 0);
        size_t take = (pt_len - i < 64) ? (pt_len - i) : 64;
        for (size_t k = 0; k < take; k++) ct[16 + i + k] = pt[i + k] ^ blk[k];
        i += take;
    }
    poly1305_onetime(ct, ct + 16, pt_len, poly_key);
}
