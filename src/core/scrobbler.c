#include "scrobbler.h"
#include "log.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_MODULES 16

struct ScrobblerCore {
    Config cfg;
    HttpClient *http;
    const ScrobblerClient *clients[MAX_MODULES];
    void *client_states[MAX_MODULES];
    size_t nclients;
};

static volatile int g_stop = 0;

Config *scrobbler_config(ScrobblerCore *core) {
    return &core->cfg;
}

HttpClient *scrobbler_http(ScrobblerCore *core) {
    return core->http;
}

int scrobbler_is_dry_run(const ScrobblerCore *core) {
    return core->cfg.dry_run;
}

int scrobbler_emit_now_playing(ScrobblerCore *core, const Track *track) {
    size_t i;
    int any_ok = 0;

    if (!track || !track->title[0] || !track->artist[0]) {
        return -1;
    }
    if (core->cfg.dry_run) {
        scrobbler_log("dry-run now-playing \"%s\" by %s", track->title, track->artist);
        return 0;
    }
    for (i = 0; i < core->nclients; i++) {
        const ScrobblerClient *c = core->clients[i];
        if (!c->now_playing) {
            continue;
        }
        if (c->now_playing(core->client_states[i], core, track) == 0) {
            scrobbler_log("[%s] now-playing \"%s\" by %s", c->name, track->title, track->artist);
            any_ok = 1;
        } else {
            scrobbler_log("[%s] now-playing failed \"%s\"", c->name, track->title);
        }
    }
    return any_ok || core->nclients == 0 ? 0 : -1;
}

int scrobbler_emit_scrobble(ScrobblerCore *core, const Track *track,
                            time_t started_at, int played_sec, int chosen_by_user) {
    int threshold;
    size_t i;
    int any_ok = 0;

    if (!track || !track->title[0] || !track->artist[0]) {
        return -1;
    }
    if (track->duration > 0) {
        threshold = track->duration / 2;
        if (threshold > 240) {
            threshold = 240;
        }
        if (track->duration <= 30 || played_sec < 30 || played_sec < threshold) {
            scrobbler_log("skip scrobble \"%s\" played=%ds duration=%ds",
                          track->title, played_sec, track->duration);
            return 0;
        }
    } else if (played_sec < 30) {
        scrobbler_log("skip scrobble \"%s\" played=%ds", track->title, played_sec);
        return 0;
    }

    if (started_at <= 0) {
        started_at = time(NULL) - played_sec;
    }

    if (core->cfg.dry_run) {
        char stamp[32];
        struct tm tm;
        platform_gmtime(started_at, &tm);
        strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &tm);
        scrobbler_log("dry-run scrobble \"%s\" by %s played=%ds duration=%ds timestamp=%s",
                      track->title, track->artist, played_sec, track->duration, stamp);
        return 0;
    }

    for (i = 0; i < core->nclients; i++) {
        const ScrobblerClient *c = core->clients[i];
        if (!c->scrobble) {
            continue;
        }
        if (c->scrobble(core->client_states[i], core, track,
                        started_at, played_sec, chosen_by_user) == 0) {
            scrobbler_log("[%s] scrobbled \"%s\" by %s played=%ds",
                          c->name, track->title, track->artist, played_sec);
            any_ok = 1;
        } else {
            scrobbler_log("[%s] scrobble failed \"%s\"", c->name, track->title);
        }
    }
    return any_ok || core->nclients == 0 ? 0 : -1;
}

void scrobbler_print_modules(void) {
    size_t nsrc = 0;
    size_t ncli = 0;
    size_t i;
    const ScrobblerSource *const *sources = registry_sources(&nsrc);
    const ScrobblerClient *const *clients = registry_clients(&ncli);

    printf("scrobbler %s\n", SCROBBLER_VERSION);
    printf("sources (%zu):", nsrc);
    for (i = 0; i < nsrc; i++) {
        printf(" %s", sources[i]->name);
    }
    printf("\nclients (%zu):", ncli);
    for (i = 0; i < ncli; i++) {
        printf(" %s", clients[i]->name);
    }
    printf("\n");
}

