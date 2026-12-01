#ifndef MYTOP_WORKSPACE_SERVER_H
#define MYTOP_WORKSPACE_SERVER_H

#include <wayland-server-core.h>

struct wlr_output;
struct workspace_server;

typedef void (*workspace_activate_func)(void *data, unsigned index);

struct workspace_server *workspace_server_create(struct wl_display *display, unsigned count,
    workspace_activate_func activate, void *data);
void workspace_server_destroy(struct workspace_server *server);
struct wl_global *workspace_server_global(const struct workspace_server *server);
void workspace_server_authorize(struct workspace_server *server, struct wl_client *client);
void workspace_server_add_output(struct workspace_server *server, struct wlr_output *output);
void workspace_server_set_active(struct workspace_server *server, unsigned index);

#endif
