#ifndef MYTOP_WORKSPACE_SERVER_H
#define MYTOP_WORKSPACE_SERVER_H

#include <wayland-server-core.h>

#include "virtual_desktops.h"

struct wlr_output;
struct workspace_server;

typedef void (*workspace_activate_func)(void *data, unsigned index);

// ext-workspace-v1 for the private panel connection only: one group holding Lavender's virtual
// desktops in order, kept in step with `desktops` (added, removed, renamed, laid out in rows,
// switched). The panel may activate a desktop (through `activate`, which the compositor may
// refuse), add one at the end (create_workspace) and remove one (remove), as KDE's pager does
// through KWin (tracker #1017, K7). Requests take effect on commit, as the protocol says.
struct workspace_server *workspace_server_create(struct wl_display *display, struct virtual_desktops *desktops,
    workspace_activate_func activate, void *data);
void workspace_server_destroy(struct workspace_server *server);
struct wl_global *workspace_server_global(const struct workspace_server *server);
void workspace_server_authorize(struct workspace_server *server, struct wl_client *client);
void workspace_server_add_output(struct workspace_server *server, struct wlr_output *output);

#endif
