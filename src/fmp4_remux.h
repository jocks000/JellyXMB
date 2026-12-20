#ifndef JELLYXMB_FMP4_REMUX_H
#define JELLYXMB_FMP4_REMUX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool fmp4_remux_to_mp4(const uint8_t *init_data, size_t init_size,
                       const uint8_t *seg_data, size_t seg_size,
                       uint8_t **out_data, size_t *out_size);

#endif
