// The panel's ext-workspace-v1 view of the virtual desktops: desktops added, removed and renamed
// elsewhere reach the panel; the panel adds, removes and activates desktops on commit
// (tracker #1017, K7).

#include "harness.h"

#include "ext-workspace-v1-client-protocol.h"
#include "workspace_server.h"

#define MAX_SEEN 32

struct seen_workspace {
    struct ext_workspace_handle_v1 *handle;
    char id[64], name[64];
    bool active, removed;
    uint32_t column, row;
};

struct panel {
    struct seen_workspace workspaces[MAX_SEEN];
    size_t count;
    struct ext_workspace_group_handle_v1 *group;
    uint32_t group_capabilities;
    int done;
};

static struct virtual_desktops *desktops;
static int activations;
static unsigned last_activation;

static void activate(void *data, unsigned index) {
    (void)data;
    activations++;
    last_activation = index;
    virtual_desktops_set_current(desktops, index);
}

static void ws_id(void *data, struct ext_workspace_handle_v1 *handle, const char *id) {
    (void)handle;
    snprintf(((struct seen_workspace *)data)->id, 64, "%s", id);
}

static void ws_name(void *data, struct ext_workspace_handle_v1 *handle, const char *name) {
    (void)handle;
    snprintf(((struct seen_workspace *)data)->name, 64, "%s", name);
}

static void ws_coordinates(void *data, struct ext_workspace_handle_v1 *handle, struct wl_array *coordinates) {
    (void)handle;
    struct seen_workspace *workspace = data;
    if (coordinates->size == 2 * sizeof(uint32_t)) {
        const uint32_t *values = coordinates->data;
        workspace->column = values[0];
        workspace->row = values[1];
    }
}

static void ws_state(void *data, struct ext_workspace_handle_v1 *handle, uint32_t state) {
    (void)handle;
    ((struct seen_workspace *)data)->active = state & EXT_WORKSPACE_HANDLE_V1_STATE_ACTIVE;
}

static void ws_capabilities(void *data, struct ext_workspace_handle_v1 *handle, uint32_t capabilities) {
    (void)data;
    (void)handle;
    CHECK(capabilities & EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE);
    CHECK(capabilities & EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_REMOVE);
}

static void ws_removed(void *data, struct ext_workspace_handle_v1 *handle) {
    (void)handle;
    ((struct seen_workspace *)data)->removed = true;
}

static const struct ext_workspace_handle_v1_listener workspace_listener = {
    .id = ws_id,
    .name = ws_name,
    .coordinates = ws_coordinates,
    .state = ws_state,
    .capabilities = ws_capabilities,
    .removed = ws_removed,
};

static void group_capabilities(void *data, struct ext_workspace_group_handle_v1 *group, uint32_t capabilities) {
    (void)group;
    ((struct panel *)data)->group_capabilities = capabilities;
}

static void group_output_enter(void *data, struct ext_workspace_group_handle_v1 *group, struct wl_output *output) {
    (void)data; (void)group; (void)output;
}

static void group_output_leave(void *data, struct ext_workspace_group_handle_v1 *group, struct wl_output *output) {
    (void)data; (void)group; (void)output;
}

static void group_workspace_enter(void *data, struct ext_workspace_group_handle_v1 *group,
        struct ext_workspace_handle_v1 *workspace) {
    (void)data; (void)group; (void)workspace;
}

static void group_workspace_leave(void *data, struct ext_workspace_group_handle_v1 *group,
        struct ext_workspace_handle_v1 *workspace) {
    (void)data; (void)group; (void)workspace;
}

static void group_removed(void *data, struct ext_workspace_group_handle_v1 *group) {
    (void)data; (void)group;
}

static const struct ext_workspace_group_handle_v1_listener group_listener = {
    .capabilities = group_capabilities,
    .output_enter = group_output_enter,
    .output_leave = group_output_leave,
    .workspace_enter = group_workspace_enter,
    .workspace_leave = group_workspace_leave,
    .removed = group_removed,
};

static void manager_group(void *data, struct ext_workspace_manager_v1 *manager,
        struct ext_workspace_group_handle_v1 *group) {
    (void)manager;
    struct panel *panel = data;
    panel->group = group;
    ext_workspace_group_handle_v1_add_listener(group, &group_listener, panel);
}

static void manager_workspace(void *data, struct ext_workspace_manager_v1 *manager,
        struct ext_workspace_handle_v1 *handle) {
    (void)manager;
    struct panel *panel = data;
    REQUIRE(panel->count < MAX_SEEN);
    struct seen_workspace *workspace = &panel->workspaces[panel->count++];
    workspace->handle = handle;
    ext_workspace_handle_v1_add_listener(handle, &workspace_listener, workspace);
}

static void manager_done(void *data, struct ext_workspace_manager_v1 *manager) {
    (void)manager;
    ((struct panel *)data)->done++;
}

static void manager_finished(void *data, struct ext_workspace_manager_v1 *manager) {
    (void)data;
    (void)manager;
}

