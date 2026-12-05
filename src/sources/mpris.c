#ifdef _WIN32
#error "mpris source is only supported on Linux/POSIX with D-Bus"
#endif

#include "../core/config.h"
#include "../core/log.h"
#include "../core/module.h"
#include "../core/platform.h"

#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MPRIS_PREFIX "org.mpris.MediaPlayer2."
#define MPRIS_PATH "/org/mpris/MediaPlayer2"
#define MPRIS_PLAYER_IFACE "org.mpris.MediaPlayer2.Player"

typedef struct {
    DBusConnection *conn;
    int poll_ms;
    Track current;
    int has_current;
    int scrobbled_current;
    time_t started_at;
    double played_sec;
    time_t last_tick;
} MprisState;

static int get_property_reply(DBusConnection *conn, const char *service,
                              const char *prop, DBusMessage **reply_out) {
    DBusMessage *msg;
    DBusMessage *reply;
    DBusError err;
    const char *iface = MPRIS_PLAYER_IFACE;

    msg = dbus_message_new_method_call(service, MPRIS_PATH,
                                       "org.freedesktop.DBus.Properties", "Get");
    if (!msg) {
        return -1;
    }
    dbus_message_append_args(msg,
                             DBUS_TYPE_STRING, &iface,
                             DBUS_TYPE_STRING, &prop,
                             DBUS_TYPE_INVALID);
    dbus_error_init(&err);
    reply = dbus_connection_send_with_reply_and_block(conn, msg, 1500, &err);
    dbus_message_unref(msg);
    if (dbus_error_is_set(&err)) {
        dbus_error_free(&err);
        return -1;
    }
    if (!reply) {
        return -1;
    }
    *reply_out = reply;
    return 0;
}

static int player_is_playing(DBusConnection *conn, const char *service) {
    DBusMessage *reply = NULL;
    DBusMessageIter iter;
    DBusMessageIter variant;
    const char *status = NULL;
    int playing = 0;

    if (get_property_reply(conn, service, "PlaybackStatus", &reply) != 0) {
        return 0;
    }
    if (dbus_message_iter_init(reply, &iter) &&
        dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_VARIANT) {
        dbus_message_iter_recurse(&iter, &variant);
        if (dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&variant, &status);
            if (status && strcmp(status, "Playing") == 0) {
                playing = 1;
            }
        }
    }
    dbus_message_unref(reply);
    return playing;
}

static int read_player_metadata(DBusConnection *conn, const char *service, Track *track) {
    DBusMessage *reply = NULL;
    DBusMessageIter iter;
    DBusMessageIter variant;
    DBusMessageIter dict;

    memset(track, 0, sizeof(*track));
    snprintf(track->service, sizeof(track->service), "mpris");

    if (get_property_reply(conn, service, "Metadata", &reply) != 0) {
        return 0;
    }
    if (!dbus_message_iter_init(reply, &iter) ||
        dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_VARIANT) {
        dbus_message_unref(reply);
        return 0;
    }
    dbus_message_iter_recurse(&iter, &variant);
    if (dbus_message_iter_get_arg_type(&variant) != DBUS_TYPE_ARRAY) {
        dbus_message_unref(reply);
        return 0;
    }

    dbus_message_iter_recurse(&variant, &dict);
    while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry;
        DBusMessageIter val;
        const char *key = NULL;

        dbus_message_iter_recurse(&dict, &entry);
        if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&entry, &key);
            if (dbus_message_iter_next(&entry) &&
                dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
                int vtype;
                dbus_message_iter_recurse(&entry, &val);
                vtype = dbus_message_iter_get_arg_type(&val);

                if (strcmp(key, "xesam:title") == 0 && vtype == DBUS_TYPE_STRING) {
                    const char *s = NULL;
                    dbus_message_iter_get_basic(&val, &s);
                    if (s) {
                        snprintf(track->title, sizeof(track->title), "%s", s);
                    }
                } else if (strcmp(key, "xesam:album") == 0 && vtype == DBUS_TYPE_STRING) {
                    const char *s = NULL;
                    dbus_message_iter_get_basic(&val, &s);
                    if (s) {
                        snprintf(track->album, sizeof(track->album), "%s", s);
                    }
                } else if (strcmp(key, "xesam:artist") == 0 && vtype == DBUS_TYPE_ARRAY) {
                    DBusMessageIter arr;
                    size_t used = 0;
                    dbus_message_iter_recurse(&val, &arr);
                    while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
                        const char *s = NULL;
                        dbus_message_iter_get_basic(&arr, &s);
                        if (s && *s) {
                            if (used > 0 && used + 2 < sizeof(track->artist)) {
                                memcpy(track->artist + used, ", ", 2);
                                used += 2;
                            }
                            used += (size_t)snprintf(track->artist + used,
                                                     sizeof(track->artist) - used, "%s", s);
                        }
                        dbus_message_iter_next(&arr);
                    }
                } else if (strcmp(key, "mpris:length") == 0) {
                    dbus_int64_t us = 0;
                    if (vtype == DBUS_TYPE_INT64) {
                        dbus_message_iter_get_basic(&val, &us);
                    } else if (vtype == DBUS_TYPE_UINT64) {
                        dbus_uint64_t u = 0;
                        dbus_message_iter_get_basic(&val, &u);
                        us = (dbus_int64_t)u;
                    }
                    if (us > 0) {
                        track->duration = (int)((us + 500000) / 1000000);
                    }
                }
            }
        }
        dbus_message_iter_next(&dict);
    }

    dbus_message_unref(reply);
    return (track->title[0] && track->artist[0]) ? 1 : 0;
}

