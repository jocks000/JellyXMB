#include "wg_core.h"

static void zmem(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; i++) b[i] = 0;
}

static void cpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
}

static uint32_t ld32_le(const uint8_t *p) {
    return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void st32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint64_t ld64_le(const uint8_t *p) {
    return (uint64_t)ld32_le(p) | ((uint64_t)ld32_le(p + 4) << 32);
}

static void st64_le(uint8_t *p, uint64_t v) {
    st32_le(p, (uint32_t)(v & 0xFFFFFFFFu));
    st32_le(p + 4, (uint32_t)(v >> 32));
}

static void st64_be(uint8_t *p, uint64_t v) {
    for (int i = 7; i >= 0; i--) { p[i] = (uint8_t)(v & 0xFFu); v >>= 8; }
}

static void st32_be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static uint32_t rotl32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

int wg_b64_decode(const char *src, uint8_t *dst, size_t dst_sz) {
    if (!src || !dst) return -1;
    uint32_t acc = 0;
    int bits = 0;
    size_t out = 0;
    for (size_t i = 0; src[i]; i++) {
        char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') break;
        int v = -1;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else return -1;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (out >= dst_sz) return -1;
            dst[out++] = (uint8_t)((acc >> bits) & 0xFFu);
        }
    }
    return (int)out;
}

typedef int64_t gf[16];

