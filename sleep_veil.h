#ifndef MYTOP_SLEEP_VEIL_H
#define MYTOP_SLEEP_VEIL_H

#include <stdbool.h>

struct server;

/* Internal compositor-thread entry points for an authenticated sleep coordinator. */
bool sleep_veil_begin(struct server *server);
bool sleep_veil_ready(struct server *server);
void sleep_veil_end(struct server *server);

#endif
