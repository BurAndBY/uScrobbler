#ifndef SCROBBLER_CORE_HTTP_H
#define SCROBBLER_CORE_HTTP_H

#include "types.h"

typedef struct HttpClient HttpClient;

typedef struct {
    const char *name;
    const char *value;
} HttpHeader;

int http_init(HttpClient **out, const char *ca_path);
void http_free(HttpClient *client);

int http_request(HttpClient *client,
                 const char *method,
                 const char *url,
                 const HttpHeader *headers,
                 size_t nheaders,
                 const char *body,
                 size_t body_len,
                 Buf *response_out,
                 int *status_out);

#endif /* SCROBBLER_CORE_HTTP_H */
