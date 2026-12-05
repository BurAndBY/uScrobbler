#define _GNU_SOURCE

#include "http.h"
#include "buf.h"
#include "platform.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

/*
 * Direct OpenSSL 1.1+ ABI declarations so cross-compilation against minimal
 * embedded sysroots (e.g. ARM-32 glibc 2.4 / Yandex Station Mini) needs only
 * libssl.so.1.1 + libcrypto.so.1.1 without OpenSSL dev headers.
 */
typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st SSL;
typedef struct ssl_method_st SSL_METHOD;
typedef struct x509_verify_param_st X509_VERIFY_PARAM;

extern const SSL_METHOD *TLS_client_method(void);
extern SSL_CTX *SSL_CTX_new(const SSL_METHOD *);
extern void SSL_CTX_free(SSL_CTX *);
extern void SSL_CTX_set_verify(SSL_CTX *, int, int (*)(int, void *));
extern int SSL_CTX_load_verify_locations(SSL_CTX *, const char *, const char *);
extern int SSL_CTX_set_default_verify_paths(SSL_CTX *);
extern SSL *SSL_new(SSL_CTX *);
extern void SSL_free(SSL *);
extern int SSL_set_fd(SSL *, int);
extern void SSL_set_connect_state(SSL *);
extern long SSL_ctrl(SSL *, int, long, void *);
extern X509_VERIFY_PARAM *SSL_get0_param(SSL *);
extern int X509_VERIFY_PARAM_set1_host(X509_VERIFY_PARAM *, const char *, size_t);
extern int SSL_connect(SSL *);
extern int SSL_write(SSL *, const void *, int);
extern int SSL_read(SSL *, void *, int);
extern int SSL_get_error(SSL *, int);
extern long SSL_get_verify_result(SSL *);

#define SSL_VERIFY_PEER 1
#define SSL_ERROR_WANT_READ 2
#define SSL_ERROR_WANT_WRITE 3
#define SSL_ERROR_ZERO_RETURN 6
#define SSL_CTRL_SET_TLSEXT_HOSTNAME 55

struct HttpClient {
    SSL_CTX *ssl_ctx;
};

static int parse_url(const char *url, char *host, size_t hostcap,
                     char *path, size_t pathcap, int *port) {
    const char *p;
    const char *slash;
    const char *colon;
    size_t n;

    if (!url || strncmp(url, "https://", 8) != 0) {
        return -1;
    }
    p = url + 8;
    slash = strchr(p, '/');
    if (!slash) {
        slash = p + strlen(p);
    }
    colon = (const char *)memchr(p, ':', (size_t)(slash - p));
    n = colon ? (size_t)(colon - p) : (size_t)(slash - p);
    if (n == 0 || n >= hostcap) {
        return -1;
    }
    memcpy(host, p, n);
    host[n] = 0;
    *port = 443;
    if (colon) {
        *port = atoi(colon + 1);
        if (*port <= 0 || *port > 65535) {
            return -1;
        }
    }
    if (*slash) {
        n = strlen(slash);
        if (n >= pathcap) {
            return -1;
        }
        memcpy(path, slash, n + 1);
    } else {
        if (pathcap < 2) {
            return -1;
        }
        strcpy(path, "/");
    }
    return 0;
}

static int connect_tcp(const char *host, int port) {
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    char service[16];
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(service, sizeof(service), "%d", port);
    if (getaddrinfo(host, service, &hints, &res) != 0) {
        return -1;
    }
    for (ai = res; ai; ai = ai->ai_next) {
        int rc;
        int flags;
        struct pollfd pfd;
        struct timeval tv;

        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            continue;
        }
        flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0) {
            flags = 0;
        }
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            int err = 0;
            socklen_t errlen = sizeof(err);
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            rc = poll(&pfd, 1, 10000);
            if (rc > 0) {
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen) != 0) {
                    err = errno;
                }
                if (err == 0) {
                    rc = 0;
                } else {
                    errno = err;
                    rc = -1;
                }
            } else {
                rc = -1;
            }
        }
        if (rc == 0) {
            fcntl(fd, F_SETFL, flags);
            tv.tv_sec = 20;
            tv.tv_usec = 0;
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            freeaddrinfo(res);
            return fd;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return -1;
}

