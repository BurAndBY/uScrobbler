#include "log.h"
#include "platform.h"

#include <stdarg.h>
#include <stdio.h>
#include <time.h>

void scrobbler_log(const char *fmt, ...) {
    char stamp[32];
    time_t now = time(NULL);
    struct tm tm;
    va_list ap;

    platform_gmtime(now, &tm);
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &tm);
    fprintf(stderr, "scrobbler: %s ", stamp);

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}
