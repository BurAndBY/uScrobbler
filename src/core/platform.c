#ifndef _WIN32
#define _GNU_SOURCE
#endif

#include "platform.h"

#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static volatile int *g_stop_ptr = NULL;

static void handle_signal(int sig) {
    (void)sig;
    if (g_stop_ptr) {
        *g_stop_ptr = 1;
    }
}

#ifdef _WIN32
static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    (void)ctrl_type;
    if (g_stop_ptr) {
        *g_stop_ptr = 1;
    }
    return TRUE;
}
#endif

void platform_install_signals(volatile int *stop_flag) {
    g_stop_ptr = stop_flag;
#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);
#else
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);
#endif
}

void platform_sleep_ms(int ms) {
    if (ms <= 0) {
        return;
    }
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

void platform_gmtime(time_t t, struct tm *out) {
    memset(out, 0, sizeof(*out));
#ifdef _WIN32
    gmtime_s(out, &t);
#else
    gmtime_r(&t, out);
#endif
}

time_t platform_timegm(struct tm *tm) {
#ifdef _WIN32
    return _mkgmtime(tm);
#else
    return timegm(tm);
#endif
}

int platform_strcasecmp(const char *a, const char *b) {
#ifdef _WIN32
    return _stricmp(a, b);
#else
    return strcasecmp(a, b);
#endif
}

int platform_strncasecmp(const char *a, const char *b, size_t n) {
#ifdef _WIN32
    return _strnicmp(a, b, n);
#else
    return strncasecmp(a, b, n);
#endif
}

const char *platform_strcasestr(const char *haystack, const char *needle) {
    size_t nlen;
    if (!haystack || !needle) {
        return NULL;
    }
    nlen = strlen(needle);
    if (nlen == 0) {
        return haystack;
    }
    for (; *haystack; haystack++) {
        if (tolower((unsigned char)*haystack) == tolower((unsigned char)*needle)) {
            if (platform_strncasecmp(haystack, needle, nlen) == 0) {
                return haystack;
            }
        }
    }
    return NULL;
}

void platform_chmod_600(const char *path) {
#ifdef _WIN32
    (void)path;
#else
    chmod(path, 0600);
#endif
}

int platform_unlink(const char *path) {
#ifdef _WIN32
    return _unlink(path);
#else
    return unlink(path);
#endif
}

char *platform_read_file(const char *path, size_t max_bytes) {
    FILE *f;
    long n;
    char *data;

    f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    n = ftell(f);
    if (n < 0 || (size_t)n > max_bytes) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    data = (char *)malloc((size_t)n + 1);
    if (!data) {
        fclose(f);
        return NULL;
    }
    if (n > 0 && fread(data, 1, (size_t)n, f) != (size_t)n) {
        free(data);
        fclose(f);
        return NULL;
    }
    data[n] = 0;
    fclose(f);
    return data;
}