static int sock_write_all(SSL *ssl, const char *data, size_t len) {
    size_t off = 0;

    while (off < len) {
        int n = SSL_write(ssl, data + off, (int)(len - off));
        if (n <= 0) {
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

static int dechunk(const char *body, size_t len, Buf *out) {
    size_t pos = 0;

    while (pos < len) {
        const char *line = body + pos;
        const char *nl = (const char *)memchr(line, '\n', len - pos);
        char *end = NULL;
        unsigned long size;

        if (!nl) {
            return -1;
        }
        size = strtoul(line, &end, 16);
        if (end == line) {
            return -1;
        }
        pos = (size_t)(nl - body) + 1;
        if (size == 0) {
            return 0;
        }
        if (size > len - pos) {
            return -1;
        }
        if (buf_add(out, body + pos, size) != 0) {
            return -1;
        }
        pos += size;
        while (pos < len && body[pos] != '\n') {
            pos++;
        }
        if (pos < len) {
            pos++;
        }
    }
    return 0;
}

int http_init(HttpClient **out, const char *ca_path) {
    HttpClient *client;
    SSL_CTX *ctx;

    ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) {
        return -1;
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    if (ca_path && *ca_path && access(ca_path, R_OK) == 0) {
        if (SSL_CTX_load_verify_locations(ctx, ca_path, NULL) != 1) {
            SSL_CTX_free(ctx);
            return -1;
        }
    } else if (SSL_CTX_set_default_verify_paths(ctx) != 1) {
        SSL_CTX_free(ctx);
        return -1;
    }

    client = (HttpClient *)calloc(1, sizeof(*client));
    if (!client) {
        SSL_CTX_free(ctx);
        return -1;
    }
    client->ssl_ctx = ctx;
    *out = client;
    return 0;
}

void http_free(HttpClient *client) {
    if (!client) {
        return;
    }
    if (client->ssl_ctx) {
        SSL_CTX_free(client->ssl_ctx);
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
    char host[256];
    char path[1024];
    int port;
    int fd;
    SSL *ssl;
    Buf req;
    Buf raw;
    char tmp[8192];
    char *header_end;
    char *hdr_copy;
    size_t header_len;
    size_t i;
    int chunked = 0;
    long content_length = -1;
    int status = 0;
    int ok = -1;

    *status_out = 0;
    buf_init(&req);
    buf_init(&raw);
    buf_init(response_out);

    if (!client || !client->ssl_ctx) {
        return -1;
    }
    if (parse_url(url, host, sizeof(host), path, sizeof(path), &port) != 0) {
        return -1;
    }
    fd = connect_tcp(host, port);
    if (fd < 0) {
        return -1;
    }
    ssl = SSL_new(client->ssl_ctx);
    if (!ssl) {
        close(fd);
        return -1;
    }
    SSL_set_fd(ssl, fd);
    SSL_set_connect_state(ssl);
    SSL_ctrl(ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME, 0, host);
    X509_VERIFY_PARAM_set1_host(SSL_get0_param(ssl), host, 0);
    if (SSL_connect(ssl) <= 0) {
        SSL_free(ssl);
        close(fd);
        return -1;
    }
    if (SSL_get_verify_result(ssl) != 0) {
        SSL_free(ssl);
        close(fd);
        return -1;
    }

    if (buf_addf(&req,
                 "%s %s HTTP/1.1\r\n"
                 "Host: %s\r\n"
                 "User-Agent: %s\r\n"
                 "Accept: application/json\r\n"
                 "Connection: close\r\n",
                 method, path, host, SCROBBLER_USER_AGENT) != 0) {
        goto done;
    }
    for (i = 0; i < nheaders; i++) {
        if (headers[i].name && headers[i].value) {
            if (buf_addf(&req, "%s: %s\r\n", headers[i].name, headers[i].value) != 0) {
                goto done;
            }
        }
    }
    if (body && body_len > 0) {
        if (buf_addf(&req, "Content-Length: %zu\r\n", body_len) != 0) {
            goto done;
        }
    }
    if (buf_adds(&req, "\r\n") != 0) {
        goto done;
    }
    if (body && body_len > 0 && buf_add(&req, body, body_len) != 0) {
        goto done;
    }
    if (sock_write_all(ssl, req.data, req.len) != 0) {
        goto done;
    }

    for (;;) {
        int n = SSL_read(ssl, tmp, sizeof(tmp));
        if (n > 0) {
            if (buf_add(&raw, tmp, (size_t)n) != 0 || raw.len > SCROBBLER_RESPONSE_LIMIT) {
                goto done;
            }
            continue;
        }
        if (n == 0) {
            break;
        }
        {
            int err = SSL_get_error(ssl, n);
            if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                continue;
            }
            if (err == SSL_ERROR_ZERO_RETURN) {
                break;
            }
        }
        goto done;
    }

    if (!raw.data) {
        if (buf_adds(&raw, "") != 0) {
            goto done;
        }
    }
    header_end = strstr(raw.data, "\r\n\r\n");
    if (!header_end) {
        goto done;
    }
    header_len = (size_t)(header_end - raw.data) + 4;
    hdr_copy = (char *)malloc(header_len + 1);
    if (!hdr_copy) {
        goto done;
    }
    memcpy(hdr_copy, raw.data, header_len);
    hdr_copy[header_len] = 0;
    sscanf(hdr_copy, "HTTP/%*s %d", &status);
    {
        char *line = hdr_copy;
        while (line && *line) {
            char *nl = strstr(line, "\r\n");
            if (!nl) {
                break;
            }
            *nl = 0;
            if (!platform_strncasecmp(line, "Transfer-Encoding:", 18)) {
                if (platform_strcasestr(line + 18, "chunked")) {
                    chunked = 1;
                }
            } else if (!platform_strncasecmp(line, "Content-Length:", 15)) {
                content_length = strtol(line + 15, NULL, 10);
            }
            line = nl + 2;
        }
    }
    {
        const char *body_start = raw.data + header_len;
        size_t resp_body_len = raw.len - header_len;
        if (chunked) {
            if (dechunk(body_start, resp_body_len, response_out) != 0) {
                free(hdr_copy);
                goto done;
            }
        } else {
            if (content_length >= 0 && (size_t)content_length < resp_body_len) {
                resp_body_len = (size_t)content_length;
            }
            if (buf_add(response_out, body_start, resp_body_len) != 0) {
                free(hdr_copy);
                goto done;
            }
        }
    }
    free(hdr_copy);
    *status_out = status;
    ok = 0;

done:
    if (ok != 0) {
        buf_free(response_out);
    }
    SSL_free(ssl);
    close(fd);
    buf_free(&req);
    buf_free(&raw);
    return ok;
}
