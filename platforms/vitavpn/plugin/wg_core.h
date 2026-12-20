#ifndef VITAVPN_WG_CORE_H
#define VITAVPN_WG_CORE_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t  static_priv[32];
    uint8_t  static_pub[32];
    uint8_t  peer_pub[32];
    uint8_t  psk[32];
    int      has_psk;
    uint8_t  ephem_priv[32];
    uint8_t  ephem_pub[32];
    uint8_t  chaining_key[32];
    uint8_t  hash[32];
    uint32_t local_idx;
    uint32_t remote_idx;
    uint8_t  send_key[32];
    uint8_t  recv_key[32];
    uint64_t send_nonce;
    uint64_t recv_nonce;
    int      established;
} WgSession;

int  wg_b64_decode(const char *src, uint8_t *dst, size_t dst_sz);
void wg_x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]);
void wg_x25519_base(uint8_t out[32], const uint8_t scalar[32]);
void wg_blake2s(uint8_t *out, size_t outlen, const uint8_t *key, size_t keylen, const uint8_t *in, size_t inlen);
void wg_hkdf2(uint8_t t1[32], uint8_t t2[32], const uint8_t key[32], const uint8_t *in, size_t inlen);
void wg_aead_encrypt_n12(uint8_t *out, const uint8_t *pt, size_t pt_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], const uint8_t n12[12]);
int  wg_aead_decrypt_n12(uint8_t *out, const uint8_t *ct, size_t ct_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], const uint8_t n12[12]);
void wg_aead_encrypt(uint8_t *out, const uint8_t *pt, size_t pt_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], uint64_t nonce);
int  wg_aead_decrypt(uint8_t *out, const uint8_t *ct, size_t ct_len, const uint8_t *aad, size_t aad_len, const uint8_t key[32], uint64_t nonce);

int  wg_session_init(WgSession *s, const uint8_t priv[32], const uint8_t peer_pub[32], const uint8_t *psk);
void wg_build_initiation(WgSession *s, uint8_t out148[148], const uint8_t rand32[32], uint32_t local_idx, uint64_t unix_sec, uint32_t nsec);
int  wg_consume_response(WgSession *s, const uint8_t in92[92]);
int  wg_encrypt_transport(WgSession *s, uint8_t *out, size_t out_cap, const uint8_t *ip_pkt, size_t ip_len);
int  wg_decrypt_transport(WgSession *s, uint8_t *out, size_t out_cap, const uint8_t *pkt, size_t pkt_len);

uint16_t wg_ip_checksum(const uint8_t *data, size_t len);
uint16_t wg_tcp_checksum(uint32_t src_ip_be, uint32_t dst_ip_be, const uint8_t *tcp, size_t tcp_len);
size_t   wg_build_ipv4_tcp(uint8_t *out, uint32_t src_ip_be, uint32_t dst_ip_be,
                           uint16_t src_port, uint16_t dst_port,
                           uint32_t seq, uint32_t ack, uint8_t flags, uint16_t win,
                           const uint8_t *payload, size_t payload_len, uint16_t ip_id);

#endif
