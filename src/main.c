#include "core/scrobbler.h"

#include <stdio.h>
#include <string.h>

#ifdef SCROBBLER_ENABLE_SOURCE_YANDEX
#define DEFAULT_CONFIG_PATH "/data/quasar/scrobbler/config.json"
#else
#define DEFAULT_CONFIG_PATH "config.json"
#endif

static void usage(const char *argv0) {
    fprintf(stderr,
            "usage: %s [-config PATH] [-dry-run] [-list] [-auth [CLIENT] ...]\n",
            argv0);
}

int main(int argc, char **argv) {
    const char *config_path = DEFAULT_CONFIG_PATH;
    const char *auth_client = NULL;
    int dry_run = 0;
    int auth = 0;
    int i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-config") && i + 1 < argc) {
            config_path = argv[++i];
        } else if (!strcmp(argv[i], "-dry-run")) {
            dry_run = 1;
        } else if (!strcmp(argv[i], "-list")) {
            scrobbler_print_modules();
            return 0;
        } else if (!strcmp(argv[i], "-auth")) {
            auth = 1;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                auth_client = argv[++i];
            }
            break;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    if (auth) {
        int rem_argc = argc - (i + 1);
        char **rem_argv = (rem_argc > 0) ? (argv + i + 1) : NULL;
        return scrobbler_run_auth(config_path, auth_client, rem_argc, rem_argv) == 0 ? 0 : 1;
    }

    return scrobbler_run(config_path, dry_run) == 0 ? 0 : 1;
}