int scrobbler_run_auth(const char *config_path, const char *client_name,
                       int argc, char **argv) {
    ScrobblerCore core;
    size_t ncli = 0;
    size_t i;
    const ScrobblerClient *const *clients = registry_clients(&ncli);
    const ScrobblerClient *target = NULL;
    int rc;

    memset(&core, 0, sizeof(core));
    config_load(&core.cfg, config_path);
    if (http_init(&core.http, core.cfg.ca_path) != 0) {
        scrobbler_log("could not initialize HTTPS client (ca_path=%s)", core.cfg.ca_path);
        config_free(&core.cfg);
        return -1;
    }

    for (i = 0; i < ncli; i++) {
        if (client_name && *client_name) {
            if (strcmp(clients[i]->name, client_name) == 0) {
                target = clients[i];
                break;
            }
        } else if (clients[i]->auth) {
            target = clients[i];
            break;
        }
    }

    if (!target || !target->auth) {
        scrobbler_log("no interactive auth handler for client '%s'",
                      client_name ? client_name : "(default)");
        http_free(core.http);
        config_free(&core.cfg);
        return -1;
    }

    rc = target->auth(&core, argc, argv);
    http_free(core.http);
    config_free(&core.cfg);
    return rc;
}

int scrobbler_run(const char *config_path, int force_dry_run) {
    ScrobblerCore core;
    size_t nsrc = 0;
    size_t ncli = 0;
    size_t i;
    const ScrobblerSource *const *sources = registry_sources(&nsrc);
    const ScrobblerClient *const *clients = registry_clients(&ncli);
    void *src_state = NULL;
    int rc = 0;

    if (nsrc == 0) {
        scrobbler_log("no source modules compiled into this binary");
        return -1;
    }

    g_stop = 0;
    platform_install_signals(&g_stop);

    memset(&core, 0, sizeof(core));
    config_load(&core.cfg, config_path);
    if (force_dry_run) {
        core.cfg.dry_run = 1;
    }

    if (http_init(&core.http, core.cfg.ca_path) != 0) {
        scrobbler_log("could not initialize HTTPS client (ca_path=%s)", core.cfg.ca_path);
        config_free(&core.cfg);
        return -1;
    }

    for (i = 0; i < ncli && core.nclients < MAX_MODULES; i++) {
        void *st = NULL;
        if (clients[i]->init && clients[i]->init(&st, &core) != 0) {
            if (!core.cfg.dry_run) {
                scrobbler_log("client '%s' init failed", clients[i]->name);
                rc = -1;
                goto cleanup;
            }
            scrobbler_log("client '%s' skipped in dry-run mode", clients[i]->name);
            continue;
        }
        core.clients[core.nclients] = clients[i];
        core.client_states[core.nclients] = st;
        core.nclients++;
    }

    if (!core.cfg.dry_run && core.nclients == 0) {
        scrobbler_log("no scrobble clients available (compile with --client=... or use -dry-run)");
        rc = -1;
        goto cleanup;
    }

    scrobbler_log("starting source=%s clients=%zu dry_run=%d",
                  sources[0]->name, core.nclients, core.cfg.dry_run);

    if (sources[0]->init && sources[0]->init(&src_state, &core) != 0) {
        scrobbler_log("source '%s' init failed", sources[0]->name);
        rc = -1;
        goto cleanup;
    }

    rc = sources[0]->run(src_state, &core, &g_stop);

    if (sources[0]->shutdown) {
        sources[0]->shutdown(src_state);
    }

cleanup:
    for (i = 0; i < core.nclients; i++) {
        if (core.clients[i]->shutdown) {
            core.clients[i]->shutdown(core.client_states[i]);
        }
    }
    http_free(core.http);
    config_free(&core.cfg);
    return rc;
}