static void car25519(gf o) {
    for (int i = 0; i < 16; i++) {
        o[i] += (1LL << 16);
        int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void sel25519(gf p, gf q, int b) {
    int64_t c = ~(int64_t)(b - 1);
    for (int i = 0; i < 16; i++) {
        int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack25519(uint8_t o[32], const gf n) {
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    car25519(t); car25519(t); car25519(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) {
        o[2 * i] = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}

static void unpack25519(gf o, const uint8_t n[32]) {
    for (int i = 0; i < 16; i++) o[i] = (int64_t)n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void gf_add(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void gf_sub(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }

static void gf_mul(gf o, const gf a, const gf b) {
    int64_t t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) {
        for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    }
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    car25519(o);
    car25519(o);
}

static void gf_sqr(gf o, const gf a) { gf_mul(o, a, a); }

static void inv25519(gf o, const gf i) {
    gf c;
    for (int a = 0; a < 16; a++) c[a] = i[a];
    for (int a = 253; a >= 0; a--) {
        gf_sqr(c, c);
        if (a != 2 && a != 4) gf_mul(c, c, i);
    }
    for (int a = 0; a < 16; a++) o[a] = c[a];
}

void wg_x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]) {
    static const gf _121665 = { 0xDB41, 1, 0,0,0,0,0,0,0,0,0,0,0,0,0,0 };
    uint8_t z[32];
    gf x, a, b, c, d, e, f;
    for (int i = 0; i < 32; i++) z[i] = scalar[i];
    z[0] &= 248;
    z[31] = (uint8_t)((z[31] & 127) | 64);
    unpack25519(x, point);
    for (int i = 0; i < 16; i++) {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        sel25519(a, b, r);
        sel25519(c, d, r);
        gf_add(e, a, c);
        gf_sub(a, a, c);
        gf_add(c, b, d);
        gf_sub(b, b, d);
        gf_sqr(d, e);
        gf_sqr(f, a);
        gf_mul(a, c, a);
        gf_mul(c, b, e);
        gf_add(e, a, c);
        gf_sub(a, a, c);
        gf_sqr(b, a);
        gf_sub(c, d, f);
        gf_mul(a, c, _121665);
        gf_add(a, a, d);
        gf_mul(c, c, a);
        gf_mul(a, d, f);
        gf_mul(d, b, x);
        gf_sqr(b, e);
        sel25519(a, b, r);
        sel25519(c, d, r);
    }
    inv25519(c, c);
    gf_mul(a, a, c);
    pack25519(out, a);
}

void wg_x25519_base(uint8_t out[32], const uint8_t scalar[32]) {
    uint8_t base[32];
    zmem(base, 32);
    base[0] = 9;
    wg_x25519(out, scalar, base);
}

typedef struct {
    uint32_t h[8];
    uint32_t t[2];
    uint8_t  buf[64];
    size_t   buflen;
    size_t   outlen;
} Blake2sCtx;

static const uint32_t B2S_IV[8] = {
    0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
    0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u
};

static const uint8_t B2S_SIGMA[10][16] = {
    {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15},
    {14,10,4,8,9,15,13,6,1,12,0,2,11,7,5,3},
    {11,8,12,0,5,2,15,13,10,14,3,6,7,1,9,4},
    {7,9,3,1,13,12,11,14,2,6,5,10,4,0,15,8},
    {9,0,5,7,2,4,10,15,14,1,11,12,6,8,3,13},
    {2,12,6,10,0,11,8,3,4,13,7,5,15,14,1,9},
    {12,5,1,15,14,13,4,10,0,7,6,3,9,2,8,11},
    {13,11,7,14,12,1,3,9,5,0,15,4,8,6,2,10},
    {6,15,14,9,11,3,0,8,12,2,13,7,1,4,10,5},
    {10,2,8,4,7,6,1,5,15,11,9,14,3,12,13,0}
};

static void b2s_compress(Blake2sCtx *S, int last) {
    uint32_t m[16], v[16];
    for (int i = 0; i < 16; i++) m[i] = ld32_le(S->buf + 4 * i);
    for (int i = 0; i < 8; i++) { v[i] = S->h[i]; v[i + 8] = B2S_IV[i]; }
    v[12] ^= S->t[0];
    v[13] ^= S->t[1];
    if (last) v[14] = ~v[14];
    for (int r = 0; r < 10; r++) {
        #define B2G(a,b,c,d,x,y) do { \
            v[a] += v[b] + m[B2S_SIGMA[r][x]]; v[d] = rotr32(v[d] ^ v[a], 16); \
            v[c] += v[d]; v[b] = rotr32(v[b] ^ v[c], 12); \
            v[a] += v[b] + m[B2S_SIGMA[r][y]]; v[d] = rotr32(v[d] ^ v[a], 8); \
            v[c] += v[d]; v[b] = rotr32(v[b] ^ v[c], 7); \
        } while (0)
        B2G(0,4,8,12,0,1); B2G(1,5,9,13,2,3); B2G(2,6,10,14,4,5); B2G(3,7,11,15,6,7);
        B2G(0,5,10,15,8,9); B2G(1,6,11,12,10,11); B2G(2,7,8,13,12,13); B2G(3,4,9,14,14,15);
        #undef B2G
    }
    for (int i = 0; i < 8; i++) S->h[i] ^= v[i] ^ v[i + 8];
}

static void b2s_init(Blake2sCtx *S, size_t outlen, const uint8_t *key, size_t keylen) {
    zmem(S, sizeof(*S));
    S->outlen = outlen;
    for (int i = 0; i < 8; i++) S->h[i] = B2S_IV[i];
    S->h[0] ^= 0x01010000u ^ ((uint32_t)keylen << 8) ^ (uint32_t)outlen;
    if (keylen > 0) {
        cpy(S->buf, key, keylen);
        S->buflen = 64;
    }
}

static void b2s_update(Blake2sCtx *S, const uint8_t *in, size_t inlen) {
    for (size_t i = 0; i < inlen; i++) {
        if (S->buflen == 64) {
            S->t[0] += 64;
            if (S->t[0] < 64) S->t[1]++;
            b2s_compress(S, 0);
            S->buflen = 0;
        }
        S->buf[S->buflen++] = in[i];
    }
}

static void b2s_final(Blake2sCtx *S, uint8_t *out) {
    S->t[0] += (uint32_t)S->buflen;
    if (S->t[0] < (uint32_t)S->buflen) S->t[1]++;
    while (S->buflen < 64) S->buf[S->buflen++] = 0;
    b2s_compress(S, 1);
    uint8_t tmp[32];
    for (int i = 0; i < 8; i++) st32_le(tmp + 4 * i, S->h[i]);
    cpy(out, tmp, S->outlen);
}

void wg_blake2s(uint8_t *out, size_t outlen, const uint8_t *key, size_t keylen, const uint8_t *in, size_t inlen) {
    Blake2sCtx S;
    b2s_init(&S, outlen, key, keylen);
    if (in && inlen) b2s_update(&S, in, inlen);
    b2s_final(&S, out);
}

static void wg_hmac(uint8_t out[32], const uint8_t *key, size_t keylen, const uint8_t *in, size_t inlen) {
    uint8_t k[64], ipad[64], opad[64], inner[32];
    zmem(k, 64);
    if (keylen > 64) wg_blake2s(k, 32, NULL, 0, key, keylen);
    else cpy(k, key, keylen);
    for (int i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36u; opad[i] = k[i] ^ 0x5Cu; }
    Blake2sCtx S;
    b2s_init(&S, 32, NULL, 0);
    b2s_update(&S, ipad, 64);
    if (in && inlen) b2s_update(&S, in, inlen);
    b2s_final(&S, inner);
    b2s_init(&S, 32, NULL, 0);
    b2s_update(&S, opad, 64);
    b2s_update(&S, inner, 32);
    b2s_final(&S, out);
}

static void wg_kdf1(uint8_t t1[32], const uint8_t key[32], const uint8_t *in, size_t inlen) {
    uint8_t t0[32], b = 1;
    wg_hmac(t0, key, 32, in, inlen);
    wg_hmac(t1, t0, 32, &b, 1);
}

static void wg_kdf2(uint8_t t1[32], uint8_t t2[32], const uint8_t key[32], const uint8_t *in, size_t inlen) {
    uint8_t t0[32], b[33];
    wg_hmac(t0, key, 32, in, inlen);
    b[0] = 1;
    wg_hmac(t1, t0, 32, b, 1);
    cpy(b, t1, 32); b[32] = 2;
    wg_hmac(t2, t0, 32, b, 33);
}

static void wg_kdf3(uint8_t t1[32], uint8_t t2[32], uint8_t t3[32], const uint8_t key[32], const uint8_t *in, size_t inlen) {
    uint8_t t0[32], b[33];
    wg_hmac(t0, key, 32, in, inlen);
    b[0] = 1;
    wg_hmac(t1, t0, 32, b, 1);
    cpy(b, t1, 32); b[32] = 2;
    wg_hmac(t2, t0, 32, b, 33);
    cpy(b, t2, 32); b[32] = 3;
    wg_hmac(t3, t0, 32, b, 33);
}

void wg_hkdf2(uint8_t t1[32], uint8_t t2[32], const uint8_t key[32], const uint8_t *in, size_t inlen) {
    wg_kdf2(t1, t2, key, in, inlen);
}

static void chacha20_block(uint8_t out[64], const uint8_t key[32], uint32_t counter, const uint8_t nonce12[12]) {
    uint32_t st[16], x[16];
    st[0] = 0x61707865u; st[1] = 0x3320646Eu; st[2] = 0x79622D32u; st[3] = 0x6B206574u;
    for (int i = 0; i < 8; i++) st[4 + i] = ld32_le(key + 4 * i);
    st[12] = counter;
    st[13] = ld32_le(nonce12);
    st[14] = ld32_le(nonce12 + 4);
    st[15] = ld32_le(nonce12 + 8);
    for (int i = 0; i < 16; i++) x[i] = st[i];
    for (int r = 0; r < 10; r++) {
        #define QR(a,b,c,d) do { \
            x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a], 16); \
            x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c], 12); \
            x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a], 8); \
            x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c], 7); \
        } while (0)
        QR(0,4,8,12); QR(1,5,9,13); QR(2,6,10,14); QR(3,7,11,15);
        QR(0,5,10,15); QR(1,6,11,12); QR(2,7,8,13); QR(3,4,9,14);
        #undef QR
    }
    for (int i = 0; i < 16; i++) st32_le(out + 4 * i, x[i] + st[i]);
}

