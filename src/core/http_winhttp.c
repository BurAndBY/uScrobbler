#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>

#include "http.h"
#include "buf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct HttpClient {
    HINTERNET session;
};

static wchar_t *utf8_to_wide(const char *s) {
    int n;
    wchar_t *out;

    if (!s) {
        return NULL;
    }
    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) {
        return NULL;
    }
    out = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (!out) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, out, n) <= 0) {
        free(out);
        return NULL;
    }
    return out;
}

int http_init(HttpClient **out, const char *ca_path) {
    HttpClient *client;
    wchar_t *ua;

    (void)ca_path;
    ua = utf8_to_wide(SCROBBLER_USER_AGENT);
    if (!ua) {
        return -1;
    }
    client = (HttpClient *)calloc(1, sizeof(*client));
    if (!client) {
        free(ua);
        return -1;
    }
    client->session = WinHttpOpen(ua,
                                  WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS,
                                  0);
    free(ua);
    if (!client->session) {
        free(client);
        return -1;
    }
    WinHttpSetTimeouts(client->session, 10000, 10000, 20000, 20000);
    *out = client;
    return 0;
}

void http_free(HttpClient *client) {
    if (!client) {
        return;
    }
    if (client->session) {
        WinHttpCloseHandle(client->session);
    }
    free(client);
}

int http_request(HttpClient *client,
                 const char *method,
                 const char *url,
                 const HttpHeader *headers,
                 size_t nheaders,
                 const char *body,
                 size_t body_len,
                 Buf *response_out,
                 int *status_out) {
    URL_COMPONENTS uc;
    wchar_t host[256];
    wchar_t path[1024];
    wchar_t *wurl = NULL;
    wchar_t *wmethod = NULL;
    HINTERNET hconnect = NULL;
    HINTERNET hreq = NULL;
    DWORD flags = 0;
    DWORD status = 0;
    DWORD status_size = sizeof(status);
    size_t i;
    int ok = -1;

    *status_out = 0;
    buf_init(response_out);

    if (!client || !client->session || !url || !method) {
        return -1;
    }

    wurl = utf8_to_wide(url);
    wmethod = utf8_to_wide(method);
    if (!wurl || !wmethod) {
        goto done;
    }

    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)(sizeof(host) / sizeof(host[0]));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)(sizeof(path) / sizeof(path[0]));
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        goto done;
    }
    if (uc.nScheme == INTERNET_SCHEME_HTTPS) {
        flags |= WINHTTP_FLAG_SECURE;
    }

    hconnect = WinHttpConnect(client->session, host, uc.nPort, 0);
    if (!hconnect) {
        goto done;
    }

    hreq = WinHttpOpenRequest(hconnect, wmethod, path, NULL,
                              WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hreq) {
        goto done;
    }

    WinHttpAddRequestHeaders(hreq, L"Accept: application/json\r\n", (DWORD)-1,
                             WINHTTP_ADDREQ_FLAG_ADD);

    for (i = 0; i < nheaders; i++) {
        Buf line;
        wchar_t *wline;

        if (!headers[i].name || !headers[i].value) {
            continue;
        }
        buf_init(&line);
        if (buf_addf(&line, "%s: %s\r\n", headers[i].name, headers[i].value) == 0) {
            wline = utf8_to_wide(line.data);
            if (wline) {
                WinHttpAddRequestHeaders(hreq, wline, (DWORD)-1,
                                         WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
                free(wline);
            }
        }
        buf_free(&line);
    }

    if (!WinHttpSendRequest(hreq,
                            WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            (LPVOID)(body && body_len > 0 ? body : WINHTTP_NO_REQUEST_DATA),
                            (DWORD)body_len,
                            (DWORD)body_len,
                            0)) {
        goto done;
    }
    if (!WinHttpReceiveResponse(hreq, NULL)) {
        goto done;
    }
    if (!WinHttpQueryHeaders(hreq,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             &status, &status_size, WINHTTP_NO_HEADER_INDEX)) {
        goto done;
    }

    for (;;) {
        DWORD avail = 0;
        DWORD read_now = 0;
        char chunk[8192];

        if (!WinHttpQueryDataAvailable(hreq, &avail)) {
            goto done;
        }
        if (avail == 0) {
            break;
        }
        if (avail > sizeof(chunk)) {
            avail = sizeof(chunk);
        }
        if (!WinHttpReadData(hreq, chunk, avail, &read_now)) {
            goto done;
        }
        if (read_now == 0) {
            break;
        }
        if (buf_add(response_out, chunk, (size_t)read_now) != 0 ||
            response_out->len > SCROBBLER_RESPONSE_LIMIT) {
            goto done;
        }
    }

    if (!response_out->data) {
        if (buf_adds(response_out, "") != 0) {
            goto done;
        }
    }
    *status_out = (int)status;
    ok = 0;

done:
    if (ok != 0) {
        buf_free(response_out);
    }
    if (hreq) {
        WinHttpCloseHandle(hreq);
    }
    if (hconnect) {
        WinHttpCloseHandle(hconnect);
    }
    free(wurl);
    free(wmethod);
    return ok;
}
