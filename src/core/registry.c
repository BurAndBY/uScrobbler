#include "module.h"

#ifdef SCROBBLER_ENABLE_SOURCE_YANDEX
extern const ScrobblerSource scrobbler_source_yandex;
#endif
#ifdef SCROBBLER_ENABLE_SOURCE_SMTC
extern const ScrobblerSource scrobbler_source_smtc;
#endif
#ifdef SCROBBLER_ENABLE_SOURCE_MPRIS
extern const ScrobblerSource scrobbler_source_mpris;
#endif

#ifdef SCROBBLER_ENABLE_CLIENT_LASTFM
extern const ScrobblerClient scrobbler_client_lastfm;
#endif
#ifdef SCROBBLER_ENABLE_CLIENT_LISTENBRAINZ
extern const ScrobblerClient scrobbler_client_listenbrainz;
#endif
#ifdef SCROBBLER_ENABLE_CLIENT_TEALFM
extern const ScrobblerClient scrobbler_client_tealfm;
#endif

static const ScrobblerSource *const g_sources[] = {
#ifdef SCROBBLER_ENABLE_SOURCE_YANDEX
    &scrobbler_source_yandex,
#endif
#ifdef SCROBBLER_ENABLE_SOURCE_SMTC
    &scrobbler_source_smtc,
#endif
#ifdef SCROBBLER_ENABLE_SOURCE_MPRIS
    &scrobbler_source_mpris,
#endif
    NULL
};

static const ScrobblerClient *const g_clients[] = {
#ifdef SCROBBLER_ENABLE_CLIENT_LASTFM
    &scrobbler_client_lastfm,
#endif
#ifdef SCROBBLER_ENABLE_CLIENT_LISTENBRAINZ
    &scrobbler_client_listenbrainz,
#endif
#ifdef SCROBBLER_ENABLE_CLIENT_TEALFM
    &scrobbler_client_tealfm,
#endif
    NULL
};

const ScrobblerSource *const *registry_sources(size_t *count) {
    *count = (sizeof(g_sources) / sizeof(g_sources[0])) - 1;
    return g_sources;
}

const ScrobblerClient *const *registry_clients(size_t *count) {
    *count = (sizeof(g_clients) / sizeof(g_clients[0])) - 1;
    return g_clients;
}
