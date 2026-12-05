#include "../core/buf.h"
#include "../core/config.h"
#include "../core/http.h"
#include "../core/json.h"
#include "../core/log.h"
#include "../core/module.h"
#include "../core/platform.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define YANDEX_DEFAULT_LOG "/data/quasar/daemons_logs/maind.log"
#define YANDEX_ACTIVE_LIMIT 32

typedef struct {
    char key[160];
    char id[128];
    time_t start;
    int chosen;
} YandexActive;

typedef struct {
    char log_path[512];
    char yandex_token[512];
    int poll_ms;
    YandexActive active[YANDEX_ACTIVE_LIMIT];
    int nactive;
    char now[160];
} YandexState;

static int is_uuid_id(const char *id) {
    int i;

    if (!id || strlen(id) != 36) {
        return 0;
    }
    for (i = 0; i < 36; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != '-') {
                return 0;
            }
        } else if (!isxdigit((unsigned char)id[i])) {
            return 0;
        }
    }
    return 1;
}

static int is_music_id(const char *id) {
    const unsigned char *p = (const unsigned char *)id;

    if (!id || !*id) {
        return 0;
    }
    while (*p) {
        if (*p < '0' || *p > '9') {
            return is_uuid_id(id);
        }
        p++;
    }
    return 1;
}

static void event_key(const char *request_id, const char *id, char *out, size_t cap) {
    snprintf(out, cap, "%s", (request_id && request_id[0]) ? request_id : (id ? id : ""));
}

static int read_file_line(FILE *f, Buf *line) {
    char chunk[1024];

    line->len = 0;
    if (line->data) {
        line->data[0] = 0;
    }

    for (;;) {
        if (!fgets(chunk, sizeof(chunk), f)) {
            return line->len > 0 ? 1 : 0;
        }
        if (buf_adds(line, chunk) != 0) {
            return -1;
        }
        if (line->len > 0 && line->data[line->len - 1] == '\n') {
            return 1;
        }
        if (feof(f)) {
            return 1;
        }
    }
}

static int fetch_track(ScrobblerCore *core, const char *token, const char *id, Track *track) {
    char url[512];
    char auth_val[600];
    HttpHeader headers[1];
    size_t nheaders = 0;
    Buf body;
    int status = 0;
    const char *result;
    const char *artists;
    const char *albums;
    const char *meta;
    long ms;

    memset(track, 0, sizeof(*track));
    snprintf(track->id, sizeof(track->id), "%s", id);
    snprintf(track->service, sizeof(track->service), "yandex");
    snprintf(url, sizeof(url), "https://api.music.yandex.net/tracks/%s", id);

    if (token && *token) {
        snprintf(auth_val, sizeof(auth_val), "OAuth %s", token);
        headers[0].name = "Authorization";
        headers[0].value = auth_val;
        nheaders = 1;
    }

    buf_init(&body);
    if (http_request(scrobbler_http(core), "GET", url, headers, nheaders, NULL, 0, &body, &status) != 0) {
        scrobbler_log("[yandex] metadata request failed id=%s", id);
        return -1;
    }
    if (status != 200) {
        scrobbler_log("[yandex] metadata http %d id=%s", status, id);
        buf_free(&body);
        return -1;
    }
    if (json_value(body.data, "error")) {
        scrobbler_log("[yandex] metadata not found id=%s", id);
        buf_free(&body);
        return -1;
    }
    result = json_value(body.data, "result");
    if (!result || json_value(result, "error")) {
        buf_free(&body);
        return -1;
    }
    if (!json_string_key(result, "title", track->title, sizeof(track->title)) || !track->title[0]) {
        buf_free(&body);
        return -1;
    }
    artists = json_value(result, "artists");
    if (!artists || json_names_join(artists, track->artist, sizeof(track->artist)) <= 0) {
        buf_free(&body);
        return -1;
    }
    albums = json_value(result, "albums");
    if (albums) {
        json_string_key(albums, "title", track->album, sizeof(track->album));
    }
    if (!track->album[0]) {
        meta = json_value(result, "metaData");
        if (meta) {
            json_string_key(meta, "album", track->album, sizeof(track->album));
        }
    }
    ms = json_int_key(result, "durationMs", 0);
    track->duration = (int)((ms + 500) / 1000);
    if (track->duration <= 0) {
        buf_free(&body);
        return -1;
    }
    buf_free(&body);
    return 0;
}

