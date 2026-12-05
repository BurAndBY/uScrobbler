#include "config.h"
#include "buf.h"
#include "json.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_env_bool(const char *name, int def) {
    const char *v;

    if (!name || !*name) {
        return def;
    }
    v = getenv(name);
    if (!v || !*v) {
        return def;
    }
    if (!strcmp(v, "1") || !platform_strcasecmp(v, "true") || !platform_strcasecmp(v, "yes")) {
        return 1;
    }
    if (!strcmp(v, "0") || !platform_strcasecmp(v, "false") || !platform_strcasecmp(v, "no")) {
        return 0;
    }
    return def;
}

int config_load(Config *cfg, const char *path) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->path, sizeof(cfg->path), "%s", path ? path : "config.json");
    cfg->raw_json = platform_read_file(cfg->path, 1024 * 1024);
    if (cfg->raw_json) {
        unsigned char *p = (unsigned char *)cfg->raw_json;
        if (p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
            memmove(cfg->raw_json, cfg->raw_json + 3, strlen(cfg->raw_json + 3) + 1);
        }
    }

    cfg->poll_ms = config_get_int(cfg, "poll_ms", "SCROBBLER_POLL_MS", 500);
    if (cfg->poll_ms < 100) {
        cfg->poll_ms = 100;
    }
    cfg->dry_run = config_get_bool(cfg, "dry_run", "SCROBBLER_DRY_RUN", 0);
    config_get_string(cfg, "ca_path", "SCROBBLER_CA_PATH", SCROBBLER_DEFAULT_CA,
                      cfg->ca_path, sizeof(cfg->ca_path));
    return 0;
}

void config_free(Config *cfg) {
    free(cfg->raw_json);
    cfg->raw_json = NULL;
}

int config_get_string(const Config *cfg, const char *json_key, const char *env_key,
                      const char *def, char *out, size_t cap) {
    const char *env;

    if (!out || cap == 0) {
        return 0;
    }
    out[0] = 0;
    if (def) {
        snprintf(out, cap, "%s", def);
    }
    if (cfg && cfg->raw_json && json_key && *json_key) {
        json_string_key(cfg->raw_json, json_key, out, cap);
    }
    if (env_key && *env_key) {
        env = getenv(env_key);
        if (env && *env) {
            snprintf(out, cap, "%s", env);
        }
    }
    return out[0] != 0;
}

int config_get_int(const Config *cfg, const char *json_key, const char *env_key, int def) {
    int val = def;
    const char *env;

    if (cfg && cfg->raw_json && json_key && *json_key) {
        val = (int)json_int_key(cfg->raw_json, json_key, val);
    }
    if (env_key && *env_key) {
        env = getenv(env_key);
        if (env && *env) {
            val = (int)strtol(env, NULL, 10);
        }
    }
    return val;
}

int config_get_bool(const Config *cfg, const char *json_key, const char *env_key, int def) {
    int val = def;

    if (cfg && cfg->raw_json && json_key && *json_key) {
        val = json_bool_key(cfg->raw_json, json_key, val);
    }
    val = parse_env_bool(env_key, val);
    return val;
}

static int save_raw_json(Config *cfg, const char *new_json, size_t len) {
    char tmp_path[528];
    FILE *f;
    char *copy;

    if (snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", cfg->path) >= (int)sizeof(tmp_path)) {
        return -1;
    }
    f = fopen(tmp_path, "wb");
    if (!f) {
        return -1;
    }
    if (fwrite(new_json, 1, len, f) != len) {
        fclose(f);
        platform_unlink(tmp_path);
        return -1;
    }
    fclose(f);
    platform_chmod_600(tmp_path);
    platform_unlink(cfg->path);
    if (rename(tmp_path, cfg->path) != 0) {
        platform_unlink(tmp_path);
        return -1;
    }
    platform_chmod_600(cfg->path);

    copy = (char *)malloc(len + 1);
    if (copy) {
        memcpy(copy, new_json, len);
        copy[len] = 0;
        free(cfg->raw_json);
        cfg->raw_json = copy;
    }
    return 0;
}

static int config_set_raw_value(Config *cfg, const char *key, const char *raw_val) {
    const char *base = (cfg->raw_json && cfg->raw_json[0]) ? cfg->raw_json : "{\n}\n";
    const char *v = json_value(base, key);
    Buf out;

    buf_init(&out);
    if (v) {
        const char *end = v;
        if (*end == '"') {
            end++;
            while (*end && *end != '"') {
                if (*end == '\\' && end[1]) {
                    end += 2;
                } else {
                    end++;
                }
            }
            if (*end == '"') {
                end++;
            }
        } else {
            while (*end && *end != ',' && *end != '}' && *end != '\r' && *end != '\n') {
                end++;
            }
        }
        if (buf_add(&out, base, (size_t)(v - base)) != 0 ||
            buf_adds(&out, raw_val) != 0 ||
            buf_adds(&out, end) != 0) {
            buf_free(&out);
            return -1;
        }
    } else {
        const char *brace = strrchr(base, '}');
        if (!brace) {
            if (buf_adds(&out, "{\n  ") != 0 ||
                json_escape(&out, key) != 0 ||
                buf_adds(&out, ": ") != 0 ||
                buf_adds(&out, raw_val) != 0 ||
                buf_adds(&out, "\n}\n") != 0) {
                buf_free(&out);
                return -1;
            }
        } else {
            const char *p = brace;
            int has_fields = 0;
            while (p > base) {
                p--;
                if (*p == '{') {
                    break;
                }
                if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
                    has_fields = 1;
                    break;
                }
            }
            if (buf_add(&out, base, (size_t)(brace - base)) != 0) {
                buf_free(&out);
                return -1;
            }
            while (out.len > 0 && (out.data[out.len - 1] == ' ' || out.data[out.len - 1] == '\t' ||
                                   out.data[out.len - 1] == '\r' || out.data[out.len - 1] == '\n')) {
                out.len--;
                out.data[out.len] = 0;
            }
            if (has_fields && buf_adds(&out, ",") != 0) {
                buf_free(&out);
                return -1;
            }
            if (buf_adds(&out, "\n  ") != 0 ||
                json_escape(&out, key) != 0 ||
                buf_adds(&out, ": ") != 0 ||
                buf_adds(&out, raw_val) != 0 ||
                buf_adds(&out, "\n}\n") != 0) {
                buf_free(&out);
                return -1;
            }
        }
    }

    if (save_raw_json(cfg, out.data, out.len) != 0) {
        buf_free(&out);
        return -1;
    }
    buf_free(&out);
    return 0;
}

int config_set_and_save_string(Config *cfg, const char *key, const char *value) {
    Buf escaped;
    int rc;

    buf_init(&escaped);
    if (json_escape(&escaped, value ? value : "") != 0) {
        buf_free(&escaped);
        return -1;
    }
    rc = config_set_raw_value(cfg, key, escaped.data);
    buf_free(&escaped);
    return rc;
}

int config_set_and_save_bool(Config *cfg, const char *key, int value) {
    return config_set_raw_value(cfg, key, value ? "true" : "false");
}
