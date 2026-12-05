#ifndef SCROBBLER_CORE_PLATFORM_H
#define SCROBBLER_CORE_PLATFORM_H

#include <stddef.h>
#include <time.h>

void platform_sleep_ms(int ms);
void platform_gmtime(time_t t, struct tm *out);
time_t platform_timegm(struct tm *tm);
int platform_strcasecmp(const char *a, const char *b);
int platform_strncasecmp(const char *a, const char *b, size_t n);
const char *platform_strcasestr(const char *haystack, const char *needle);
void platform_install_signals(volatile int *stop_flag);
void platform_chmod_600(const char *path);
int platform_unlink(const char *path);
char *platform_read_file(const char *path, size_t max_bytes);

#endif /* SCROBBLER_CORE_PLATFORM_H */
