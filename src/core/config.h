#ifndef SCROBBLER_CORE_CONFIG_H
#define SCROBBLER_CORE_CONFIG_H

#include <stddef.h>

#define SCROBBLER_DEFAULT_CA "/data/quasar/scrobbler/cacert.pem"

typedef struct {
    char path[512];
    char *raw_json;
    int dry_run;
    int poll_ms;
    char ca_path[512];
} Config;

int config_load(Config *cfg, const char *path);
void config_free(Config *cfg);

int config_get_string(const Config *cfg, const char *json_key, const char *env_key,
                      const char *def, char *out, size_t cap);
int config_get_int(const Config *cfg, const char *json_key, const char *env_key, int def);
int config_get_bool(const Config *cfg, const char *json_key, const char *env_key, int def);

/* Updates or inserts a string key in the config JSON and writes atomically */
int config_set_and_save_string(Config *cfg, const char *key, const char *value);
int config_set_and_save_bool(Config *cfg, const char *key, int value);

#endif /* SCROBBLER_CORE_CONFIG_H */
