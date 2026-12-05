#ifndef SCROBBLER_CORE_BUF_H
#define SCROBBLER_CORE_BUF_H

#include "types.h"

void buf_init(Buf *b);
void buf_free(Buf *b);
int buf_reserve(Buf *b, size_t need);
int buf_add(Buf *b, const void *data, size_t len);
int buf_adds(Buf *b, const char *s);
int buf_addf(Buf *b, const char *fmt, ...);
char *url_encode(const char *s);

#endif /* SCROBBLER_CORE_BUF_H */