static void chacha20_xor(uint8_t *out, const uint8_t *in, size_t len, const uint8_t key[32], uint32_t counter, const uint8_t nonce12[12]) {
    uint8_t blk[64];
    size_t off = 0;
    while (off < len) {
        chacha20_block(blk, key, counter++, nonce12);
        size_t chunk = (len - off < 64) ? (len - off) : 64;
        for (size_t i = 0; i < chunk; i++) out[off + i] = in[off + i] ^ blk[i];
        off += chunk;
    }
}

typedef struct {
    uint32_t r[5], h[5], pad[4];
    uint8_t  buf[16];
    size_t   leftover;
} Poly1305Ctx;

static void poly_init(Poly1305Ctx *st, const uint8_t key[32]) {
    st->r[0] = (ld32_le(key + 0)) & 0x03ffffffu;
    st->r[1] = (ld32_le(key + 3) >> 2) & 0x03ffff03u;
    st->r[2] = (ld32_le(key + 6) >> 4) & 0x03ffc0ffu;
    st->r[3] = (ld32_le(key + 9) >> 6) & 0x03f03fffu;
    st->r[4] = (ld32_le(key + 12) >> 8) & 0x000fffffu;
    for (int i = 0; i < 5; i++) st->h[i] = 0;
    for (int i = 0; i < 4; i++) st->pad[i] = ld32_le(key + 16 + 4 * i);
    st->leftover = 0;
}

