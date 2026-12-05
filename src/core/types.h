#ifndef SCROBBLER_CORE_TYPES_H
#define SCROBBLER_CORE_TYPES_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define SCROBBLER_RESPONSE_LIMIT (4 * 1024 * 1024)
#define SCROBBLER_VERSION "2.0.0"
#define SCROBBLER_USER_AGENT "scrobbler/" SCROBBLER_VERSION

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buf;

typedef struct {
    char id[128];
    char title[512];
    char artist[512];
    char album[512];
    char service[64];
    int duration; /* seconds, 0 if unknown */
} Track;

#endif /* SCROBBLER_CORE_TYPES_H */