static int parse_event(const char *line, char *kind, size_t kindcap, time_t *when,
                       char *id, size_t idcap, char *request_id, size_t reqcap,
                       int *played, int *chosen) {
    const char *p;
    const char *q;
    const char *payload;
    int year, month, day, hour, minute, second, milli;
    struct tm tm;

    if (!line || line[0] != '[') {
        return 0;
    }
    p = strchr(line + 1, '[');
    if (!p) {
        return 0;
    }
    if (sscanf(p, "[%4d-%2d-%2d %2d:%2d:%2d.%3d]",
               &year, &month, &day, &hour, &minute, &second, &milli) != 7) {
        return 0;
    }
    (void)milli;
    memset(&tm, 0, sizeof(tm));
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = second;
    tm.tm_isdst = 0;
    *when = platform_timegm(&tm);

    q = strstr(line, "event=track_");
    if (!q) {
        return 0;
    }
    q += 6;
    if (strncmp(q, "track_start", 11) == 0 && (q[11] == ',' || q[11] == ' ' || q[11] == 0)) {
        snprintf(kind, kindcap, "track_start");
    } else if (strncmp(q, "track_finished", 14) == 0 && (q[14] == ',' || q[14] == ' ' || q[14] == 0)) {
        snprintf(kind, kindcap, "track_finished");
    } else {
        return 0;
    }
    payload = strstr(line, "payload=");
    if (!payload) {
        return 0;
    }
    payload += 8;
    id[0] = 0;
    request_id[0] = 0;
    if (!json_string_key(payload, "id", id, idcap) || !id[0]) {
        return 0;
    }
    json_string_key(payload, "requestId", request_id, reqcap);
    *played = (int)json_int_key(payload, "played_sec", 0);
    *chosen = json_bool_key(payload, "startByUserAction", 0);
    return 1;
}

static int find_active(const YandexState *st, const char *key) {
    int i;
    for (i = 0; i < st->nactive; i++) {
        if (!strcmp(st->active[i].key, key)) {
            return i;
        }
    }
    return -1;
}

static void remove_active(YandexState *st, int index) {
    if (index < 0 || index >= st->nactive) {
        return;
    }
    if (index != st->nactive - 1) {
        st->active[index] = st->active[st->nactive - 1];
    }
    st->nactive--;
}

static void add_active(YandexState *st, const char *key, const char *id, time_t start, int chosen) {
    if (!key[0] || st->nactive >= YANDEX_ACTIVE_LIMIT) {
        return;
    }
    if (find_active(st, key) >= 0) {
        return;
    }
    snprintf(st->active[st->nactive].key, sizeof(st->active[st->nactive].key), "%s", key);
    snprintf(st->active[st->nactive].id, sizeof(st->active[st->nactive].id), "%s", id);
    st->active[st->nactive].start = start;
    st->active[st->nactive].chosen = chosen;
    st->nactive++;
}

static int update_now(YandexState *st, ScrobblerCore *core, const char *key, const char *id) {
    Track track;

    if (!key[0] || !strcmp(st->now, key)) {
        return 0;
    }
    if (!is_music_id(id)) {
        scrobbler_log("[yandex] skip now-playing non-music id=%s", id);
        return 0;
    }
    if (fetch_track(core, st->yandex_token, id, &track) != 0) {
        return -1;
    }
    if (scrobbler_emit_now_playing(core, &track) != 0) {
        return -1;
    }
    snprintf(st->now, sizeof(st->now), "%s", key);
    return 0;
}

static int do_scrobble(YandexState *st, ScrobblerCore *core, const char *id,
                       time_t start, int played, int chosen) {
    Track track;

    if (!is_music_id(id)) {
        scrobbler_log("[yandex] skip scrobble non-music id=%s", id);
        return 0;
    }
    if (fetch_track(core, st->yandex_token, id, &track) != 0) {
        return -1;
    }
    return scrobbler_emit_scrobble(core, &track, start, played, chosen);
}

static void handle_event(YandexState *st, ScrobblerCore *core, const char *kind,
                         time_t when, const char *id, const char *request_id,
                         int played, int chosen) {
    char key[160];
    int index;

    event_key(request_id, id, key, sizeof(key));
    if (!key[0]) {
        return;
    }
    if (!strcmp(kind, "track_start")) {
        if (find_active(st, key) >= 0) {
            return;
        }
        add_active(st, key, id, when, chosen);
        update_now(st, core, key, id);
    } else if (!strcmp(kind, "track_finished")) {
        index = find_active(st, key);
        if (index >= 0) {
            time_t start = st->active[index].start;
            int was_chosen = st->active[index].chosen;
            remove_active(st, index);
            do_scrobble(st, core, id, start, played, was_chosen);
        } else {
            do_scrobble(st, core, id, when - played, played, chosen);
        }
    }
}