static void poly_block(Poly1305Ctx *st, const uint8_t m[16], uint32_t hibit) {
    uint32_t r0 = st->r[0], r1 = st->r[1], r2 = st->r[2], r3 = st->r[3], r4 = st->r[4];
    uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    h0 += (ld32_le(m + 0)) & 0x03ffffffu;
    h1 += (ld32_le(m + 3) >> 2) & 0x03ffffffu;
    h2 += (ld32_le(m + 6) >> 4) & 0x03ffffffu;
    h3 += (ld32_le(m + 9) >> 6) & 0x03ffffffu;
    h4 += (ld32_le(m + 12) >> 8) | hibit;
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
    st->h[0] = h0; st->h[1] = h1; st->h[2] = h2; st->h[3] = h3; st->h[4] = h4;
}

static void poly_update(Poly1305Ctx *st, const uint8_t *m, size_t bytes) {
    if (st->leftover) {
        size_t want = 16 - st->leftover;
        if (want > bytes) want = bytes;
        cpy(st->buf + st->leftover, m, want);
        bytes -= want; m += want; st->leftover += want;
        if (st->leftover < 16) return;
        poly_block(st, st->buf, 1u << 24);
        st->leftover = 0;
    }
    while (bytes >= 16) {
        poly_block(st, m, 1u << 24);
        m += 16; bytes -= 16;
    }
    if (bytes) { cpy(st->buf, m, bytes); st->leftover = bytes; }
}

static void poly_pad16(Poly1305Ctx *st, size_t len) {
    static const uint8_t zeros[16] = {0};
    size_t rem = len & 15u;
    if (rem) poly_update(st, zeros, 16 - rem);
}

static void poly_final(Poly1305Ctx *st, uint8_t mac[16]) {
    if (st->leftover) {
        st->buf[st->leftover++] = 1;
        while (st->leftover < 16) st->buf[st->leftover++] = 0;
        poly_block(st, st->buf, 0);
    }
    uint32_t h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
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
    f = (uint64_t)h0 + st->pad[0]; h0 = (uint32_t)f;
    f = (uint64_t)h1 + st->pad[1] + (f >> 32); h1 = (uint32_t)f;
    f = (uint64_t)h2 + st->pad[2] + (f >> 32); h2 = (uint32_t)f;
    f = (uint64_t)h3 + st->pad[3] + (f >> 32); h3 = (uint32_t)f;
    st32_le(mac + 0, h0); st32_le(mac + 4, h1); st32_le(mac + 8, h2); st32_le(mac + 12, h3);
}

static void poly_mac_aead(uint8_t tag[16], const uint8_t key[32], const uint8_t nonce12[12],
                          const uint8_t *aad, size_t aad_len, const uint8_t *ct, size_t ct_len) {
    uint8_t otk[64], lens[16];
    chacha20_block(otk, key, 0, nonce12);
    Poly1305Ctx p;
    poly_init(&p, otk);
    if (aad && aad_len) { poly_update(&p, aad, aad_len); poly_pad16(&p, aad_len); }
    if (ct && ct_len) { poly_update(&p, ct, ct_len); poly_pad16(&p, ct_len); }
    st64_le(lens, (uint64_t)aad_len);
    st64_le(lens + 8, (uint64_t)ct_len);
    poly_update(&p, lens, 16);
    poly_final(&p, tag);
}

