#include "../core/buf.h"
#include "../core/config.h"
#include "../core/http.h"
#include "../core/json.h"
#include "../core/log.h"
#include "../core/module.h"
#include "../core/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEALFM_DEFAULT_PDS "https://bsky.social"

typedef struct {
    char pds[512];
    char handle[256];
    char app_password[256];
    char did[256];
    char access_jwt[1024];
    char refresh_jwt[1024];
} TealfmState;

static void format_iso8601(time_t t, char out[32]) {
    struct tm tm;
    platform_gmtime(t, &tm);
    strftime(out, 32, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

static int tealfm_create_session(TealfmState *st, ScrobblerCore *core) {
    Buf body;
    Buf resp;
    char url[600];
    HttpHeader headers[1];
    int status = 0;

    buf_init(&body);
    if (buf_adds(&body, "{\"identifier\":") != 0 ||
        json_escape(&body, st->handle) != 0 ||
        buf_adds(&body, ",\"password\":") != 0 ||
        json_escape(&body, st->app_password) != 0 ||
        buf_adds(&body, "}") != 0) {
        buf_free(&body);
        return -1;
    }

    snprintf(url, sizeof(url), "%s/xrpc/com.atproto.server.createSession", st->pds);
    headers[0].name = "Content-Type";
    headers[0].value = "application/json";

    buf_init(&resp);
    if (http_request(scrobbler_http(core), "POST", url, headers, 1,
                     body.data, body.len, &resp, &status) != 0) {
        buf_free(&body);
        scrobbler_log("[tealfm] createSession request failed");
        return -1;
    }
    buf_free(&body);
    if (status < 200 || status >= 300) {
        scrobbler_log("[tealfm] createSession http %d", status);
        buf_free(&resp);
        return -1;
    }
    if (!json_string_key(resp.data, "did", st->did, sizeof(st->did)) ||
        !json_string_key(resp.data, "accessJwt", st->access_jwt, sizeof(st->access_jwt))) {
        scrobbler_log("[tealfm] createSession missing did or accessJwt");
        buf_free(&resp);
        return -1;
    }
    json_string_key(resp.data, "refreshJwt", st->refresh_jwt, sizeof(st->refresh_jwt));
    buf_free(&resp);
    return 0;
}

static int tealfm_post_xrpc(TealfmState *st, ScrobblerCore *core,
                            const char *endpoint, const char *json_body, size_t body_len) {
    char url[600];
    char auth_hdr[1100];
    HttpHeader headers[2];
    Buf resp;
    int status = 0;
    int attempt;

    snprintf(url, sizeof(url), "%s/xrpc/%s", st->pds, endpoint);
    for (attempt = 0; attempt < 2; attempt++) {
        if (!st->access_jwt[0] && tealfm_create_session(st, core) != 0) {
            return -1;
        }
        snprintf(auth_hdr, sizeof(auth_hdr), "Bearer %s", st->access_jwt);
        headers[0].name = "Authorization";
        headers[0].value = auth_hdr;
        headers[1].name = "Content-Type";
        headers[1].value = "application/json";

        buf_init(&resp);
        if (http_request(scrobbler_http(core), "POST", url, headers, 2,
                         json_body, body_len, &resp, &status) != 0) {
            scrobbler_log("[tealfm] %s request failed", endpoint);
            return -1;
        }
        buf_free(&resp);

        if (status >= 200 && status < 300) {
            return 0;
        }
        if ((status == 400 || status == 401) && attempt == 0) {
            st->access_jwt[0] = 0;
            continue;
        }
        scrobbler_log("[tealfm] %s http %d", endpoint, status);
        return -1;
    }
    return -1;
}

static int append_play_fields(Buf *b, const Track *t, const char *played_iso) {
    if (buf_adds(b, "\"trackName\":") != 0 ||
        json_escape(b, t->title) != 0 ||
        buf_adds(b, ",\"artists\":[{\"artistName\":") != 0 ||
        json_escape(b, t->artist) != 0 ||
        buf_adds(b, "}]") != 0) {
        return -1;
    }
    if (t->album[0]) {
        if (buf_adds(b, ",\"releaseName\":") != 0 ||
            json_escape(b, t->album) != 0) {
            return -1;
        }
    }
    if (t->duration > 0) {
        if (buf_addf(b, ",\"duration\":%d", t->duration) != 0) {
            return -1;
        }
    }
    if (played_iso && *played_iso) {
        if (buf_adds(b, ",\"playedTime\":") != 0 ||
            json_escape(b, played_iso) != 0) {
            return -1;
        }
    }
    if (buf_adds(b, ",\"submissionClientAgent\":\"" SCROBBLER_USER_AGENT "\"") != 0) {
        return -1;
    }
    return 0;
}

static int tealfm_init(void **state_out, ScrobblerCore *core) {
    TealfmState *st = (TealfmState *)calloc(1, sizeof(*st));
    Config *cfg = scrobbler_config(core);
    size_t len;

    if (!st) {
        return -1;
    }
    config_get_string(cfg, "tealfm_pds", "TEALFM_PDS", TEALFM_DEFAULT_PDS,
                      st->pds, sizeof(st->pds));
    config_get_string(cfg, "tealfm_handle", "TEALFM_HANDLE", "",
                      st->handle, sizeof(st->handle));
    config_get_string(cfg, "tealfm_app_password", "TEALFM_APP_PASSWORD", "",
                      st->app_password, sizeof(st->app_password));
    len = strlen(st->pds);
    while (len > 0 && st->pds[len - 1] == '/') {
        st->pds[--len] = 0;
    }
    if (!st->handle[0] || !st->app_password[0]) {
        scrobbler_log("[tealfm] tealfm_handle and tealfm_app_password are required");
        free(st);
        return -1;
    }
    if (tealfm_create_session(st, core) != 0) {
        free(st);
        return -1;
    }
    scrobbler_log("[tealfm] authenticated as %s (%s)", st->handle, st->did);
    *state_out = st;
    return 0;
}

static int tealfm_now_playing(void *state, ScrobblerCore *core, const Track *t) {
    TealfmState *st = (TealfmState *)state;
    Buf body;
    char now_iso[32];
    char exp_iso[32];
    time_t now = time(NULL);
    time_t exp = now + (t->duration > 0 ? t->duration : 300);
    int rc;

    format_iso8601(now, now_iso);
    format_iso8601(exp, exp_iso);

    buf_init(&body);
    if (buf_adds(&body, "{\"repo\":") != 0 ||
        json_escape(&body, st->did) != 0 ||
        buf_adds(&body, ",\"collection\":\"fm.teal.alpha.actor.status\",\"rkey\":\"self\",\"record\":{\"$type\":\"fm.teal.alpha.actor.status\",\"time\":") != 0 ||
        json_escape(&body, now_iso) != 0 ||
        buf_adds(&body, ",\"expiry\":") != 0 ||
        json_escape(&body, exp_iso) != 0 ||
        buf_adds(&body, ",\"item\":{") != 0 ||
        append_play_fields(&body, t, now_iso) != 0 ||
        buf_adds(&body, "}}}") != 0) {
        buf_free(&body);
        return -1;
    }

    rc = tealfm_post_xrpc(st, core, "com.atproto.repo.putRecord", body.data, body.len);
    buf_free(&body);
    return rc;
}

static int tealfm_scrobble(void *state, ScrobblerCore *core, const Track *t,
                           time_t started_at, int played_sec, int chosen_by_user) {
    TealfmState *st = (TealfmState *)state;
    Buf body;
    char played_iso[32];
    int rc;

    (void)played_sec;
    (void)chosen_by_user;
    format_iso8601(started_at, played_iso);

    buf_init(&body);
    if (buf_adds(&body, "{\"repo\":") != 0 ||
        json_escape(&body, st->did) != 0 ||
        buf_adds(&body, ",\"collection\":\"fm.teal.alpha.feed.play\",\"record\":{\"$type\":\"fm.teal.alpha.feed.play\",") != 0 ||
        append_play_fields(&body, t, played_iso) != 0 ||
        buf_adds(&body, "}}") != 0) {
        buf_free(&body);
        return -1;
    }

    rc = tealfm_post_xrpc(st, core, "com.atproto.repo.createRecord", body.data, body.len);
    buf_free(&body);
    return rc;
}

static void tealfm_shutdown(void *state) {
    free(state);
}

const ScrobblerClient scrobbler_client_tealfm = {
    "tealfm",
    tealfm_init,
    tealfm_now_playing,
    tealfm_scrobble,
    NULL,
    tealfm_shutdown
};
