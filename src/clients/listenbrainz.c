#include "../core/buf.h"
#include "../core/config.h"
#include "../core/http.h"
#include "../core/json.h"
#include "../core/log.h"
#include "../core/module.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LB_DEFAULT_BASE "https://api.listenbrainz.org"

typedef struct {
    char token[256];
    char base_url[512];
} ListenBrainzState;

static int lb_submit(const ListenBrainzState *st, ScrobblerCore *core,
                     const char *listen_type, const Track *t, time_t listened_at) {
    Buf body;
    Buf resp;
    char url[600];
    char auth_hdr[300];
    HttpHeader headers[2];
    int status = 0;

    buf_init(&body);
    if (buf_adds(&body, "{\"listen_type\":") != 0 ||
        json_escape(&body, listen_type) != 0 ||
        buf_adds(&body, ",\"payload\":[{") != 0) {
        buf_free(&body);
        return -1;
    }
    if (listened_at > 0) {
        if (buf_addf(&body, "\"listened_at\":%lld,", (long long)listened_at) != 0) {
            buf_free(&body);
            return -1;
        }
    }
    if (buf_adds(&body, "\"track_metadata\":{\"artist_name\":") != 0 ||
        json_escape(&body, t->artist) != 0 ||
        buf_adds(&body, ",\"track_name\":") != 0 ||
        json_escape(&body, t->title) != 0) {
        buf_free(&body);
        return -1;
    }
    if (t->album[0]) {
        if (buf_adds(&body, ",\"release_name\":") != 0 ||
            json_escape(&body, t->album) != 0) {
            buf_free(&body);
            return -1;
        }
    }
    if (buf_adds(&body, ",\"additional_info\":{\"submission_client\":\"scrobbler\",\"submission_client_version\":\"" SCROBBLER_VERSION "\"") != 0) {
        buf_free(&body);
        return -1;
    }
    if (t->duration > 0) {
        if (buf_addf(&body, ",\"duration\":%d", t->duration) != 0) {
            buf_free(&body);
            return -1;
        }
    }
    if (buf_adds(&body, "}}}]}") != 0) {
        buf_free(&body);
        return -1;
    }

    snprintf(url, sizeof(url), "%s/1/submit-listens", st->base_url);
    snprintf(auth_hdr, sizeof(auth_hdr), "Token %s", st->token);
    headers[0].name = "Authorization";
    headers[0].value = auth_hdr;
    headers[1].name = "Content-Type";
    headers[1].value = "application/json";

    buf_init(&resp);
    if (http_request(scrobbler_http(core), "POST", url, headers, 2,
                     body.data, body.len, &resp, &status) != 0) {
        buf_free(&body);
        scrobbler_log("[listenbrainz] submit %s: request failed", listen_type);
        return -1;
    }
    buf_free(&body);
    buf_free(&resp);
    if (status < 200 || status >= 300) {
        scrobbler_log("[listenbrainz] submit %s: http %d", listen_type, status);
        return -1;
    }
    return 0;
}

static int lb_init(void **state_out, ScrobblerCore *core) {
    ListenBrainzState *st = (ListenBrainzState *)calloc(1, sizeof(*st));
    Config *cfg = scrobbler_config(core);
    size_t len;

    if (!st) {
        return -1;
    }
    config_get_string(cfg, "listenbrainz_token", "LISTENBRAINZ_TOKEN", "",
                      st->token, sizeof(st->token));
    config_get_string(cfg, "listenbrainz_base_url", "LISTENBRAINZ_BASE_URL", LB_DEFAULT_BASE,
                      st->base_url, sizeof(st->base_url));
    len = strlen(st->base_url);
    while (len > 0 && st->base_url[len - 1] == '/') {
        st->base_url[--len] = 0;
    }
    if (!st->token[0]) {
        scrobbler_log("[listenbrainz] listenbrainz_token is required");
        free(st);
        return -1;
    }
    *state_out = st;
    return 0;
}

static int lb_now_playing(void *state, ScrobblerCore *core, const Track *t) {
    return lb_submit((const ListenBrainzState *)state, core, "playing_now", t, 0);
}

static int lb_scrobble(void *state, ScrobblerCore *core, const Track *t,
                       time_t started_at, int played_sec, int chosen_by_user) {
    (void)played_sec;
    (void)chosen_by_user;
    return lb_submit((const ListenBrainzState *)state, core, "single", t, started_at);
}

static void lb_shutdown(void *state) {
    free(state);
}

const ScrobblerClient scrobbler_client_listenbrainz = {
    "listenbrainz",
    lb_init,
    lb_now_playing,
    lb_scrobble,
    NULL,
    lb_shutdown
};
