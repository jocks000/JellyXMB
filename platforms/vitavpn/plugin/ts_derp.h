#ifndef VITAVPN_TS_DERP_H
#define VITAVPN_TS_DERP_H

#include <stdint.h>
#include <stddef.h>
#include "ts_core.h"

typedef struct {
    ts_read_fn  rd;
    ts_write_fn wr;
    void       *io_ctx;
    uint8_t     c_key[32];
    uint8_t     c_iv[12];
    uint8_t     s_key[32];
    uint8_t     s_iv[12];
    uint64_t    c_seq;
    uint64_t    s_seq;
    int         encrypted;
    uint8_t     rx_buf[16384];
    size_t      rx_off;
    size_t      rx_len;
} TsTls13;

typedef struct {
    TsTls13 tls;
    uint8_t server_pub[32];
    uint8_t node_pub[32];
    int     ready;
} TsDerpConn;

int  ts_tls13_handshake(TsTls13 *t, ts_read_fn rd, ts_write_fn wr, void *io_ctx,
                        const char *sni_host, const uint8_t rand64[64]);
int  ts_tls13_write(TsTls13 *t, const uint8_t *data, size_t len);
int  ts_tls13_read_exact(TsTls13 *t, uint8_t *out, size_t len);

int  ts_derp_connect(TsDerpConn *d, ts_read_fn rd, ts_write_fn wr, void *io_ctx,
                     const char *derp_host, const uint8_t node_priv[32], const uint8_t rand88[88]);
int  ts_derp_send_packet(TsDerpConn *d, const uint8_t dst_pub[32], const uint8_t *pkt, size_t len);
int  ts_derp_recv_packet(TsDerpConn *d, uint8_t src_pub_out[32], uint8_t *out, size_t out_cap);

#endif
