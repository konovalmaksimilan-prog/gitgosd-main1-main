#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void sha256(const uint8_t* data, size_t len, uint8_t out[32]);
void sha256_hex(const uint8_t* data, size_t len, char out[65]);

#ifdef __cplusplus
}
#endif
