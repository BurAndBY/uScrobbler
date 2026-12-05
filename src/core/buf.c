#include "buf.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void buf_init(Buf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_free(Buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

int buf_reserve(Buf *b, size_t need) {
    size_t cap;
    char *p;

    if (need <= b->cap) {
        return 0;
    }
    cap = b->cap ? b->cap : 256;
    while (cap < need) {
        cap *= 2;
    }
    p = (char *)realloc(b->data, cap);
    if (!p) {
        return -1;
    }
    b->data = p;
    b->cap = cap;
    return 0;
}

int buf_add(Buf *b, const void *data, size_t len) {
    if (buf_reserve(b, b->len + len + 1) != 0) {
        return -1;
    }
    if (len > 0) {
        memcpy(b->data + b->len, data, len);
    }
    b->len += len;
    b->data[b->len] = 0;
    return 0;
}

int buf_adds(Buf *b, const char *s) {
    return buf_add(b, s, strlen(s));
}

int buf_addf(Buf *b, const char *fmt, ...) {
    va_list ap;
    va_list cp;
    int n;

    va_start(ap, fmt);
    va_copy(cp, ap);
    n = vsnprintf(NULL, 0, fmt, cp);
    va_end(cp);
    if (n < 0) {
        va_end(ap);
        return -1;
    }
    if (buf_reserve(b, b->len + (size_t)n + 1) != 0) {
        va_end(ap);
        return -1;
    }
    vsnprintf(b->data + b->len, b->cap - b->len, fmt, ap);
    va_end(ap);
    b->len += (size_t)n;
    return 0;
}

char *url_encode(const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    size_t n;
    size_t i;
    size_t j = 0;
    char *out;

    if (!s) {
        s = "";
    }
    n = strlen(s);
    out = (char *)malloc(n * 3 + 1);
    if (!out) {
        return NULL;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out[j++] = (char)c;
        } else {
            out[j++] = '%';
            out[j++] = hex[c >> 4];
            out[j++] = hex[c & 15];
        }
    }
    out[j] = 0;
    return out;
}
