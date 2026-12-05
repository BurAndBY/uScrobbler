#include "../core/buf.h"
#include "../core/config.h"
#include "../core/http.h"
#include "../core/json.h"
#include "../core/log.h"
#include "../core/md5.h"
#include "../core/module.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LASTFM_DEFAULT_BASE "https://ws.audioscrobbler.com/2.0/"
#define LASTFM_PARAM_LIMIT 24

typedef struct {
    char key[32];
    char value[1024];
} LastfmParam;

typedef struct {
    char api_key[256];
    char api_secret[256];
    char session_key[256];
    char base_url[512];
} LastfmState;

static void param_set(LastfmParam *p, int *n, const char *key, const char *value) {
    if (*n >= LASTFM_PARAM_LIMIT) {
        return;
    }
    snprintf(p[*n].key, sizeof(p[*n].key), "%s", key);
    snprintf(p[*n].value, sizeof(p[*n].value), "%s", value ? value : "");
    (*n)++;
}

static int param_cmp(const void *a, const void *b) {
    const LastfmParam *x = (const LastfmParam *)a;
    const LastfmParam *y = (const LastfmParam *)b;
    return strcmp(x->key, y->key);
}

static void sign_params(const LastfmParam *p, int n, const char *secret, char out[33]) {
    LastfmParam sorted[LASTFM_PARAM_LIMIT];
    Buf s;
    int i;

    memcpy(sorted, p, (size_t)n * sizeof(LastfmParam));
    qsort(sorted, (size_t)n, sizeof(LastfmParam), param_cmp);
    buf_init(&s);
    for (i = 0; i < n; i++) {
        if (!strcmp(sorted[i].key, "format") ||
            !strcmp(sorted[i].key, "callback") ||
            !strcmp(sorted[i].key, "api_sig")) {
            continue;
        }
        buf_adds(&s, sorted[i].key);
        buf_adds(&s, sorted[i].value);
    }
    buf_adds(&s, secret);
    md5_hex(s.data ? s.data : "", s.len, out);
    buf_free(&s);
}

static int lastfm_call(ScrobblerCore *core, const LastfmState *st, const char *method,
                       const LastfmParam *params, int nparams, int authenticated,
                       Buf *out, int *status_out) {
    LastfmParam p[LASTFM_PARAM_LIMIT];
    int n = 0;
    int i;
    char sig[33];
    Buf form;
    Buf resp;
    HttpHeader headers[1];
    int code = 0;
    long err;

    if (nparams > LASTFM_PARAM_LIMIT - 4) {
        return -1;
    }
    for (i = 0; i < nparams; i++) {
        p[n++] = params[i];
    }
    param_set(p, &n, "method", method);
    param_set(p, &n, "api_key", st->api_key);
    if (authenticated) {
        param_set(p, &n, "sk", st->session_key);
    }
    sign_params(p, n, st->api_secret, sig);

    buf_init(&form);
    buf_init(&resp);
    for (i = 0; i < n; i++) {
        char *enc = url_encode(p[i].value);
        if (!enc) {
            buf_free(&form);
            return -1;
        }
        if (buf_addf(&form, "%s=%s&", p[i].key, enc) != 0) {
            free(enc);
            buf_free(&form);
            return -1;
        }
        free(enc);
    }
    if (buf_addf(&form, "api_sig=%s&format=json", sig) != 0) {
        buf_free(&form);
        return -1;
    }

    headers[0].name = "Content-Type";
    headers[0].value = "application/x-www-form-urlencoded";
    if (http_request(scrobbler_http(core), "POST", st->base_url,
                     headers, 1, form.data, form.len, &resp, &code) != 0) {
        buf_free(&form);
        scrobbler_log("[lastfm] %s: request failed", method);
        return -1;
    }
    buf_free(&form);
    if (status_out) {
        *status_out = code;
    }
    if (code < 200 || code >= 300) {
        scrobbler_log("[lastfm] %s: http %d", method, code);
        buf_free(&resp);
        return -1;
    }
    err = json_int_key(resp.data, "error", 0);
    if (err != 0) {
        char message[256] = "";
        json_string_key(resp.data, "message", message, sizeof(message));
        scrobbler_log("[lastfm] %s: api error %ld: %s", method, err, message);
        buf_free(&resp);
        return -1;
    }
    if (out) {
        *out = resp;
    } else {
        buf_free(&resp);
    }
    return 0;
}

static void load_lastfm_state(const Config *cfg, LastfmState *st) {
    memset(st, 0, sizeof(*st));
    config_get_string(cfg, "lastfm_api_key", "LASTFM_API_KEY", "",
                      st->api_key, sizeof(st->api_key));
    config_get_string(cfg, "lastfm_api_secret", "LASTFM_API_SECRET", "",
                      st->api_secret, sizeof(st->api_secret));
    config_get_string(cfg, "lastfm_session_key", "LASTFM_SESSION_KEY", "",
                      st->session_key, sizeof(st->session_key));
    config_get_string(cfg, "lastfm_base_url", "LASTFM_BASE_URL", LASTFM_DEFAULT_BASE,
                      st->base_url, sizeof(st->base_url));
}

static int lastfm_init(void **state_out, ScrobblerCore *core) {
    LastfmState *st = (LastfmState *)calloc(1, sizeof(*st));
    if (!st) {
        return -1;
    }
    load_lastfm_state(scrobbler_config(core), st);
    if (!st->api_key[0] || !st->api_secret[0] || !st->session_key[0]) {
        scrobbler_log("[lastfm] lastfm_api_key, lastfm_api_secret, and lastfm_session_key are required");
        free(st);
        return -1;
    }
    *state_out = st;
    return 0;
}

