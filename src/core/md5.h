#ifndef SCROBBLER_CORE_MD5_H
#define SCROBBLER_CORE_MD5_H

#include <stddef.h>
#include <stdint.h>

void md5_digest(const void *data, size_t len, uint8_t out[16]);
void md5_hex(const void *data, size_t len, char out[33]);

#endif /* SCROBBLER_CORE_MD5_H */