static int mpris_poll_active(DBusConnection *conn, Track *track) {
    DBusMessage *msg;
    DBusMessage *reply;
    DBusError err;
    DBusMessageIter iter;
    DBusMessageIter arr;
    int found = 0;

    msg = dbus_message_new_method_call("org.freedesktop.DBus",
                                       "/org/freedesktop/DBus",
                                       "org.freedesktop.DBus",
                                       "ListNames");
    if (!msg) {
        return 0;
    }
    dbus_error_init(&err);
    reply = dbus_connection_send_with_reply_and_block(conn, msg, 1500, &err);
    dbus_message_unref(msg);
    if (dbus_error_is_set(&err)) {
        dbus_error_free(&err);
        return 0;
    }
    if (!reply) {
        return 0;
    }
    if (dbus_message_iter_init(reply, &iter) &&
        dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&iter, &arr);
        while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
            const char *name = NULL;
            dbus_message_iter_get_basic(&arr, &name);
            if (name && strncmp(name, MPRIS_PREFIX, strlen(MPRIS_PREFIX)) == 0) {
                if (player_is_playing(conn, name) && read_player_metadata(conn, name, track)) {
                    found = 1;
                    break;
                }
            }
            dbus_message_iter_next(&arr);
        }
    }
    dbus_message_unref(reply);
    return found;
}

static int tracks_equal(const Track *a, const Track *b) {
    return strcmp(a->title, b->title) == 0 && strcmp(a->artist, b->artist) == 0;
}

static int mpris_init(void **state_out, ScrobblerCore *core) {
    MprisState *st = (MprisState *)calloc(1, sizeof(*st));
    Config *cfg = scrobbler_config(core);
    DBusError err;

    if (!st) {
        return -1;
    }
    st->poll_ms = cfg->poll_ms < 1000 ? 1000 : cfg->poll_ms;
    dbus_error_init(&err);
    st->conn = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (dbus_error_is_set(&err) || !st->conn) {
        scrobbler_log("[mpris] D-Bus session connect failed: %s",
                      dbus_error_is_set(&err) ? err.message : "unknown");
        dbus_error_free(&err);
        free(st);
        return -1;
    }
    *state_out = st;
    return 0;
}

static int mpris_run(void *state, ScrobblerCore *core, volatile int *stop) {
    MprisState *st = (MprisState *)state;

    scrobbler_log("[mpris] polling D-Bus MPRIS2 players every %dms", st->poll_ms);
    while (!*stop) {
        Track t;
        time_t now = time(NULL);

        if (mpris_poll_active(st->conn, &t)) {
            if (!st->has_current || !tracks_equal(&st->current, &t)) {
                if (st->has_current && !st->scrobbled_current) {
                    scrobbler_emit_scrobble(core, &st->current, st->started_at,
                                            (int)st->played_sec, 1);
                }
                st->current = t;
                st->has_current = 1;
                st->scrobbled_current = 0;
                st->started_at = now;
                st->played_sec = 0.0;
                st->last_tick = now;
                scrobbler_emit_now_playing(core, &st->current);
            } else {
                if (st->last_tick > 0 && now > st->last_tick) {
                    st->played_sec += (double)(now - st->last_tick);
                }
                st->last_tick = now;

                if (!st->scrobbled_current) {
                    int thresh = st->current.duration > 0 ? st->current.duration / 2 : 120;
                    if (thresh > 240) {
                        thresh = 240;
                    }
                    if (thresh < 30) {
                        thresh = 30;
                    }
                    if ((int)st->played_sec >= thresh) {
                        scrobbler_emit_scrobble(core, &st->current, st->started_at,
                                                (int)st->played_sec, 1);
                        st->scrobbled_current = 1;
                    }
                }
            }
        } else {
            st->last_tick = 0;
        }

        platform_sleep_ms(st->poll_ms);
    }

    if (st->has_current && !st->scrobbled_current) {
        scrobbler_emit_scrobble(core, &st->current, st->started_at, (int)st->played_sec, 1);
    }
    return 0;
}

static void mpris_shutdown(void *state) {
    MprisState *st = (MprisState *)state;
    if (!st) {
        return;
    }
    if (st->conn) {
        dbus_connection_unref(st->conn);
    }
    free(st);
}

const ScrobblerSource scrobbler_source_mpris = {
    "mpris",
    mpris_init,
    mpris_run,
    mpris_shutdown
};