static int lastfm_now_playing(void *state, ScrobblerCore *core, const Track *t) {
    const LastfmState *st = (const LastfmState *)state;
    LastfmParam p[4];
    int n = 0;
    char duration[32];

    param_set(p, &n, "artist", t->artist);
    param_set(p, &n, "track", t->title);
    if (t->duration > 0) {
        snprintf(duration, sizeof(duration), "%d", t->duration);
        param_set(p, &n, "duration", duration);
    }
    if (t->album[0]) {
        param_set(p, &n, "album", t->album);
    }
    return lastfm_call(core, st, "track.updateNowPlaying", p, n, 1, NULL, NULL);
}

static int lastfm_scrobble(void *state, ScrobblerCore *core, const Track *t,
                           time_t started_at, int played_sec, int chosen_by_user) {
    const LastfmState *st = (const LastfmState *)state;
    LastfmParam p[6];
    int n = 0;
    char duration[32];
    char timestamp[32];

    (void)played_sec;
    snprintf(timestamp, sizeof(timestamp), "%lld", (long long)started_at);
    param_set(p, &n, "artist", t->artist);
    param_set(p, &n, "track", t->title);
    if (t->duration > 0) {
        snprintf(duration, sizeof(duration), "%d", t->duration);
        param_set(p, &n, "duration", duration);
    }
    param_set(p, &n, "timestamp", timestamp);
    if (t->album[0]) {
        param_set(p, &n, "album", t->album);
    }
    param_set(p, &n, "chosenByUser", chosen_by_user ? "1" : "0");
    return lastfm_call(core, st, "track.scrobble", p, n, 1, NULL, NULL);
}

static void read_stdin_line(char *out, size_t cap) {
    if (!fgets(out, (int)cap, stdin)) {
        out[0] = 0;
        return;
    }
    out[strcspn(out, "\r\n")] = 0;
}

static int lastfm_auth(ScrobblerCore *core, int argc, char **argv) {
    Config *cfg = scrobbler_config(core);
    LastfmState st;
    Buf body;
    LastfmParam p[1];
    int n = 0;
    int i;
    char token[256] = "";
    char name[256] = "";
    char session[256] = "";
    char line[512];
    char *enc_key;
    char *enc_tok;
    const char *obj;

    load_lastfm_state(cfg, &st);
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "-api-key") && i + 1 < argc) {
            snprintf(st.api_key, sizeof(st.api_key), "%s", argv[++i]);
        } else if (!strcmp(argv[i], "-api-secret") && i + 1 < argc) {
            snprintf(st.api_secret, sizeof(st.api_secret), "%s", argv[++i]);
        }
    }

    if (!st.api_key[0]) {
        printf("Last.fm API key: ");
        fflush(stdout);
        read_stdin_line(line, sizeof(line));
        snprintf(st.api_key, sizeof(st.api_key), "%s", line);
    }
    if (!st.api_secret[0]) {
        printf("Last.fm API secret: ");
        fflush(stdout);
        read_stdin_line(line, sizeof(line));
        snprintf(st.api_secret, sizeof(st.api_secret), "%s", line);
    }
    if (!st.api_key[0] || !st.api_secret[0]) {
        scrobbler_log("[lastfm] api key and secret are required");
        return -1;
    }

    buf_init(&body);
    if (lastfm_call(core, &st, "auth.getToken", NULL, 0, 0, &body, NULL) != 0) {
        return -1;
    }
    if (!json_string_key(body.data, "token", token, sizeof(token)) || !token[0]) {
        buf_free(&body);
        scrobbler_log("[lastfm] missing token in response");
        return -1;
    }
    buf_free(&body);

    enc_key = url_encode(st.api_key);
    enc_tok = url_encode(token);
    printf("Authorize: https://www.last.fm/api/auth/?api_key=%s&token=%s\n", enc_key, enc_tok);
    free(enc_key);
    free(enc_tok);
    printf("Press Enter after authorizing: ");
    fflush(stdout);
    read_stdin_line(line, sizeof(line));

    param_set(p, &n, "token", token);
    buf_init(&body);
    if (lastfm_call(core, &st, "auth.getSession", p, n, 0, &body, NULL) != 0) {
        return -1;
    }
    obj = json_value(body.data, "session");
    if (!obj || !json_string_key(obj, "key", session, sizeof(session)) || !session[0]) {
        buf_free(&body);
        scrobbler_log("[lastfm] missing session key in response");
        return -1;
    }
    json_string_key(obj, "name", name, sizeof(name));
    buf_free(&body);

    if (config_set_and_save_string(cfg, "lastfm_api_key", st.api_key) != 0 ||
        config_set_and_save_string(cfg, "lastfm_api_secret", st.api_secret) != 0 ||
        config_set_and_save_string(cfg, "lastfm_session_key", session) != 0 ||
        config_set_and_save_bool(cfg, "dry_run", 0) != 0) {
        scrobbler_log("[lastfm] failed to write %s", cfg->path);
        return -1;
    }
    printf("Authorized as %s. Updated %s\n", name, cfg->path);
    return 0;
}

static void lastfm_shutdown(void *state) {
    free(state);
}

const ScrobblerClient scrobbler_client_lastfm = {
    "lastfm",
    lastfm_init,
    lastfm_now_playing,
    lastfm_scrobble,
    lastfm_auth,
    lastfm_shutdown
};