static const struct ext_workspace_manager_v1_listener manager_listener = {
    .workspace_group = manager_group,
    .workspace = manager_workspace,
    .done = manager_done,
    .finished = manager_finished,
};

// The panel's live workspaces in the order they were announced, which is not desktop order
// once a desktop is inserted; find by id.
static struct seen_workspace *find(struct panel *panel, const char *id) {
    for (size_t i = 0; i < panel->count; i++) {
        if (!panel->workspaces[i].removed && !strcmp(panel->workspaces[i].id, id)) return &panel->workspaces[i];
    }
    return NULL;
}

static size_t live(const struct panel *panel) {
    size_t n = 0;
    for (size_t i = 0; i < panel->count; i++) n += !panel->workspaces[i].removed;
    return n;
}

// Every desktop is shown once, with its name and place, and only the current one is active.
static void check_matches(struct panel *panel) {
    CHECK(live(panel) == virtual_desktops_count(desktops));
    const unsigned columns = virtual_desktops_columns(desktops);
    for (unsigned i = 0; i < virtual_desktops_count(desktops); i++) {
        struct seen_workspace *workspace = find(panel, virtual_desktops_id(desktops, i));
        CHECK(workspace != NULL);
        if (!workspace) continue;
        CHECK(!strcmp(workspace->name, virtual_desktops_name(desktops, i)));
        CHECK(workspace->column == i % columns && workspace->row == i / columns);
        CHECK(workspace->active == (i == virtual_desktops_current(desktops)));
    }
}

int main(void) {
    harness_start();
    desktops = virtual_desktops_create(NULL);
    REQUIRE(desktops);
    REQUIRE(virtual_desktops_insert(desktops, 1, "Work") == 1);
    struct workspace_server *server = workspace_server_create(harness_display, desktops, activate, NULL);
    REQUIRE(server);

    struct wl_client *panel_side = NULL;
    struct harness_client *client = harness_connect(&panel_side);
    workspace_server_authorize(server, panel_side);
    struct ext_workspace_manager_v1 *manager = harness_bind(client, &ext_workspace_manager_v1_interface, 1);
    REQUIRE(manager);
    struct panel panel = {0};
    ext_workspace_manager_v1_add_listener(manager, &manager_listener, &panel);
    harness_pump();

    // The desktops as they are, in one group that can create desktops.
    CHECK(panel.group != NULL && panel.done >= 1);
    CHECK(panel.group_capabilities & EXT_WORKSPACE_GROUP_HANDLE_V1_GROUP_CAPABILITIES_CREATE_WORKSPACE);
    CHECK(panel.count == 2);
    check_matches(&panel);

    // Added elsewhere (KDE's settings page over D-Bus): the panel sees it at once.
    int done = panel.done;
    REQUIRE(virtual_desktops_insert(desktops, 1, "Chat") == 1);
    harness_pump();
    CHECK(panel.done > done && panel.count == 3);
    check_matches(&panel);

    // Rows lay desktops out in a grid.
    CHECK(virtual_desktops_set_rows(desktops, 2));
    harness_pump();
    check_matches(&panel);

    // The panel adds one at the end on commit, not before.
    ext_workspace_group_handle_v1_create_workspace(panel.group, "Music");
    harness_pump();
    CHECK(virtual_desktops_count(desktops) == 3);
    ext_workspace_manager_v1_commit(manager);
    harness_pump();
    CHECK(virtual_desktops_count(desktops) == 4 && !strcmp(virtual_desktops_name(desktops, 3), "Music"));
    check_matches(&panel);

    // The panel activates a desktop: the compositor decides.
    struct seen_workspace *music = find(&panel, virtual_desktops_id(desktops, 3));
    REQUIRE(music);
    ext_workspace_handle_v1_activate(music->handle);
    ext_workspace_manager_v1_commit(manager);
    harness_pump();
    CHECK(activations == 1 && last_activation == 3);
    check_matches(&panel);

    // The panel removes the current desktop: it is announced as removed, and the last one left
    // becomes current.
    char music_id[64];
    snprintf(music_id, sizeof(music_id), "%s", music->id);
    ext_workspace_handle_v1_remove(music->handle);
    ext_workspace_manager_v1_commit(manager);
    harness_pump();
    CHECK(virtual_desktops_find(desktops, music_id) == -1);
    CHECK(music->removed);
    CHECK(virtual_desktops_current(desktops) == 2);
    ext_workspace_handle_v1_destroy(music->handle);
    check_matches(&panel);

    // Renamed and removed elsewhere.
    CHECK(virtual_desktops_rename(desktops, 0, "Home"));
    CHECK(virtual_desktops_remove(desktops, 1));
    harness_pump();
    check_matches(&panel);

    ext_workspace_manager_v1_stop(manager);
    harness_pump();
    workspace_server_destroy(server);
    virtual_desktops_destroy(desktops);
    return harness_finish("workspace server");
}
