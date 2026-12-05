#ifndef SCROBBLER_CORE_MODULE_H
#define SCROBBLER_CORE_MODULE_H

#include "config.h"
#include "http.h"
#include "types.h"

typedef struct ScrobblerCore ScrobblerCore;

/*
 * Client module (scrobble destination: lastfm, listenbrainz, tealfm, ...)
 */
typedef struct {
    const char *name;
    int  (*init)(void **state, ScrobblerCore *core);
    int  (*now_playing)(void *state, ScrobblerCore *core, const Track *track);
    int  (*scrobble)(void *state, ScrobblerCore *core, const Track *track,
                     time_t started_at, int played_sec, int chosen_by_user);
    int  (*auth)(ScrobblerCore *core, int argc, char **argv); /* optional */
    void (*shutdown)(void *state);
} ScrobblerClient;

/*
 * Source module (system playback reader: yandex, smtc, mpris, ...)
 */
typedef struct {
    const char *name;
    int  (*init)(void **state, ScrobblerCore *core);
    int  (*run)(void *state, ScrobblerCore *core, volatile int *stop);
    void (*shutdown)(void *state);
} ScrobblerSource;

/* Core services exposed to source and client modules */
Config *scrobbler_config(ScrobblerCore *core);
HttpClient *scrobbler_http(ScrobblerCore *core);
int scrobbler_is_dry_run(const ScrobblerCore *core);

/* Called by source modules when playback changes or a track finishes */
int scrobbler_emit_now_playing(ScrobblerCore *core, const Track *track);
int scrobbler_emit_scrobble(ScrobblerCore *core, const Track *track,
                            time_t started_at, int played_sec, int chosen_by_user);

/* Compile-time module registry (defined in registry.c) */
const ScrobblerSource *const *registry_sources(size_t *count);
const ScrobblerClient *const *registry_clients(size_t *count);

#endif /* SCROBBLER_CORE_MODULE_H */
