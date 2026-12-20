#ifndef VITAVPN_NET_H
#define VITAVPN_NET_H

#include <stdint.h>
#include <stddef.h>

typedef int (*vvpn_io_read_fn)(void *ctx, uint8_t *buf, size_t len);
typedef int (*vvpn_io_write_fn)(void *ctx, const uint8_t *buf, size_t len);

typedef struct {
    uint32_t src_ip_be;
    uint32_t dst_ip_be;
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t seq;
    uint32_t ack;
    uint8_t  flags;
    const uint8_t *payload;
    size_t   payload_len;
} VvpnTcpPacket;

typedef struct {
    char privkey_b64[64];
    char pubkey_b64[64];
    char psk_b64[64];
    char address[32];
    char dns[32];
    char endpoint_host[64];
    uint16_t endpoint_port;
} VvpnWgConf;

int    vvpn_ip_parse(const char *str, uint32_t *out_ip_be);
void   vvpn_ip_format(uint32_t ip_be, char *out, size_t out_sz);
int    vvpn_ip_is_lan(uint32_t ip_be);
int    vvpn_ip_is_cgnat(uint32_t ip_be);
int    vvpn_ip_is_loopback(uint32_t ip_be);
int    vvpn_ip_should_bypass(uint32_t ip_be, uint32_t vpn_server_ip_be, int bypass_lan);

size_t vvpn_ipv4_tcp_build(uint8_t *out, uint32_t src_ip_be, uint32_t dst_ip_be,
                           uint16_t src_port, uint16_t dst_port, uint32_t seq, uint32_t ack,
                           uint8_t flags, uint16_t win, const uint8_t *payload, size_t payload_len,
                           uint16_t ip_id);
int    vvpn_ipv4_tcp_parse(const uint8_t *ip_pkt, size_t ip_len, VvpnTcpPacket *out);

int    vvpn_socks5_handshake(vvpn_io_read_fn rd, vvpn_io_write_fn wr, void *ctx,
                             uint32_t dst_ip_be, uint16_t dst_port_be,
                             const char *username, const char *password);
int    vvpn_http_connect_handshake(vvpn_io_read_fn rd, vvpn_io_write_fn wr, void *ctx,
                                   uint32_t dst_ip_be, uint16_t dst_port_be,
                                   const char *username, const char *password);

size_t vvpn_stun_build_request(uint8_t out20[20], const uint8_t txid12[12]);
int    vvpn_stun_parse_response(const uint8_t *resp, size_t resp_len,
                                uint32_t *out_ip_be, uint16_t *out_port);

int    vvpn_wg_conf_parse(const char *conf_text, VvpnWgConf *out);

#endif
