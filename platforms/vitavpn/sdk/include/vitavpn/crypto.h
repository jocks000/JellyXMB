#ifndef VITAVPN_CRYPTO_H
#define VITAVPN_CRYPTO_H

#include <stdint.h>
#include <stddef.h>

#include "wg_core.h"
#include "ts_core.h"
#include "ts_derp.h"

typedef WgSession    VvpnWgSession;
typedef TsNoiseConn  VvpnTsConn;
typedef TsTls13      VvpnTls13;
typedef TsDerpConn   VvpnDerpConn;

#define vvpn_blake2s              wg_blake2s
#define vvpn_x25519               wg_x25519
#define vvpn_x25519_base          wg_x25519_base
#define vvpn_aead_encrypt         wg_aead_encrypt_n12
#define vvpn_aead_decrypt         wg_aead_decrypt_n12
#define vvpn_hkdf2                wg_hkdf2
#define vvpn_hkdf3                wg_hkdf3
#define vvpn_b64_decode           wg_b64_decode
#define vvpn_b64_encode           ts_b64_encode
#define vvpn_hex_decode           ts_hex_decode
#define vvpn_hex_encode           ts_hex_encode
#define vvpn_nacl_box             ts_nacl_box

#define vvpn_wg_init              wg_session_init
#define vvpn_wg_build_initiation  wg_build_initiation
#define vvpn_wg_consume_response  wg_consume_response
#define vvpn_wg_encrypt           wg_encrypt_transport
#define vvpn_wg_decrypt           wg_decrypt_transport

#define vvpn_ts_init_handshake    ts_noise_init_handshake
#define vvpn_ts_finish_handshake  ts_noise_finish_handshake
#define vvpn_ts_write             ts_noise_write
#define vvpn_ts_read_exact        ts_noise_read_exact
#define vvpn_ts_h2_init           ts_h2_init
#define vvpn_ts_h2_post_json      ts_h2_post_json

#endif