void wg_aead_encrypt_n12(uint8_t *out, const uint8_t *pt, size_t pt_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], const uint8_t n12[12]) {
    if (pt && pt_len) chacha20_xor(out, pt, pt_len, key, 1, n12);
    poly_mac_aead(out + pt_len, key, n12, aad, aad_len, out, pt_len);
}

int wg_aead_decrypt_n12(uint8_t *out, const uint8_t *ct, size_t ct_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], const uint8_t n12[12]) {
    if (ct_len < 16) return -1;
    size_t pt_len = ct_len - 16;
    uint8_t tag[16];
    poly_mac_aead(tag, key, n12, aad, aad_len, ct, pt_len);
    uint8_t diff = 0;
    for (int i = 0; i < 16; i++) diff |= (tag[i] ^ ct[pt_len + i]);
    if (diff != 0) return -1;
    if (out && pt_len) chacha20_xor(out, ct, pt_len, key, 1, n12);
    return (int)pt_len;
}

void wg_aead_encrypt(uint8_t *out, const uint8_t *pt, size_t pt_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], uint64_t nonce) {
    uint8_t n12[12];
    zmem(n12, 4);
    st64_le(n12 + 4, nonce);
    wg_aead_encrypt_n12(out, pt, pt_len, aad, aad_len, key, n12);
}

int wg_aead_decrypt(uint8_t *out, const uint8_t *ct, size_t ct_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], uint64_t nonce) {
    uint8_t n12[12];
    zmem(n12, 4);
    st64_le(n12 + 4, nonce);
    return wg_aead_decrypt_n12(out, ct, ct_len, aad, aad_len, key, n12);
}

static void mix_hash(uint8_t h[32], const uint8_t *data, size_t len) {
    Blake2sCtx S;
    b2s_init(&S, 32, NULL, 0);
    b2s_update(&S, h, 32);
    if (data && len) b2s_update(&S, data, len);
    b2s_final(&S, h);
}

int wg_session_init(WgSession *s, const uint8_t priv[32], const uint8_t peer_pub[32], const uint8_t *psk) {
    zmem(s, sizeof(*s));
    cpy(s->static_priv, priv, 32);
    wg_x25519_base(s->static_pub, s->static_priv);
    cpy(s->peer_pub, peer_pub, 32);
    if (psk) { cpy(s->psk, psk, 32); s->has_psk = 1; }
    return 0;
}

void wg_build_initiation(WgSession *s, uint8_t out148[148], const uint8_t rand32[32], uint32_t local_idx, uint64_t unix_sec, uint32_t nsec) {
    static const char CONSTRUCTION[] = "Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s";
    static const char IDENTIFIER[]   = "WireGuard v1 zx2c4 Jason@zx2c4.com";
    static const char LABEL_MAC1[]   = "mac1----";

    zmem(out148, 148);
    s->local_idx = local_idx;
    s->established = 0;
    cpy(s->ephem_priv, rand32, 32);
    wg_x25519_base(s->ephem_pub, s->ephem_priv);

    wg_blake2s(s->chaining_key, 32, NULL, 0, (const uint8_t *)CONSTRUCTION, 37);
    cpy(s->hash, s->chaining_key, 32);
    mix_hash(s->hash, (const uint8_t *)IDENTIFIER, 34);
    mix_hash(s->hash, s->peer_pub, 32);

    st32_le(out148 + 0, 1u);
    st32_le(out148 + 4, local_idx);
    cpy(out148 + 8, s->ephem_pub, 32);
    wg_kdf1(s->chaining_key, s->chaining_key, s->ephem_pub, 32);
    mix_hash(s->hash, s->ephem_pub, 32);

    uint8_t dh[32], key[32];
    wg_x25519(dh, s->ephem_priv, s->peer_pub);
    wg_kdf2(s->chaining_key, key, s->chaining_key, dh, 32);
    wg_aead_encrypt(out148 + 40, s->static_pub, 32, s->hash, 32, key, 0);
    mix_hash(s->hash, out148 + 40, 48);

    wg_x25519(dh, s->static_priv, s->peer_pub);
    wg_kdf2(s->chaining_key, key, s->chaining_key, dh, 32);
    uint8_t tai[12];
    st64_be(tai, unix_sec + 4611686018427387914ULL);
    st32_be(tai + 8, nsec);
    wg_aead_encrypt(out148 + 88, tai, 12, s->hash, 32, key, 0);
    mix_hash(s->hash, out148 + 88, 28);

    uint8_t mac1_in[40], mac1_key[32];
    cpy(mac1_in, LABEL_MAC1, 8);
    cpy(mac1_in + 8, s->peer_pub, 32);
    wg_blake2s(mac1_key, 32, NULL, 0, mac1_in, 40);
    wg_blake2s(out148 + 116, 16, mac1_key, 32, out148, 116);
}

