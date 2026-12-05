#ifndef SCROBBLER_CORE_SCROBBLER_H
#define SCROBBLER_CORE_SCROBBLER_H

#include "config.h"
#include "module.h"

int scrobbler_run(const char *config_path, int force_dry_run);
int scrobbler_run_auth(const char *config_path, const char *client_name,
                       int argc, char **argv);
void scrobbler_print_modules(void);

#endif /* SCROBBLER_CORE_SCROBBLER_H */
