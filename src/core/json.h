#ifndef SCROBBLER_CORE_JSON_H
#define SCROBBLER_CORE_JSON_H

#include "types.h"

const char *json_value(const char *json, const char *key);
int json_string_at(const char *v, char *out, size_t cap);
int json_string_key(const char *json, const char *key, char *out, size_t cap);
const char *json_array_end(const char *array);
int json_names_join(const char *array, char *out, size_t cap);
long json_int_key(const char *json, const char *key, long def);
int json_bool_key(const char *json, const char *key, int def);
int json_escape(Buf *out, const char *s);

#endif /* SCROBBLER_CORE_JSON_H */