static void scan_file(YandexState *st, const char *path) {
    FILE *f = fopen(path, "r");
    Buf line;

    if (!f) {
        return;
    }
    buf_init(&line);
    while (read_file_line(f, &line) > 0) {
        char kind[32];
        char id[128];
        char request_id[128];
        time_t when;
        int played;
        int chosen;
        char key[160];
        int index;

        if (!parse_event(line.data, kind, sizeof(kind), &when, id, sizeof(id),
                         request_id, sizeof(request_id), &played, &chosen)) {
            continue;
        }
        event_key(request_id, id, key, sizeof(key));
        if (!key[0]) {
            continue;
        }
        if (!strcmp(kind, "track_start")) {
            add_active(st, key, id, when, chosen);
        } else if (!strcmp(kind, "track_finished")) {
            index = find_active(st, key);
            if (index >= 0) {
                remove_active(st, index);
            }
        }
    }
    buf_free(&line);
    fclose(f);
}

static void startup_scan(YandexState *st, ScrobblerCore *core) {
    char old_path[528];
    int i;
    int latest = -1;

    snprintf(old_path, sizeof(old_path), "%s.1", st->log_path);
    scan_file(st, old_path);
    scan_file(st, st->log_path);
    for (i = 0; i < st->nactive; i++) {
        if (latest < 0 || st->active[i].start > st->active[latest].start) {
            latest = i;
        }
    }
    if (latest >= 0) {
        YandexActive active = st->active[latest];
        scrobbler_log("[yandex] startup active id=%s started=%lld",
                      active.id, (long long)active.start);
        update_now(st, core, active.key, active.id);
    }
}

static int yandex_init(void **state_out, ScrobblerCore *core) {
    YandexState *st = (YandexState *)calloc(1, sizeof(*st));
    Config *cfg = scrobbler_config(core);

    if (!st) {
        return -1;
    }
    config_get_string(cfg, "log_path", "SCROBBLER_LOG_PATH", YANDEX_DEFAULT_LOG,
                      st->log_path, sizeof(st->log_path));
    config_get_string(cfg, "yandex_token", "YANDEX_TOKEN", "",
                      st->yandex_token, sizeof(st->yandex_token));
    st->poll_ms = cfg->poll_ms;
    *state_out = st;
    return 0;
}

static int yandex_run(void *state, ScrobblerCore *core, volatile int *stop) {
    YandexState *st = (YandexState *)state;
    FILE *f = NULL;
    Buf line;
    int starting = 1;

    buf_init(&line);
    scrobbler_log("[yandex] watching log=%s", st->log_path);
    startup_scan(st, core);

    while (!*stop) {
        struct stat ps;
        int rotated = 0;

        if (!f) {
            f = fopen(st->log_path, "r");
            if (!f) {
                platform_sleep_ms(st->poll_ms);
                continue;
            }
            if (starting) {
                fseek(f, 0, SEEK_END);
                starting = 0;
            }
        }
        for (;;) {
            long pos = ftell(f);
            int rc = read_file_line(f, &line);
            if (rc <= 0) {
                break;
            }
            if (line.len == 0) {
                continue;
            }
            if (line.data[line.len - 1] != '\n') {
                fseek(f, pos, SEEK_SET);
                break;
            }
            {
                char kind[32];
                char id[128];
                char request_id[128];
                time_t when;
                int played;
                int chosen;
                if (parse_event(line.data, kind, sizeof(kind), &when, id, sizeof(id),
                                request_id, sizeof(request_id), &played, &chosen)) {
                    handle_event(st, core, kind, when, id, request_id, played, chosen);
                }
            }
        }
#ifndef _WIN32
        {
            struct stat fs;
            if (stat(st->log_path, &ps) == 0 && fstat(fileno(f), &fs) == 0) {
                if (ps.st_dev != fs.st_dev || ps.st_ino != fs.st_ino) {
                    rotated = 1;
                } else if (ps.st_size < ftell(f)) {
                    fseek(f, 0, SEEK_SET);
                }
            }
        }
#else
        if (stat(st->log_path, &ps) == 0 && ps.st_size < ftell(f)) {
            fseek(f, 0, SEEK_SET);
        }
#endif
        if (rotated) {
            fclose(f);
            f = NULL;
            starting = 0;
            continue;
        }
        if (*stop) {
            break;
        }
        platform_sleep_ms(st->poll_ms);
    }

    buf_free(&line);
    if (f) {
        fclose(f);
    }
    return 0;
}

static void yandex_shutdown(void *state) {
    free(state);
}

const ScrobblerSource scrobbler_source_yandex = {
    "yandex",
    yandex_init,
    yandex_run,
    yandex_shutdown
};