int wg_consume_response(WgSession *s, const uint8_t in92[92]) {
    if (ld32_le(in92 + 0) != 2u) return -1;
    if (ld32_le(in92 + 8) != s->local_idx) return -1;
    s->remote_idx = ld32_le(in92 + 4);

    const uint8_t *r_eph = in92 + 12;
    uint8_t c[32], h[32], dh[32], tau[32], key[32];
    cpy(c, s->chaining_key, 32);
    cpy(h, s->hash, 32);

    wg_kdf1(c, c, r_eph, 32);
    mix_hash(h, r_eph, 32);

    wg_x25519(dh, s->ephem_priv, r_eph);
    wg_kdf1(c, c, dh, 32);

    wg_x25519(dh, s->static_priv, r_eph);
    wg_kdf1(c, c, dh, 32);

    wg_kdf3(c, tau, key, c, s->psk, 32);
    mix_hash(h, tau, 32);

    if (wg_aead_decrypt(NULL, in92 + 44, 16, h, 32, key, 0) < 0) return -1;
    mix_hash(h, in92 + 44, 16);

    wg_kdf2(s->send_key, s->recv_key, c, NULL, 0);
    s->send_nonce = 0;
    s->recv_nonce = 0;
    s->established = 1;
    return 0;
}

int wg_encrypt_transport(WgSession *s, uint8_t *out, size_t out_cap, const uint8_t *ip_pkt, size_t ip_len) {
    if (!s->established) return -1;
    size_t padded = (ip_len + 15u) & ~15u;
    if (16 + padded + 16 > out_cap) return -1;
    uint8_t pt[1536];
    if (padded > sizeof(pt)) return -1;
    if (ip_len > 0) cpy(pt, ip_pkt, ip_len);
    if (padded > ip_len) zmem(pt + ip_len, padded - ip_len);
    uint64_t n = s->send_nonce++;
    st32_le(out + 0, 4u);
    st32_le(out + 4, s->remote_idx);
    st64_le(out + 8, n);
    wg_aead_encrypt(out + 16, pt, padded, NULL, 0, s->send_key, n);
    return (int)(16 + padded + 16);
}

int wg_decrypt_transport(WgSession *s, uint8_t *out, size_t out_cap, const uint8_t *pkt, size_t pkt_len) {
    if (!s->established || pkt_len < 32) return -1;
    if (ld32_le(pkt + 0) != 4u) return -1;
    if (ld32_le(pkt + 4) != s->local_idx) return -1;
    uint64_t n = ld64_le(pkt + 8);
    size_t ct_len = pkt_len - 16;
    if (ct_len - 16 > out_cap) return -1;
    int pt_len = wg_aead_decrypt(out, pkt + 16, ct_len, NULL, 0, s->recv_key, n);
    if (pt_len < 0) return -1;
    if (n >= s->recv_nonce) s->recv_nonce = n + 1;
    return pt_len;
}

