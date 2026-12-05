#ifndef _WIN32
#error "smtc source is only supported on Windows"
#endif

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define CINTERFACE

#include <windows.h>
#include <initguid.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.foundation.h>
#include <windows.media.control.h>

#include "../core/config.h"
#include "../core/log.h"
#include "../core/module.h"
#include "../core/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 2050c4ee-11a0-57de-aed7-c97c70338245 */
DEFINE_GUID(SCROBBLER_IID_SessionManagerStatics,
            0x2050c4ee, 0x11a0, 0x57de, 0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45);

/* 00000036-0000-0000-c000-000000000046 */
DEFINE_GUID(SCROBBLER_IID_IAsyncInfo,
            0x00000036, 0x0000, 0x0000, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);

typedef __x_ABI_CWindows_CMedia_CControl_CIGlobalSystemMediaTransportControlsSessionManagerStatics SmtcManagerStatics;
typedef __x_ABI_CWindows_CMedia_CControl_CIGlobalSystemMediaTransportControlsSessionManager SmtcManager;
typedef __x_ABI_CWindows_CMedia_CControl_CIGlobalSystemMediaTransportControlsSession SmtcSession;
typedef __x_ABI_CWindows_CMedia_CControl_CIGlobalSystemMediaTransportControlsSessionMediaProperties SmtcMediaProps;
typedef __x_ABI_CWindows_CMedia_CControl_CIGlobalSystemMediaTransportControlsSessionPlaybackInfo SmtcPlaybackInfo;
typedef __x_ABI_CWindows_CMedia_CControl_CIGlobalSystemMediaTransportControlsSessionTimelineProperties SmtcTimeline;
typedef __FIAsyncOperation_1_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSessionManager AsyncManagerOp;
typedef __FIAsyncOperation_1_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSessionMediaProperties AsyncMediaPropsOp;

typedef struct {
    int poll_ms;
    SmtcManager *manager;
    int ro_initialized;
    Track current;
    int has_current;
    int scrobbled_current;
    time_t started_at;
    double played_sec;
    time_t last_tick;
} SmtcState;

static void hstring_to_utf8(HSTRING hs, char *out, size_t cap) {
    UINT32 wlen = 0;
    PCWSTR wstr;

    if (!out || cap == 0) {
        return;
    }
    out[0] = 0;
    if (!hs) {
        return;
    }
    wstr = WindowsGetStringRawBuffer(hs, &wlen);
    if (!wstr || wlen == 0) {
        return;
    }
    WideCharToMultiByte(CP_UTF8, 0, wstr, (int)wlen, out, (int)(cap - 1), NULL, NULL);
    out[cap - 1] = 0;
}

static HRESULT wait_async_info(IUnknown *op, int timeout_ms) {
    IAsyncInfo *info = NULL;
    AsyncStatus status = Started;
    HRESULT hr;
    int waited = 0;

    hr = op->lpVtbl->QueryInterface(op, &SCROBBLER_IID_IAsyncInfo, (void **)&info);
    if (FAILED(hr) || !info) {
        return hr;
    }
    while (waited < timeout_ms) {
        hr = info->lpVtbl->get_Status(info, &status);
        if (FAILED(hr) || status != Started) {
            break;
        }
        Sleep(10);
        waited += 10;
    }
    info->lpVtbl->Release(info);
    if (FAILED(hr)) {
        return hr;
    }
    return (status == Completed) ? S_OK : E_FAIL;
}

static int smtc_get_manager(SmtcManager **out) {
    HSTRING_HEADER header;
    HSTRING class_name = NULL;
    SmtcManagerStatics *statics = NULL;
    AsyncManagerOp *op = NULL;
    HRESULT hr;
    static const WCHAR kClass[] =
        L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";

    hr = WindowsCreateStringReference(kClass, (UINT32)(wcslen(kClass)), &header, &class_name);
    if (FAILED(hr)) {
        return -1;
    }
    hr = RoGetActivationFactory(class_name, &SCROBBLER_IID_SessionManagerStatics, (void **)&statics);
    if (FAILED(hr) || !statics) {
        return -1;
    }
    hr = statics->lpVtbl->RequestAsync(statics, &op);
    statics->lpVtbl->Release(statics);
    if (FAILED(hr) || !op) {
        return -1;
    }
    hr = wait_async_info((IUnknown *)op, 5000);
    if (SUCCEEDED(hr)) {
        hr = op->lpVtbl->GetResults(op, out);
    }
    op->lpVtbl->Release(op);
    return (SUCCEEDED(hr) && *out) ? 0 : -1;
}

