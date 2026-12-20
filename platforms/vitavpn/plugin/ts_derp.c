#include "ts_derp.h"
#include "wg_core.h"

static void dzmem(void *p, size_t n) { uint8_t *b = (uint8_t *)p; for (size_t i = 0; i < n; i++) b[i] = 0; }
static void dcpy(void *d, const void *s, size_t n) { uint8_t *a = (uint8_t *)d; const uint8_t *b = (const uint8_t *)s; for (size_t i = 0; i < n; i++) a[i] = b[i]; }
static size_t dslen(const char *s) { size_t n = 0; while (s && s[n]) n++; return n; }

static void d16_be(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFFu); }
static uint16_t l16_be(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static void d24_be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)((v >> 16) & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu); p[2] = (uint8_t)(v & 0xFFu); }
static uint32_t l24_be(const uint8_t *p) { return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]; }
static void d32_be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)((v >> 16) & 0xFFu); p[2] = (uint8_t)((v >> 8) & 0xFFu); p[3] = (uint8_t)(v & 0xFFu); }
static uint32_t l32_be(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

typedef struct {
    uint32_t s[8];
    uint8_t  buf[64];
    uint64_t bits;
    size_t   blen;
} Sha256Ctx;

static const uint32_t SHA256_K[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static void sha256_init(Sha256Ctx *c) {
    c->s[0]=0x6a09e667u; c->s[1]=0xbb67ae85u; c->s[2]=0x3c6ef372u; c->s[3]=0xa54ff53au;
    c->s[4]=0x510e527fu; c->s[5]=0x9b05688cu; c->s[6]=0x1f83d9abu; c->s[7]=0x5be0cd19u;
    c->bits = 0; c->blen = 0;
}

static void sha256_compress(Sha256Ctx *c, const uint8_t b[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = l32_be(b + 4 * i);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i-15],7) ^ rotr32(w[i-15],18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2],17) ^ rotr32(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=c->s[0], b0=c->s[1], c0=c->s[2], d=c->s[3], e=c->s[4], f=c->s[5], g=c->s[6], h=c->s[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e,6) ^ rotr32(e,11) ^ rotr32(e,25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + SHA256_K[i] + w[i];
        uint32_t S0 = rotr32(a,2) ^ rotr32(a,13) ^ rotr32(a,22);
        uint32_t maj = (a & b0) ^ (a & c0) ^ (b0 & c0);
        uint32_t t2 = S0 + maj;
        h=g; g=f; f=e; e=d+t1; d=c0; c0=b0; b0=a; a=t1+t2;
    }
    c->s[0]+=a; c->s[1]+=b0; c->s[2]+=c0; c->s[3]+=d; c->s[4]+=e; c->s[5]+=f; c->s[6]+=g; c->s[7]+=h;
}

static void sha256_update(Sha256Ctx *c, const uint8_t *d, size_t n) {
    c->bits += (uint64_t)n * 8ULL;
    size_t i = 0;
    if (c->blen > 0) {
        size_t take = 64 - c->blen;
        if (take > n) take = n;
        dcpy(c->buf + c->blen, d, take);
        c->blen += take; i += take;
        if (c->blen == 64) { sha256_compress(c, c->buf); c->blen = 0; }
    }
    while (i + 64 <= n) { sha256_compress(c, d + i); i += 64; }
    if (i < n) { dcpy(c->buf, d + i, n - i); c->blen = n - i; }
}

static void sha256_final(Sha256Ctx *c, uint8_t out[32]) {
    Sha256Ctx tmp = *c;
    tmp.buf[tmp.blen++] = 0x80;
    if (tmp.blen > 56) {
        while (tmp.blen < 64) tmp.buf[tmp.blen++] = 0;
        sha256_compress(&tmp, tmp.buf);
        tmp.blen = 0;
    }
    while (tmp.blen < 56) tmp.buf[tmp.blen++] = 0;
    for (int i = 0; i < 8; i++) tmp.buf[56 + i] = (uint8_t)(tmp.bits >> (56 - 8 * i));
    sha256_compress(&tmp, tmp.buf);
    for (int i = 0; i < 8; i++) d32_be(out + 4 * i, tmp.s[i]);
}

static void hmac_sha256(uint8_t out[32], const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen) {
    uint8_t kblk[64], ipad[64], opad[64], ih[32];
    dzmem(kblk, 64);
    if (klen > 64) {
        Sha256Ctx hc; sha256_init(&hc); sha256_update(&hc, key, klen); sha256_final(&hc, kblk);
    } else if (klen > 0) {
        dcpy(kblk, key, klen);
    }
    for (int i = 0; i < 64; i++) { ipad[i] = kblk[i] ^ 0x36u; opad[i] = kblk[i] ^ 0x5cu; }
    Sha256Ctx c1; sha256_init(&c1); sha256_update(&c1, ipad, 64); if (mlen) sha256_update(&c1, msg, mlen); sha256_final(&c1, ih);
    Sha256Ctx c2; sha256_init(&c2); sha256_update(&c2, opad, 64); sha256_update(&c2, ih, 32); sha256_final(&c2, out);
}

static void hkdf_extract_sha256(uint8_t prk[32], const uint8_t *salt, size_t slen, const uint8_t *ikm, size_t ilen) {
    uint8_t z[32]; dzmem(z, 32);
    hmac_sha256(prk, salt ? salt : z, salt ? slen : 32, ikm, ilen);
}

static void hkdf_expand_label(uint8_t *out, size_t out_len, const uint8_t secret[32],
                              const char *label, const uint8_t *ctx, size_t ctx_len) {
    uint8_t info[128], blk[32];
    size_t ll = dslen(label);
    size_t pos = 0;
    d16_be(info + pos, (uint16_t)out_len); pos += 2;
    info[pos++] = (uint8_t)(6 + ll);
    dcpy(info + pos, "tls13 ", 6); pos += 6;
    dcpy(info + pos, label, ll); pos += ll;
    info[pos++] = (uint8_t)ctx_len;
    if (ctx && ctx_len) { dcpy(info + pos, ctx, ctx_len); pos += ctx_len; }
    info[pos++] = 0x01;
    hmac_sha256(blk, secret, 32, info, pos);
    dcpy(out, blk, out_len);
}

static void derive_secret(uint8_t out[32], const uint8_t secret[32], const char *label, const uint8_t hash[32]) {
    hkdf_expand_label(out, 32, secret, label, hash, 32);
}

static int raw_rd(TsTls13 *t, uint8_t *buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        int r = t->rd(t->io_ctx, buf + got, n - got);
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static int raw_wr(TsTls13 *t, const uint8_t *buf, size_t n) {
    size_t sent = 0;
    while (sent < n) {
        int r = t->wr(t->io_ctx, buf + sent, n - sent);
        if (r <= 0) return -1;
        sent += (size_t)r;
    }
    return 0;
}

static void make_tls_nonce(uint8_t out[12], const uint8_t iv[12], uint64_t seq) {
    dcpy(out, iv, 12);
    for (int i = 0; i < 8; i++) out[11 - i] ^= (uint8_t)((seq >> (8 * i)) & 0xFFu);
}

static int tls_write_record(TsTls13 *t, uint8_t inner_type, const uint8_t *data, size_t len) {
    if (!t->encrypted) {
        uint8_t hdr[5] = { inner_type, 0x03, 0x03, (uint8_t)(len >> 8), (uint8_t)(len & 0xFFu) };
        if (raw_wr(t, hdr, 5) < 0) return -1;
        return len ? raw_wr(t, data, len) : 0;
    }
    uint8_t plain[2048 + 1], out[5 + 2048 + 1 + 16];
    size_t off = 0;
    while (off < len) {
        size_t ch = (len - off > 2000) ? 2000 : (len - off);
        dcpy(plain, data + off, ch);
        plain[ch] = inner_type;
        size_t ct_len = ch + 1 + 16;
        out[0] = 23; out[1] = 0x03; out[2] = 0x03; d16_be(out + 3, (uint16_t)ct_len);
        uint8_t nonce[12];
        make_tls_nonce(nonce, t->c_iv, t->c_seq++);
        wg_aead_encrypt_n12(out + 5, plain, ch + 1, out, 5, t->c_key, nonce);
        if (raw_wr(t, out, 5 + ct_len) < 0) return -1;
        off += ch;
    }
    return 0;
}

static uint8_t g_tls_ct[16640];
static uint8_t g_tls_rec[16384];
static uint8_t g_tls_hbuf[16384];

static int tls_read_record(TsTls13 *t, uint8_t *out_type, uint8_t *out_buf, size_t out_cap) {
    for (int iter = 0; iter < 16; iter++) {
        uint8_t hdr[5];
        if (raw_rd(t, hdr, 5) < 0) return -1;
        uint8_t rtype = hdr[0];
        uint16_t rlen = l16_be(hdr + 3);
        if (rtype == 20) {
            uint8_t sk[16];
            if (rlen > sizeof(sk) || raw_rd(t, sk, rlen) < 0) return -2;
            continue;
        }
        if (rlen > out_cap + 32) return -3;
        if (!t->encrypted) {
            if (rlen > out_cap || raw_rd(t, out_buf, rlen) < 0) return -4;
            *out_type = rtype;
            return (int)rlen;
        }
        if (rtype != 23 || rlen < 17) return -5;
        if (rlen > sizeof(g_tls_ct) || raw_rd(t, g_tls_ct, rlen) < 0) return -6;
        uint8_t nonce[12];
        make_tls_nonce(nonce, t->s_iv, t->s_seq++);
        int plen = wg_aead_decrypt_n12(g_tls_ct, g_tls_ct, rlen, hdr, 5, t->s_key, nonce);
        if (plen < 1) return -7;
        while (plen > 0 && g_tls_ct[plen - 1] == 0) plen--;
        if (plen < 1) return -8;
        *out_type = g_tls_ct[plen - 1];
        size_t dlen = (size_t)(plen - 1);
        if (dlen > out_cap) return -9;
        dcpy(out_buf, g_tls_ct, dlen);
        return (int)dlen;
    }
    return -10;
}

int ts_tls13_handshake(TsTls13 *t, ts_read_fn rd, ts_write_fn wr, void *io_ctx,
                       const char *sni_host, const uint8_t rand64[64]) {
    dzmem(t, sizeof(*t));
    t->rd = rd; t->wr = wr; t->io_ctx = io_ctx;

    uint8_t xpriv[32], xpub[32];
    dcpy(xpriv, rand64, 32);
    wg_x25519_base(xpub, xpriv);

    uint8_t ch[512];
    size_t p = 4;
    ch[p++] = 0x03; ch[p++] = 0x03;
    dcpy(ch + p, rand64 + 32, 32); p += 32;
    ch[p++] = 32;
    for (int i = 0; i < 32; i++) ch[p++] = (uint8_t)(rand64[i] ^ 0x5Au);
    d16_be(ch + p, 2); p += 2;
    d16_be(ch + p, 0x1303u); p += 2;
    ch[p++] = 1; ch[p++] = 0;

    size_t ext_len_pos = p; p += 2;
    size_t sni_l = dslen(sni_host);
    if (sni_l > 0 && sni_l < 120) {
        d16_be(ch + p, 0x0000u); p += 2;
        d16_be(ch + p, (uint16_t)(sni_l + 5)); p += 2;
        d16_be(ch + p, (uint16_t)(sni_l + 3)); p += 2;
        ch[p++] = 0;
        d16_be(ch + p, (uint16_t)sni_l); p += 2;
        dcpy(ch + p, sni_host, sni_l); p += sni_l;
    }
    d16_be(ch + p, 0x000Au); p += 2; d16_be(ch + p, 4); p += 2; d16_be(ch + p, 2); p += 2; d16_be(ch + p, 0x001Du); p += 2;
    d16_be(ch + p, 0x000Du); p += 2; d16_be(ch + p, 8); p += 2; d16_be(ch + p, 6); p += 2;
    d16_be(ch + p, 0x0403u); p += 2; d16_be(ch + p, 0x0804u); p += 2; d16_be(ch + p, 0x0401u); p += 2;
    d16_be(ch + p, 0x002Bu); p += 2; d16_be(ch + p, 3); p += 2; ch[p++] = 2; d16_be(ch + p, 0x0304u); p += 2;
    d16_be(ch + p, 0x0033u); p += 2; d16_be(ch + p, 38); p += 2; d16_be(ch + p, 36); p += 2;
    d16_be(ch + p, 0x001Du); p += 2; d16_be(ch + p, 32); p += 2; dcpy(ch + p, xpub, 32); p += 32;

    d16_be(ch + ext_len_pos, (uint16_t)(p - ext_len_pos - 2));
    ch[0] = 1;
    d24_be(ch + 1, (uint32_t)(p - 4));

    Sha256Ctx tr;
    sha256_init(&tr);
    sha256_update(&tr, ch, p);

    uint8_t rhdr[5] = { 22, 0x03, 0x01, (uint8_t)(p >> 8), (uint8_t)(p & 0xFFu) };
    if (raw_wr(t, rhdr, 5) < 0 || raw_wr(t, ch, p) < 0) return -1;

    uint8_t rtype = 0;
    int rl = tls_read_record(t, &rtype, g_tls_rec, sizeof(g_tls_rec));
    if (rl < 44 || rtype != 22 || g_tls_rec[0] != 2) return -2;
    uint32_t sh_len = l24_be(g_tls_rec + 1);
    if (sh_len + 4 > (uint32_t)rl) return -3;
    sha256_update(&tr, g_tls_rec, sh_len + 4);

    size_t sp = 4 + 2 + 32;
    if (sp >= sh_len + 4) return -4;
    uint8_t sid_l = g_tls_rec[sp++];
    sp += sid_l;
    if (sp + 5 > sh_len + 4) return -5;
    uint16_t cs = l16_be(g_tls_rec + sp); sp += 3;
    if (cs != 0x1303u) return -6;
    uint16_t exts_len = l16_be(g_tls_rec + sp); sp += 2;
    size_t exts_end = sp + exts_len;
    if (exts_end > sh_len + 4) return -7;

    uint8_t srv_pub[32];
    int got_ks = 0;
    while (sp + 4 <= exts_end) {
        uint16_t et = l16_be(g_tls_rec + sp);
        uint16_t el = l16_be(g_tls_rec + sp + 2);
        sp += 4;
        if (sp + el > exts_end) break;
        if (et == 0x0033u && el >= 36 && l16_be(g_tls_rec + sp) == 0x001Du && l16_be(g_tls_rec + sp + 2) == 32) {
            dcpy(srv_pub, g_tls_rec + sp + 4, 32);
            got_ks = 1;
        }
        sp += el;
    }
    if (!got_ks) return -8;

    uint8_t empty_h[32], z32[32], early_sec[32], derived[32], shared[32], hs_sec[32];
    uint8_t ch_sh_h[32], c_hs_tr[32], s_hs_tr[32];
    dzmem(z32, 32);
    Sha256Ctx eh; sha256_init(&eh); sha256_final(&eh, empty_h);
    sha256_final(&tr, ch_sh_h);

    hkdf_extract_sha256(early_sec, NULL, 0, z32, 32);
    derive_secret(derived, early_sec, "derived", empty_h);
    wg_x25519(shared, xpriv, srv_pub);
    hkdf_extract_sha256(hs_sec, derived, 32, shared, 32);
    derive_secret(c_hs_tr, hs_sec, "c hs traffic", ch_sh_h);
    derive_secret(s_hs_tr, hs_sec, "s hs traffic", ch_sh_h);

    hkdf_expand_label(t->c_key, 32, c_hs_tr, "key", NULL, 0);
    hkdf_expand_label(t->c_iv,  12, c_hs_tr, "iv",  NULL, 0);
    hkdf_expand_label(t->s_key, 32, s_hs_tr, "key", NULL, 0);
    hkdf_expand_label(t->s_iv,  12, s_hs_tr, "iv",  NULL, 0);
    t->c_seq = 0; t->s_seq = 0; t->encrypted = 1;

    size_t hlen = 0;
    int got_sfin = 0;
    for (int iter = 0; iter < 32 && !got_sfin; iter++) {
        rl = tls_read_record(t, &rtype, g_tls_rec, sizeof(g_tls_rec));
        if (rl < 0) return -9;
        if (rtype == 21) return -10;
        if (rtype != 22) continue;
        if (hlen + (size_t)rl > sizeof(g_tls_hbuf)) return -11;
        dcpy(g_tls_hbuf + hlen, g_tls_rec, (size_t)rl);
        hlen += (size_t)rl;
        size_t off = 0;
        while (off + 4 <= hlen) {
            uint8_t mtype = g_tls_hbuf[off];
            uint32_t mlen = l24_be(g_tls_hbuf + off + 1);
            if (off + 4 + mlen > hlen) break;
            sha256_update(&tr, g_tls_hbuf + off, 4 + mlen);
            if (mtype == 20) got_sfin = 1;
            off += 4 + mlen;
        }
        if (off > 0) {
            size_t rem = hlen - off;
            for (size_t i = 0; i < rem; i++) g_tls_hbuf[i] = g_tls_hbuf[off + i];
            hlen = rem;
        }
    }
    if (!got_sfin) return -12;

    uint8_t sf_hash[32], c_fin_k[32], c_fin_mac[32];
    sha256_final(&tr, sf_hash);
    hkdf_expand_label(c_fin_k, 32, c_hs_tr, "finished", NULL, 0);
    hmac_sha256(c_fin_mac, c_fin_k, 32, sf_hash, 32);

    uint8_t cfin[36];
    cfin[0] = 20; d24_be(cfin + 1, 32); dcpy(cfin + 4, c_fin_mac, 32);
    if (tls_write_record(t, 22, cfin, 36) < 0) return -13;

    uint8_t derived2[32], master_sec[32], c_app_tr[32], s_app_tr[32];
    derive_secret(derived2, hs_sec, "derived", empty_h);
    hkdf_extract_sha256(master_sec, derived2, 32, z32, 32);
    derive_secret(c_app_tr, master_sec, "c ap traffic", sf_hash);
    derive_secret(s_app_tr, master_sec, "s ap traffic", sf_hash);

    hkdf_expand_label(t->c_key, 32, c_app_tr, "key", NULL, 0);
    hkdf_expand_label(t->c_iv,  12, c_app_tr, "iv",  NULL, 0);
    hkdf_expand_label(t->s_key, 32, s_app_tr, "key", NULL, 0);
    hkdf_expand_label(t->s_iv,  12, s_app_tr, "iv",  NULL, 0);
    t->c_seq = 0; t->s_seq = 0;
    return 0;
}

int ts_tls13_write(TsTls13 *t, const uint8_t *data, size_t len) {
    return tls_write_record(t, 23, data, len);
}

int ts_tls13_read_exact(TsTls13 *t, uint8_t *out, size_t len) {
    size_t got = 0;
    while (got < len) {
        if (t->rx_off < t->rx_len) {
            size_t avail = t->rx_len - t->rx_off;
            size_t take = (len - got < avail) ? (len - got) : avail;
            dcpy(out + got, t->rx_buf + t->rx_off, take);
            t->rx_off += take;
            got += take;
            continue;
        }
        uint8_t rtype = 0;
        int rl = tls_read_record(t, &rtype, g_tls_rec, 4096);
        if (rl < 0) return -1;
        if (rtype == 22) continue;
        if (rtype == 21) return -2;
        if (rtype != 23 || rl == 0) continue;
        if ((size_t)rl <= sizeof(t->rx_buf)) {
            dcpy(t->rx_buf, g_tls_rec, (size_t)rl);
            t->rx_off = 0;
            t->rx_len = (size_t)rl;
        } else {
            size_t take = (len - got < (size_t)rl) ? (len - got) : (size_t)rl;
            dcpy(out + got, g_tls_rec, take);
            got += take;
            size_t rem = (size_t)rl - take;
            if (rem > sizeof(t->rx_buf)) rem = sizeof(t->rx_buf);
            dcpy(t->rx_buf, g_tls_rec + take, rem);
            t->rx_off = 0;
            t->rx_len = rem;
        }
    }
    return 0;
}

static size_t dapp(char *dst, size_t cap, size_t pos, const char *s) {
    while (s && *s && pos + 1 < cap) dst[pos++] = *s++;
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

int ts_derp_connect(TsDerpConn *d, ts_read_fn rd, ts_write_fn wr, void *io_ctx,
                    const char *derp_host, const uint8_t node_priv[32], const uint8_t rand88[88]) {
    dzmem(d, sizeof(*d));
    wg_x25519_base(d->node_pub, node_priv);

    if (ts_tls13_handshake(&d->tls, rd, wr, io_ctx, derp_host, rand88) < 0) return -1;

    char req[256];
    size_t pos = 0;
    pos = dapp(req, sizeof(req), pos, "GET /derp HTTP/1.1\r\nHost: ");
    pos = dapp(req, sizeof(req), pos, derp_host);
    pos = dapp(req, sizeof(req), pos, "\r\nUpgrade: DERP\r\nConnection: Upgrade\r\n\r\n");
    if (ts_tls13_write(&d->tls, (const uint8_t *)req, pos) < 0) return -2;

    char hdr[512];
    size_t hl = 0;
    while (hl + 1 < sizeof(hdr)) {
        uint8_t ch = 0;
        if (ts_tls13_read_exact(&d->tls, &ch, 1) < 0) return -3;
        hdr[hl++] = (char)ch;
        hdr[hl] = '\0';
        if (hl >= 4 && hdr[hl-4]=='\r' && hdr[hl-3]=='\n' && hdr[hl-2]=='\r' && hdr[hl-1]=='\n') break;
    }
    if (hl < 12 || hdr[9] != '1' || hdr[10] != '0' || hdr[11] != '1') return -4;

    uint8_t fhdr[5];
    if (ts_tls13_read_exact(&d->tls, fhdr, 5) < 0) return -5;
    uint32_t flen = l32_be(fhdr + 1);
    if (fhdr[0] != 0x01 || flen < 40 || flen > 128) return -6;
    uint8_t skey[128];
    if (ts_tls13_read_exact(&d->tls, skey, flen) < 0) return -7;
    dcpy(d->server_pub, skey + 8, 32);

    static const char CI_JSON[] = "{\"version\":2}";
    size_t jlen = 13;
    const uint8_t *nonce24 = rand88 + 64;
    uint8_t cinfo[5 + 32 + 24 + 16 + 13];
    cinfo[0] = 0x02;
    d32_be(cinfo + 1, (uint32_t)(32 + 24 + 16 + jlen));
    dcpy(cinfo + 5, d->node_pub, 32);
    dcpy(cinfo + 37, nonce24, 24);
    ts_nacl_box(cinfo + 61, (const uint8_t *)CI_JSON, jlen, nonce24, d->server_pub, node_priv);
    if (ts_tls13_write(&d->tls, cinfo, sizeof(cinfo)) < 0) return -8;

    if (ts_tls13_read_exact(&d->tls, fhdr, 5) < 0) return -9;
    flen = l32_be(fhdr + 1);
    if (fhdr[0] != 0x03 || flen > 1024) return -10;
    uint8_t skip[256];
    while (flen > 0) {
        size_t ch = (flen > sizeof(skip)) ? sizeof(skip) : flen;
        if (ts_tls13_read_exact(&d->tls, skip, ch) < 0) return -11;
        flen -= (uint32_t)ch;
    }

    uint8_t pref[6] = { 0x07, 0x00, 0x00, 0x00, 0x01, 0x01 };
    if (ts_tls13_write(&d->tls, pref, 6) < 0) return -12;

    d->ready = 1;
    return 0;
}

int ts_derp_send_packet(TsDerpConn *d, const uint8_t dst_pub[32], const uint8_t *pkt, size_t len) {
    if (!d || !d->ready || len > 1600) return -1;
    uint8_t fhdr[37];
    fhdr[0] = 0x04;
    d32_be(fhdr + 1, (uint32_t)(32 + len));
    dcpy(fhdr + 5, dst_pub, 32);
    if (ts_tls13_write(&d->tls, fhdr, 37) < 0) return -2;
    if (len > 0 && ts_tls13_write(&d->tls, pkt, len) < 0) return -3;
    return 0;
}

int ts_derp_recv_packet(TsDerpConn *d, uint8_t src_pub_out[32], uint8_t *out, size_t out_cap) {
    if (!d || !d->ready) return -1;
    for (int iter = 0; iter < 32; iter++) {
        uint8_t fhdr[5];
        if (ts_tls13_read_exact(&d->tls, fhdr, 5) < 0) return -2;
        uint8_t ft = fhdr[0];
        uint32_t flen = l32_be(fhdr + 1);
        if (ft == 0x05 && flen >= 32) {
            uint8_t spub[32];
            if (ts_tls13_read_exact(&d->tls, spub, 32) < 0) return -3;
            if (src_pub_out) dcpy(src_pub_out, spub, 32);
            uint32_t plen = flen - 32;
            if (plen <= out_cap) {
                if (plen > 0 && ts_tls13_read_exact(&d->tls, out, plen) < 0) return -4;
                return (int)plen;
            }
            uint8_t sk[256];
            while (plen > 0) {
                size_t ch = (plen > sizeof(sk)) ? sizeof(sk) : plen;
                if (ts_tls13_read_exact(&d->tls, sk, ch) < 0) return -4;
                plen -= (uint32_t)ch;
            }
            return 0;
        }
        if (ft == 0x12 && flen == 8) {
            uint8_t ping[8], pong[13];
            if (ts_tls13_read_exact(&d->tls, ping, 8) < 0) return -5;
            pong[0] = 0x13; d32_be(pong + 1, 8); dcpy(pong + 5, ping, 8);
            ts_tls13_write(&d->tls, pong, 13);
            continue;
        }
        uint8_t sk[256];
        while (flen > 0) {
            size_t ch = (flen > sizeof(sk)) ? sizeof(sk) : flen;
            if (ts_tls13_read_exact(&d->tls, sk, ch) < 0) return -6;
            flen -= (uint32_t)ch;
        }
    }
    return -7;
}
