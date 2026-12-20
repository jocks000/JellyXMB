#ifndef VITAVPN_TS_CORE_H
#define VITAVPN_TS_CORE_H

#include <stdint.h>
#include <stddef.h>

typedef int (*ts_read_fn)(void *ctx, uint8_t *buf, size_t len);
typedef int (*ts_write_fn)(void *ctx, const uint8_t *buf, size_t len);

typedef struct {
    ts_read_fn  rd;
    ts_write_fn wr;
    void       *io_ctx;
    uint16_t    proto_ver;
    uint8_t     ck[32];
    uint8_t     h[32];
    uint8_t     mach_priv[32];
    uint8_t     mach_pub[32];
    uint8_t     ephem_priv[32];
    uint8_t     ephem_pub[32];
    uint8_t     ctrl_pub[32];
    uint8_t     tx_key[32];
    uint8_t     rx_key[32];
    uint64_t    tx_nonce;
    uint64_t    rx_nonce;
    int         established;
    uint8_t     rx_plain[4096];
    size_t      rx_off;
    size_t      rx_len;
    uint32_t    next_stream_id;
} TsNoiseConn;

int  ts_hex_decode(const char *hex, uint8_t *out, size_t out_len);
void ts_hex_encode(char *out, const uint8_t *in, size_t len);
size_t ts_b64_encode(const uint8_t *in, size_t len, char *out);

void ts_noise_init_handshake(TsNoiseConn *c, const uint8_t mach_priv[32], const uint8_t ctrl_pub[32],
                             const uint8_t rand32[32], uint16_t proto_ver, uint8_t out_init101[101]);
int  ts_noise_finish_handshake(TsNoiseConn *c, ts_read_fn rd, ts_write_fn wr, void *io_ctx);
int  ts_noise_write(TsNoiseConn *c, const uint8_t *data, size_t len);
int  ts_noise_read_exact(TsNoiseConn *c, uint8_t *out, size_t len);

int  ts_h2_init(TsNoiseConn *c);
int  ts_h2_post_json(TsNoiseConn *c, const char *authority, const char *path,
                     const char *json_body, char *resp_buf, size_t resp_cap, int *out_http_status);
int  ts_h2_post_map_stream(TsNoiseConn *c, const char *authority, const char *path,
                           const char *json_body, char *resp_buf, size_t resp_cap, int *out_http_status);

void ts_nacl_box(uint8_t *ct, const uint8_t *pt, size_t pt_len, const uint8_t nonce24[24],
                 const uint8_t peer_pub[32], const uint8_t my_priv[32]);

#endif