static int smtc_poll_track(SmtcManager *manager, Track *track, int *is_playing) {
    SmtcSession *session = NULL;
    SmtcPlaybackInfo *playback = NULL;
    SmtcTimeline *timeline = NULL;
    AsyncMediaPropsOp *op = NULL;
    SmtcMediaProps *props = NULL;
    enum __x_ABI_CWindows_CMedia_CControl_CGlobalSystemMediaTransportControlsSessionPlaybackStatus status;
    HSTRING htitle = NULL;
    HSTRING hartist = NULL;
    HSTRING halbum = NULL;
    HRESULT hr;

    *is_playing = 0;
    memset(track, 0, sizeof(*track));
    snprintf(track->service, sizeof(track->service), "smtc");

    hr = manager->lpVtbl->GetCurrentSession(manager, &session);
    if (FAILED(hr) || !session) {
        return 0;
    }

    hr = session->lpVtbl->GetPlaybackInfo(session, &playback);
    if (SUCCEEDED(hr) && playback) {
        if (SUCCEEDED(playback->lpVtbl->get_PlaybackStatus(playback, &status))) {
            if (status == GlobalSystemMediaTransportControlsSessionPlaybackStatus_Playing) {
                *is_playing = 1;
            }
        }
        playback->lpVtbl->Release(playback);
    }

    if (!*is_playing) {
        session->lpVtbl->Release(session);
        return 0;
    }

    hr = session->lpVtbl->GetTimelineProperties(session, &timeline);
    if (SUCCEEDED(hr) && timeline) {
        struct __x_ABI_CWindows_CFoundation_CTimeSpan start_ts = {0};
        struct __x_ABI_CWindows_CFoundation_CTimeSpan end_ts = {0};
        if (SUCCEEDED(timeline->lpVtbl->get_StartTime(timeline, &start_ts)) &&
            SUCCEEDED(timeline->lpVtbl->get_EndTime(timeline, &end_ts)) &&
            end_ts.Duration > start_ts.Duration) {
            /* TimeSpan is in 100-nanosecond ticks */
            track->duration = (int)((end_ts.Duration - start_ts.Duration) / 10000000LL);
        }
        timeline->lpVtbl->Release(timeline);
    }

    hr = session->lpVtbl->TryGetMediaPropertiesAsync(session, &op);
    session->lpVtbl->Release(session);
    if (FAILED(hr) || !op) {
        return 0;
    }

    hr = wait_async_info((IUnknown *)op, 3000);
    if (SUCCEEDED(hr)) {
        hr = op->lpVtbl->GetResults(op, &props);
    }
    op->lpVtbl->Release(op);
    if (FAILED(hr) || !props) {
        return 0;
    }

    if (SUCCEEDED(props->lpVtbl->get_Title(props, &htitle)) && htitle) {
        hstring_to_utf8(htitle, track->title, sizeof(track->title));
        WindowsDeleteString(htitle);
    }
    if (SUCCEEDED(props->lpVtbl->get_Artist(props, &hartist)) && hartist) {
        hstring_to_utf8(hartist, track->artist, sizeof(track->artist));
        WindowsDeleteString(hartist);
    }
    if (SUCCEEDED(props->lpVtbl->get_AlbumTitle(props, &halbum)) && halbum) {
        hstring_to_utf8(halbum, track->album, sizeof(track->album));
        WindowsDeleteString(halbum);
    }
    props->lpVtbl->Release(props);

    return (track->title[0] && track->artist[0]) ? 1 : 0;
}

static int tracks_equal(const Track *a, const Track *b) {
    return strcmp(a->title, b->title) == 0 && strcmp(a->artist, b->artist) == 0;
}

static int smtc_init(void **state_out, ScrobblerCore *core) {
    SmtcState *st = (SmtcState *)calloc(1, sizeof(*st));
    Config *cfg = scrobbler_config(core);
    HRESULT hr;

    if (!st) {
        return -1;
    }
    st->poll_ms = cfg->poll_ms < 1000 ? 1000 : cfg->poll_ms;
    hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        scrobbler_log("[smtc] RoInitialize failed (0x%08lx)", (unsigned long)hr);
        free(st);
        return -1;
    }
    st->ro_initialized = SUCCEEDED(hr) ? 1 : 0;
    if (smtc_get_manager(&st->manager) != 0) {
        scrobbler_log("[smtc] failed to acquire SMTC SessionManager");
        if (st->ro_initialized) {
            RoUninitialize();
        }
        free(st);
        return -1;
    }
    *state_out = st;
    return 0;
}

static int smtc_run(void *state, ScrobblerCore *core, volatile int *stop) {
    SmtcState *st = (SmtcState *)state;

    scrobbler_log("[smtc] polling Windows media sessions every %dms", st->poll_ms);
    while (!*stop) {
        Track t;
        int playing = 0;
        time_t now = time(NULL);

        if (smtc_poll_track(st->manager, &t, &playing) && playing) {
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
                if (t.duration > 0 && st->current.duration == 0) {
                    st->current.duration = t.duration;
                }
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

static void smtc_shutdown(void *state) {
    SmtcState *st = (SmtcState *)state;
    if (!st) {
        return;
    }
    if (st->manager) {
        st->manager->lpVtbl->Release(st->manager);
    }
    if (st->ro_initialized) {
        RoUninitialize();
    }
    free(st);
}

const ScrobblerSource scrobbler_source_smtc = {
    "smtc",
    smtc_init,
    smtc_run,
    smtc_shutdown
};
