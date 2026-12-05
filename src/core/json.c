#include "json.h"
#include "buf.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *json_value(const char *json, const char *key) {
    char pat[128];
    const char *p;

    if (!json || !key) {
        return NULL;
    }
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = json;
    while ((p = strstr(p, pat)) != NULL) {
        p += strlen(pat);
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == ':') {
            p++;
            while (*p && isspace((unsigned char)*p)) {
                p++;
            }
            return p;
        }
    }
    return NULL;
}

static int hex_digit(int c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int json_hex4(const char *p) {
    int a = hex_digit((unsigned char)p[0]);
    int b = hex_digit((unsigned char)p[1]);
    int c = hex_digit((unsigned char)p[2]);
    int d = hex_digit((unsigned char)p[3]);

    if (a < 0 || b < 0 || c < 0 || d < 0) {
        return -1;
    }
    return (a << 12) | (b << 8) | (c << 4) | d;
}

static int add_utf8(char *out, size_t cap, size_t *used, unsigned cp) {
    unsigned char tmp[4];
    size_t n;

    if (cp == 0) {
        return 0;
    }
    if (cp < 0x80) {
        tmp[0] = (unsigned char)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (unsigned char)(0xC0 | (cp >> 6));
        tmp[1] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        tmp[0] = (unsigned char)(0xE0 | (cp >> 12));
        tmp[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (unsigned char)(0xF0 | (cp >> 18));
        tmp[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (*used + n >= cap) {
        return -1;
    }
    memcpy(out + *used, tmp, n);
    *used += n;
    return 0;
}

int json_string_at(const char *v, char *out, size_t cap) {
    size_t used = 0;

    if (!v || !out || cap == 0 || *v != '"') {
        return 0;
    }
    v++;
    while (*v && *v != '"') {
        unsigned char c = (unsigned char)*v++;

        if (c == '\\') {
            c = (unsigned char)*v++;
            if (c == 'u') {
                int cp = json_hex4(v);
                if (cp < 0) {
                    return 0;
                }
                v += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF && v[0] == '\\' && v[1] == 'u') {
                    int lo = json_hex4(v + 2);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        v += 6;
                    }
                }
                if (add_utf8(out, cap, &used, (unsigned)cp) != 0) {
                    break;
                }
                continue;
            }
            if (c == 'n') {
                c = '\n';
            } else if (c == 'r') {
                c = '\r';
            } else if (c == 't') {
                c = '\t';
            } else if (c == 'b') {
                c = '\b';
            } else if (c == 'f') {
                c = '\f';
            }
        }
        if (used + 1 < cap) {
            out[used++] = (char)c;
        } else {
            break;
        }
    }
    out[used] = 0;
    return 1;
}

int json_string_key(const char *json, const char *key, char *out, size_t cap) {
    return json_string_at(json_value(json, key), out, cap);
}

const char *json_array_end(const char *array) {
    int depth = 0;
    int in_string = 0;

    if (!array || *array != '[') {
        return NULL;
    }
    for (; *array; array++) {
        unsigned char c = (unsigned char)*array;
        if (in_string) {
            if (c == '\\' && array[1]) {
                array++;
            } else if (c == '"') {
                in_string = 0;
            }
        } else if (c == '"') {
            in_string = 1;
        } else if (c == '[') {
            depth++;
        } else if (c == ']') {
            depth--;
            if (depth == 0) {
                return array + 1;
            }
        }
    }
    return NULL;
}

int json_names_join(const char *array, char *out, size_t cap) {
    const char *end = json_array_end(array);
    const char *p = array;
    size_t used = 0;
    int count = 0;

    if (!end || !out || cap == 0) {
        if (out && cap) {
            out[0] = 0;
        }
        return 0;
    }
    while (p < end) {
        const char *v = json_value(p, "name");
        char name[256];
        size_t len;

        if (!v || v >= end) {
            break;
        }
        if (json_string_at(v, name, sizeof(name)) && name[0]) {
            len = strlen(name);
            if (count) {
                if (used + 2 >= cap) {
                    break;
                }
                memcpy(out + used, ", ", 2);
                used += 2;
            }
            if (used + len >= cap) {
                len = cap - used - 1;
            }
            memcpy(out + used, name, len);
            used += len;
            out[used] = 0;
            count++;
        }
        p = v + 1;
    }
    out[used] = 0;
    return count;
}

long json_int_key(const char *json, const char *key, long def) {
    const char *v = json_value(json, key);
    char *end = NULL;
    long n;

    if (!v) {
        return def;
    }
    n = strtol(v, &end, 10);
    if (end == v) {
        return def;
    }
    return n;
}

int json_bool_key(const char *json, const char *key, int def) {
    const char *v = json_value(json, key);

    if (!v) {
        return def;
    }
    if (strncmp(v, "true", 4) == 0) {
        return 1;
    }
    if (strncmp(v, "false", 5) == 0) {
        return 0;
    }
    return def;
}

int json_escape(Buf *out, const char *s) {
    const unsigned char *p = (const unsigned char *)(s ? s : "");

    if (buf_add(out, "\"", 1) != 0) {
        return -1;
    }
    while (*p) {
        if (*p == '"' || *p == '\\') {
            if (buf_add(out, "\\", 1) != 0 || buf_add(out, p, 1) != 0) {
                return -1;
            }
        } else if (*p == '\n') {
            if (buf_add(out, "\\n", 2) != 0) {
                return -1;
            }
        } else if (*p == '\r') {
            if (buf_add(out, "\\r", 2) != 0) {
                return -1;
            }
        } else if (*p == '\t') {
            if (buf_add(out, "\\t", 2) != 0) {
                return -1;
            }
        } else if (*p < 0x20) {
            if (buf_addf(out, "\\u%04x", *p) != 0) {
                return -1;
            }
        } else {
            if (buf_add(out, p, 1) != 0) {
                return -1;
            }
        }
        p++;
    }
    return buf_add(out, "\"", 1);
}