uint16_t wg_ip_checksum(const uint8_t *data, size_t len) {
    uint32_t sum = 0;
    size_t i = 0;
    while (i + 1 < len) {
        sum += ((uint32_t)data[i] << 8) | data[i + 1];
        i += 2;
    }
    if (i < len) sum += (uint32_t)data[i] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

uint16_t wg_tcp_checksum(uint32_t src_ip_be, uint32_t dst_ip_be, const uint8_t *tcp, size_t tcp_len) {
    uint8_t pseudo[12];
    pseudo[0] = (uint8_t)(src_ip_be & 0xFFu);
    pseudo[1] = (uint8_t)((src_ip_be >> 8) & 0xFFu);
    pseudo[2] = (uint8_t)((src_ip_be >> 16) & 0xFFu);
    pseudo[3] = (uint8_t)((src_ip_be >> 24) & 0xFFu);
    pseudo[4] = (uint8_t)(dst_ip_be & 0xFFu);
    pseudo[5] = (uint8_t)((dst_ip_be >> 8) & 0xFFu);
    pseudo[6] = (uint8_t)((dst_ip_be >> 16) & 0xFFu);
    pseudo[7] = (uint8_t)((dst_ip_be >> 24) & 0xFFu);
    pseudo[8] = 0;
    pseudo[9] = 6;
    pseudo[10] = (uint8_t)((tcp_len >> 8) & 0xFFu);
    pseudo[11] = (uint8_t)(tcp_len & 0xFFu);
    uint32_t sum = 0;
    for (int i = 0; i < 12; i += 2) sum += ((uint32_t)pseudo[i] << 8) | pseudo[i + 1];
    size_t i = 0;
    while (i + 1 < tcp_len) { sum += ((uint32_t)tcp[i] << 8) | tcp[i + 1]; i += 2; }
    if (i < tcp_len) sum += (uint32_t)tcp[i] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

size_t wg_build_ipv4_tcp(uint8_t *out, uint32_t src_ip_be, uint32_t dst_ip_be,
                         uint16_t src_port, uint16_t dst_port,
                         uint32_t seq, uint32_t ack, uint8_t flags, uint16_t win,
                         const uint8_t *payload, size_t payload_len, uint16_t ip_id) {
    size_t tcp_len = 20 + payload_len;
    size_t tot_len = 20 + tcp_len;
    zmem(out, 40);
    out[0] = 0x45;
    out[2] = (uint8_t)((tot_len >> 8) & 0xFFu);
    out[3] = (uint8_t)(tot_len & 0xFFu);
    out[4] = (uint8_t)((ip_id >> 8) & 0xFFu);
    out[5] = (uint8_t)(ip_id & 0xFFu);
    out[6] = 0x40;
    out[8] = 64;
    out[9] = 6;
    out[12] = (uint8_t)(src_ip_be & 0xFFu);
    out[13] = (uint8_t)((src_ip_be >> 8) & 0xFFu);
    out[14] = (uint8_t)((src_ip_be >> 16) & 0xFFu);
    out[15] = (uint8_t)((src_ip_be >> 24) & 0xFFu);
    out[16] = (uint8_t)(dst_ip_be & 0xFFu);
    out[17] = (uint8_t)((dst_ip_be >> 8) & 0xFFu);
    out[18] = (uint8_t)((dst_ip_be >> 16) & 0xFFu);
    out[19] = (uint8_t)((dst_ip_be >> 24) & 0xFFu);
    uint16_t ip_cs = wg_ip_checksum(out, 20);
    out[10] = (uint8_t)((ip_cs >> 8) & 0xFFu);
    out[11] = (uint8_t)(ip_cs & 0xFFu);

    uint8_t *tcp = out + 20;
    tcp[0] = (uint8_t)((src_port >> 8) & 0xFFu);
    tcp[1] = (uint8_t)(src_port & 0xFFu);
    tcp[2] = (uint8_t)((dst_port >> 8) & 0xFFu);
    tcp[3] = (uint8_t)(dst_port & 0xFFu);
    st32_be(tcp + 4, seq);
    st32_be(tcp + 8, ack);
    tcp[12] = 0x50;
    tcp[13] = flags;
    tcp[14] = (uint8_t)((win >> 8) & 0xFFu);
    tcp[15] = (uint8_t)(win & 0xFFu);
    if (payload && payload_len) cpy(tcp + 20, payload, payload_len);
    uint16_t tcs = wg_tcp_checksum(src_ip_be, dst_ip_be, tcp, tcp_len);
    tcp[16] = (uint8_t)((tcs >> 8) & 0xFFu);
    tcp[17] = (uint8_t)(tcs & 0xFFu);
    return tot_len;
}
