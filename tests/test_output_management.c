// Protocol tests for kde_output_device_registry_v2, kde_output_device_v2 and
// kde_output_management_v2. They run a real wl_display with wlroots' headless
// backend and talk to it through libwayland-client in the same process, so no
// GPU, seat or compositor session is needed.

#ifndef WLR_USE_UNSTABLE
#define WLR_USE_UNSTABLE
#endif

#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <wayland-client.h>
#include <wayland-server-core.h>

#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/interfaces/wlr_output.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/util/log.h>

#include "kde-output-device-v2-client-protocol.h"
#include "kde-output-management-v2-client-protocol.h"
#include "output_management.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

#define REQUIRE(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: required check failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1); \
        } \
    } while (0)

// ------------------------------------------------------------ fake output

// A connector with several fixed modes and adaptive sync, which the headless
// backend cannot provide. It never renders, so it needs no allocator.
struct fake_output {
    struct wlr_output wlr;
    struct wlr_output_mode modes[3];
};

static bool fake_fail_commits;

static bool fake_test(struct wlr_output *output, const struct wlr_output_state *state) {
    (void)output;
    (void)state;
    return true;
}

static bool fake_commit(struct wlr_output *output, const struct wlr_output_state *state) {
    if (fake_fail_commits) {
        return false;
    }
    // Backends report adaptive sync themselves, wlroots does not track it.
    if (state->committed & WLR_OUTPUT_STATE_ADAPTIVE_SYNC_ENABLED) {
        output->adaptive_sync_status = state->adaptive_sync_enabled
            ? WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED : WLR_OUTPUT_ADAPTIVE_SYNC_DISABLED;
    }
    return true;
}

static void fake_destroy(struct wlr_output *output) {
    struct fake_output *fake = wl_container_of(output, fake, wlr);
    wlr_output_finish(output);
    free(fake);
}

static const struct wlr_output_impl fake_impl = {
    .test = fake_test,
    .commit = fake_commit,
    .destroy = fake_destroy,
};

// ------------------------------------------------------------ the server

#define MAX_OUTPUTS 8

struct fixture {
    struct wl_display *display;
    struct wl_event_loop *loop;
    struct wlr_backend *backend;
    struct wlr_output_layout *layout;
    struct output_management *management;
    struct wl_client *write_client, *read_client;
    bool locked;
    struct wlr_output *attach_fails_for;
    struct wlr_output *outputs[MAX_OUTPUTS];
    int priorities[MAX_OUTPUTS];
    size_t output_count;
    int applied_count;
    int next_x;
    struct wlr_output *rotatable;      // the one output that offers automatic rotation
    uint32_t auto_rotate;
    int auto_rotate_sets;
};

static struct fixture fixture;

static size_t output_slot(struct fixture *f, struct wlr_output *output) {
    for (size_t i = 0; i < f->output_count; i++) {
        if (f->outputs[i] == output) {
            return i;
        }
    }
    return MAX_OUTPUTS;
}

static enum output_management_tier host_tier(void *data, const struct wl_client *client) {
    struct fixture *f = data;
    if (client == f->write_client) {
        return OUTPUT_MANAGEMENT_WRITE;
    }
    if (client == f->read_client) {
        return OUTPUT_MANAGEMENT_READ;
    }
    return OUTPUT_MANAGEMENT_NONE;
}

static bool host_busy(void *data) {
    struct fixture *f = data;
    return f->locked;
}

static int host_get_priority(void *data, struct wlr_output *output) {
    struct fixture *f = data;
    size_t slot = output_slot(f, output);
    return slot < MAX_OUTPUTS ? f->priorities[slot] : 0;
}

static void host_set_priority(void *data, struct wlr_output *output, int priority) {
    struct fixture *f = data;
    size_t slot = output_slot(f, output);
    if (slot < MAX_OUTPUTS) {
        f->priorities[slot] = priority;
    }
}

static bool host_attach(void *data, struct wlr_output *output, int x, int y) {
    struct fixture *f = data;
    if (output == f->attach_fails_for) {
        return false;
    }
    return wlr_output_layout_add(f->layout, output, x, y) != NULL;
}

static void host_detach(void *data, struct wlr_output *output) {
    struct fixture *f = data;
    wlr_output_layout_remove(f->layout, output);
}

static bool host_can_auto_rotate(void *data, struct wlr_output *output) {
    struct fixture *f = data;
    return output == f->rotatable;
}

static uint32_t host_get_auto_rotate(void *data, struct wlr_output *output) {
    struct fixture *f = data;
    return output == f->rotatable ? f->auto_rotate : 0;
}

static void host_set_auto_rotate(void *data, struct wlr_output *output, uint32_t policy) {
    struct fixture *f = data;
    if (output == f->rotatable) {
        f->auto_rotate = policy;
        f->auto_rotate_sets++;
    }
}

static void host_applied(void *data, struct wlr_output *output) {
    struct fixture *f = data;
    (void)output;
    f->applied_count++;
}

static void register_output(struct fixture *f, struct wlr_output *output, int width) {
    REQUIRE(f->output_count < MAX_OUTPUTS);
    size_t slot = f->output_count++;
    f->outputs[slot] = output;
    f->priorities[slot] = (int)slot + 1;
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, true);
    REQUIRE(wlr_output_commit_state(output, &state));
    wlr_output_state_finish(&state);
    REQUIRE(wlr_output_layout_add(f->layout, output, f->next_x, 0) != NULL);
    f->next_x += width;
    output_management_add_output(f->management, output);
}

static struct wlr_output *add_headless_output(struct fixture *f, int width, int height) {
    struct wlr_output *output = wlr_headless_add_output(f->backend, width, height);
    REQUIRE(output != NULL);
    register_output(f, output, width);
    return output;
}

static struct wlr_output *add_fake_output(struct fixture *f, const char *name) {
    struct fake_output *fake = calloc(1, sizeof(*fake));
    REQUIRE(fake != NULL);
    wlr_output_init(&fake->wlr, f->backend, &fake_impl, f->loop, NULL);
    wlr_output_set_name(&fake->wlr, name);
    fake->modes[0] = (struct wlr_output_mode){.width = 1920, .height = 1080, .refresh = 60000, .preferred = true};
    fake->modes[1] = (struct wlr_output_mode){.width = 1920, .height = 1080, .refresh = 144000};
    fake->modes[2] = (struct wlr_output_mode){.width = 2560, .height = 1440, .refresh = 60000};
    for (size_t i = 0; i < 3; i++) {
        wl_list_insert(fake->wlr.modes.prev, &fake->modes[i].link);
    }
    fake->wlr.adaptive_sync_supported = true;
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_mode(&state, &fake->modes[0]);
    wlr_output_state_set_enabled(&state, true);
    REQUIRE(wlr_output_commit_state(&fake->wlr, &state));
    wlr_output_state_finish(&state);
    size_t slot = f->output_count++;
    REQUIRE(slot < MAX_OUTPUTS);
    f->outputs[slot] = &fake->wlr;
    f->priorities[slot] = (int)slot + 1;
    REQUIRE(wlr_output_layout_add(f->layout, &fake->wlr, f->next_x, 0) != NULL);
    f->next_x += 1920;
    output_management_add_output(f->management, &fake->wlr);
    return &fake->wlr;
}

static void forget_output(struct fixture *f, struct wlr_output *output) {
    size_t slot = output_slot(f, output);
    REQUIRE(slot < MAX_OUTPUTS);
    for (size_t i = slot; i + 1 < f->output_count; i++) {
        f->outputs[i] = f->outputs[i + 1];
        f->priorities[i] = f->priorities[i + 1];
    }
    f->output_count--;
}

static bool global_filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    struct fixture *f = data;
    bool visible = true;
    if (output_management_filter_global(f->management, client, global, &visible)) {
        return visible;
    }
    return true;
}

// ------------------------------------------------------------- the client

#define MAX_MODES 8
#define MAX_DEVICES 8

struct test_client;

struct test_mode {
    struct kde_output_device_mode_v2 *proxy;
    int32_t width, height, refresh;
    bool preferred, removed;
    uint32_t flags;
};

struct test_device {
    struct test_client *client;
    struct kde_output_device_v2 *proxy;
    char name[64];
    int32_t x, y, transform;
    double scale;
    int32_t enabled;
    uint32_t priority, vrr_policy, capabilities, auto_rotate;
    struct test_mode modes[MAX_MODES];
    size_t mode_count;
    struct test_mode *current;
    int done_count;
    bool removed;
};

struct test_client {
    struct wl_display *display;
    struct wl_client *server_side;
    struct wl_registry *registry;
    struct kde_output_device_registry_v2 *devices;
    struct kde_output_management_v2 *management;
    bool sees_registry, sees_management, finished;
    struct test_device device[MAX_DEVICES];
    size_t device_count;
};

static int mode_dispatch(const void *implementation, void *proxy, uint32_t opcode,
        const struct wl_message *message, union wl_argument *args) {
    (void)implementation;
    (void)opcode;
    struct test_mode *mode = wl_proxy_get_user_data(proxy);
    if (!strcmp(message->name, "size")) {
        mode->width = args[0].i;
        mode->height = args[1].i;
    } else if (!strcmp(message->name, "refresh")) {
        mode->refresh = args[0].i;
    } else if (!strcmp(message->name, "preferred")) {
        mode->preferred = true;
    } else if (!strcmp(message->name, "flags")) {
        mode->flags = args[0].u;
    } else if (!strcmp(message->name, "removed")) {
        mode->removed = true;
    }
    return 0;
}

static int device_dispatch(const void *implementation, void *proxy, uint32_t opcode,
        const struct wl_message *message, union wl_argument *args) {
    (void)implementation;
    (void)opcode;
    struct test_device *device = wl_proxy_get_user_data(proxy);
    if (!strcmp(message->name, "geometry")) {
        device->x = args[0].i;
        device->y = args[1].i;
        device->transform = args[7].i;
    } else if (!strcmp(message->name, "mode")) {
        if (device->mode_count < MAX_MODES) {
            struct test_mode *mode = &device->modes[device->mode_count++];
            mode->proxy = (struct kde_output_device_mode_v2 *)args[0].o;
            wl_proxy_add_dispatcher((struct wl_proxy *)mode->proxy, mode_dispatch, NULL, mode);
        }
    } else if (!strcmp(message->name, "current_mode")) {
        device->current = NULL;
        for (size_t i = 0; i < device->mode_count; i++) {
            if ((void *)device->modes[i].proxy == (void *)args[0].o) {
                device->current = &device->modes[i];
            }
        }
    } else if (!strcmp(message->name, "scale")) {
        device->scale = wl_fixed_to_double(args[0].f);
    } else if (!strcmp(message->name, "enabled")) {
        device->enabled = args[0].i;
    } else if (!strcmp(message->name, "name")) {
        snprintf(device->name, sizeof(device->name), "%s", args[0].s);
    } else if (!strcmp(message->name, "priority")) {
        device->priority = args[0].u;
    } else if (!strcmp(message->name, "vrr_policy")) {
        device->vrr_policy = args[0].u;
    } else if (!strcmp(message->name, "auto_rotate_policy")) {
        device->auto_rotate = args[0].u;
    } else if (!strcmp(message->name, "capabilities")) {
        device->capabilities = args[0].u;
    } else if (!strcmp(message->name, "done")) {
        device->done_count++;
    } else if (!strcmp(message->name, "removed")) {
        device->removed = true;
    }
    return 0;
}

static void registry_output(void *data, struct kde_output_device_registry_v2 *registry,
        struct kde_output_device_v2 *proxy) {
    (void)registry;
    struct test_client *client = data;
    REQUIRE(client->device_count < MAX_DEVICES);
    struct test_device *device = &client->device[client->device_count++];
    device->client = client;
    device->proxy = proxy;
    wl_proxy_add_dispatcher((struct wl_proxy *)proxy, device_dispatch, NULL, device);
}

static void registry_finished(void *data, struct kde_output_device_registry_v2 *registry) {
    (void)registry;
    struct test_client *client = data;
    client->finished = true;
}

static const struct kde_output_device_registry_v2_listener registry_listener = {
    .finished = registry_finished,
    .output = registry_output,
};

static void global_added(void *data, struct wl_registry *registry, uint32_t name,
        const char *interface, uint32_t version) {
    struct test_client *client = data;
    if (!strcmp(interface, kde_output_device_registry_v2_interface.name)) {
        client->sees_registry = true;
        client->devices = wl_registry_bind(registry, name, &kde_output_device_registry_v2_interface,
            version < 26 ? version : 26);
        kde_output_device_registry_v2_add_listener(client->devices, &registry_listener, client);
    } else if (!strcmp(interface, kde_output_management_v2_interface.name)) {
        client->sees_management = true;
        client->management = wl_registry_bind(registry, name, &kde_output_management_v2_interface,
            version < 22 ? version : 22);
    }
}

static void global_removed(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener global_listener = {
    .global = global_added,
    .global_remove = global_removed,
};

static struct test_client *clients[4];
static size_t client_count;

static void pump(void) {
    for (int round = 0; round < 12; round++) {
        for (size_t i = 0; i < client_count; i++) {
            if (wl_display_get_error(clients[i]->display) == 0) {
                wl_display_flush(clients[i]->display);
            }
        }
        wl_event_loop_dispatch(fixture.loop, 0);
        wl_display_flush_clients(fixture.display);
        for (size_t i = 0; i < client_count; i++) {
            struct wl_display *display = clients[i]->display;
            if (wl_display_get_error(display) != 0) {
                continue;
            }
            while (wl_display_prepare_read(display) != 0) {
                wl_display_dispatch_pending(display);
            }
            wl_display_flush(display);
            struct pollfd pfd = {.fd = wl_display_get_fd(display), .events = POLLIN};
            if (poll(&pfd, 1, 0) > 0) {
                wl_display_read_events(display);
            } else {
                wl_display_cancel_read(display);
            }
            wl_display_dispatch_pending(display);
        }
    }
}

static struct test_client *connect_client(struct fixture *f, struct wl_client **server_side_slot) {
    int fds[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) == 0);
    struct test_client *client = calloc(1, sizeof(*client));
    REQUIRE(client != NULL);
    client->server_side = wl_client_create(f->display, fds[0]);
    REQUIRE(client->server_side != NULL);
    *server_side_slot = client->server_side;
    client->display = wl_display_connect_to_fd(fds[1]);
    REQUIRE(client->display != NULL);
    client->registry = wl_display_get_registry(client->display);
    wl_registry_add_listener(client->registry, &global_listener, client);
    REQUIRE(client_count < 4);
    clients[client_count++] = client;
    pump();
    return client;
}

// --------------------------------------------------------- configuration

struct test_config {
    struct kde_output_configuration_v2 *proxy;
    int result;               // 0 pending, 1 applied, 2 failed
    char reason[192];
};

static void config_applied(void *data, struct kde_output_configuration_v2 *config) {
    (void)config;
    ((struct test_config *)data)->result = 1;
}

static void config_failed(void *data, struct kde_output_configuration_v2 *config) {
    (void)config;
    ((struct test_config *)data)->result = 2;
}

static void config_failure_reason(void *data, struct kde_output_configuration_v2 *config, const char *reason) {
    (void)config;
    snprintf(((struct test_config *)data)->reason, sizeof(((struct test_config *)data)->reason), "%s", reason);
}

static const struct kde_output_configuration_v2_listener config_listener = {
    .applied = config_applied,
    .failed = config_failed,
    .failure_reason = config_failure_reason,
};

static void config_begin(struct test_client *client, struct test_config *config) {
    memset(config, 0, sizeof(*config));
    config->proxy = kde_output_management_v2_create_configuration(client->management);
    kde_output_configuration_v2_add_listener(config->proxy, &config_listener, config);
}

static int config_finish(struct test_config *config) {
    kde_output_configuration_v2_apply(config->proxy);
    pump();
    return config->result;
}

static struct test_device *find_device(struct test_client *client, const char *name) {
    for (size_t i = 0; i < client->device_count; i++) {
        if (!strcmp(client->device[i].name, name)) {
            return &client->device[i];
        }
    }
    return NULL;
}

static struct test_mode *find_mode(struct test_device *device, int width, int height, int refresh) {
    for (size_t i = 0; i < device->mode_count; i++) {
        if (device->modes[i].width == width && device->modes[i].height == height
                && device->modes[i].refresh == refresh) {
            return &device->modes[i];
        }
    }
    return NULL;
}

// ----------------------------------------------------------------- tests

static void test_enumeration(struct test_client *client) {
    CHECK(client->sees_registry);
    CHECK(client->sees_management);
    CHECK(client->device_count == 4);
    int expected_x = 0;
    int widths[4] = {1920, 2560, 1920, 1920};
    for (size_t i = 0; i < client->device_count; i++) {
        struct test_device *device = &client->device[i];
        CHECK(device->done_count >= 1);
        CHECK(device->name[0] != '\0');
        CHECK(device->enabled == 1);
        CHECK(device->x == expected_x);
        CHECK(device->y == 0);
        CHECK(device->scale > 0.99 && device->scale < 1.01);
        CHECK(device->transform == 0);
        CHECK(device->priority == i + 1);
        CHECK(device->current != NULL);
        CHECK(device->mode_count >= 1);
        CHECK((device->capabilities & KDE_OUTPUT_DEVICE_V2_CAPABILITY_DISABLE) != 0);
        expected_x += widths[i];
    }
    struct test_device *fake = find_device(client, "FAKE-1");
    REQUIRE(fake != NULL);
    CHECK(fake->mode_count == 3);
    CHECK(fake->current != NULL && fake->current->width == 1920 && fake->current->refresh == 60000);
    CHECK(fake->current != NULL && fake->current->preferred);
    CHECK((fake->capabilities & KDE_OUTPUT_DEVICE_V2_CAPABILITY_VRR) != 0);
    CHECK(fake->vrr_policy == KDE_OUTPUT_DEVICE_V2_VRR_POLICY_NEVER);
}

static void test_trust_tiers(struct test_client *reader, struct test_client *stranger) {
    CHECK(reader->sees_registry);
    CHECK(!reader->sees_management);
    CHECK(reader->device_count == 4);
    CHECK(!stranger->sees_registry);
    CHECK(!stranger->sees_management);
    CHECK(stranger->device_count == 0);
}

static void test_read_tier_cannot_apply(struct test_client *reader, struct test_client *writer) {
    // The read tier has no management global to create a configuration with.
    CHECK(reader->management == NULL);
    // A write-tier configuration is refused again at apply time once the tier drops.
    struct wl_client *saved = fixture.write_client;
    struct test_config config;
    config_begin(writer, &config);
    kde_output_configuration_v2_position(config.proxy, writer->device[0].proxy, 0, 100);
    fixture.write_client = NULL;
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "may not change") != NULL);
    fixture.write_client = saved;
    kde_output_configuration_v2_destroy(config.proxy);
}

static void test_atomic_apply(struct test_client *client) {
    struct test_device *first = &client->device[0];
    struct test_device *second = &client->device[1];
    struct test_device *third = &client->device[2];
    struct wlr_output *second_output = fixture.outputs[1];
    struct wlr_output *third_output = fixture.outputs[2];
    int applied_before = fixture.applied_count;
    struct test_config config;
    config_begin(client, &config);
    kde_output_configuration_v2_scale(config.proxy, second->proxy, wl_fixed_from_double(1.3333));   // rounds to 160/120
    kde_output_configuration_v2_transform(config.proxy, third->proxy, WL_OUTPUT_TRANSFORM_90);
    kde_output_configuration_v2_position(config.proxy, third->proxy, 0, 1200);
    kde_output_configuration_v2_position(config.proxy, first->proxy, 100, 0);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);

    CHECK(second_output->scale > 1.3332f && second_output->scale < 1.3335f);
    CHECK(third_output->transform == WL_OUTPUT_TRANSFORM_90);
    struct wlr_output_layout_output *placement = wlr_output_layout_get(fixture.layout, third_output);
    REQUIRE(placement != NULL);
    CHECK(placement->x == 0 && placement->y == 1200);
    placement = wlr_output_layout_get(fixture.layout, fixture.outputs[0]);
    REQUIRE(placement != NULL);
    CHECK(placement->x == 100);
    CHECK(fixture.applied_count > applied_before);
    // The device objects report the new state.
    CHECK(second->scale > 1.33 && second->scale < 1.336);   // wl_fixed has 1/256 steps
    CHECK(third->transform == WL_OUTPUT_TRANSFORM_90);
    CHECK(third->x == 0 && third->y == 1200);
    CHECK(first->x == 100);
}

static void test_mode_and_vrr(struct test_client *client) {
    struct test_device *fake = find_device(client, "FAKE-1");
    REQUIRE(fake != NULL);
    struct wlr_output *output = fixture.outputs[3];
    struct test_mode *fast = find_mode(fake, 1920, 1080, 144000);
    struct test_mode *large = find_mode(fake, 2560, 1440, 60000);
    REQUIRE(fast != NULL && large != NULL);

    struct test_config config;
    config_begin(client, &config);
    kde_output_configuration_v2_mode(config.proxy, fake->proxy, fast->proxy);
    kde_output_configuration_v2_set_vrr_policy(config.proxy, fake->proxy, KDE_OUTPUT_DEVICE_V2_VRR_POLICY_AUTOMATIC);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(output->current_mode != NULL && output->current_mode->refresh == 144000);
    CHECK(output->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED);
    CHECK(fake->current == fast);
    CHECK(fake->vrr_policy == KDE_OUTPUT_DEVICE_V2_VRR_POLICY_AUTOMATIC);

    config_begin(client, &config);
    kde_output_configuration_v2_mode(config.proxy, fake->proxy, large->proxy);
    kde_output_configuration_v2_set_vrr_policy(config.proxy, fake->proxy, KDE_OUTPUT_DEVICE_V2_VRR_POLICY_NEVER);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(output->width == 2560 && output->height == 1440);
    CHECK(output->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_DISABLED);
    CHECK(fake->current == large);

    // Back to the preferred mode, and a mode of another output is refused.
    struct test_mode *preferred = find_mode(fake, 1920, 1080, 60000);
    REQUIRE(preferred != NULL);
    config_begin(client, &config);
    kde_output_configuration_v2_mode(config.proxy, fake->proxy, preferred->proxy);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(output->width == 1920);

    struct test_device *other = &client->device[0];
    config_begin(client, &config);
    kde_output_configuration_v2_mode(config.proxy, other->proxy, fast->proxy);
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "does not belong") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);
}

// The built-in panel offers automatic rotation (KScreen's "Automatic rotation"),
// other outputs refuse it, and a policy change alone is applied and reported.
static void test_auto_rotate(struct test_client *client) {
    struct test_device *panel = find_device(client, "FAKE-1");
    struct test_device *other = &client->device[0];
    REQUIRE(panel != NULL);
    CHECK(panel->capabilities & KDE_OUTPUT_DEVICE_V2_CAPABILITY_AUTO_ROTATE);
    CHECK(!(other->capabilities & KDE_OUTPUT_DEVICE_V2_CAPABILITY_AUTO_ROTATE));
    CHECK(panel->auto_rotate == 1);

    const int applied_before = fixture.applied_count;
    struct test_config config;
    config_begin(client, &config);
    kde_output_configuration_v2_set_auto_rotate_policy(config.proxy, panel->proxy, 2);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    pump();
    CHECK(fixture.auto_rotate == 2 && fixture.auto_rotate_sets == 1);
    CHECK(fixture.applied_count > applied_before);
    CHECK(panel->auto_rotate == 2);

    // Not valid, and not offered by this output: both refused, nothing changes.
    config_begin(client, &config);
    kde_output_configuration_v2_set_auto_rotate_policy(config.proxy, panel->proxy, 3);
    CHECK(config_finish(&config) == 2);
    kde_output_configuration_v2_destroy(config.proxy);
    config_begin(client, &config);
    kde_output_configuration_v2_set_auto_rotate_policy(config.proxy, other->proxy, 2);
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "rotate") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(fixture.auto_rotate == 2 && fixture.auto_rotate_sets == 1);

    // Back to the default, so later tests see the starting state.
    config_begin(client, &config);
    kde_output_configuration_v2_set_auto_rotate_policy(config.proxy, panel->proxy, 1);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    pump();
    CHECK(panel->auto_rotate == 1);
}

static void test_unsupported(struct test_client *client) {
    struct test_device *device = &client->device[0];
    struct test_config config;
    // wlroots has no overscan, and an output without adaptive sync refuses it.
    config_begin(client, &config);
    kde_output_configuration_v2_overscan(config.proxy, device->proxy, 5);
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "Overscan") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);

    config_begin(client, &config);
    kde_output_configuration_v2_set_vrr_policy(config.proxy, device->proxy, KDE_OUTPUT_DEVICE_V2_VRR_POLICY_ALWAYS);
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "adaptive sync") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);

    config_begin(client, &config);
    kde_output_configuration_v2_scale(config.proxy, device->proxy, wl_fixed_from_double(0.0));
    CHECK(config_finish(&config) == 2);
    kde_output_configuration_v2_destroy(config.proxy);

    config_begin(client, &config);
    kde_output_configuration_v2_transform(config.proxy, device->proxy, 9);
    CHECK(config_finish(&config) == 2);
    kde_output_configuration_v2_destroy(config.proxy);

    config_begin(client, &config);
    kde_output_configuration_v2_set_hdr_color_profile_source(config.proxy, device->proxy, 1);
    CHECK(config_finish(&config) == 2);
    kde_output_configuration_v2_destroy(config.proxy);
}

static void test_disable_and_enable(struct test_client *client) {
    struct test_device *device = &client->device[1];
    struct wlr_output *output = fixture.outputs[1];
    struct wlr_output_layout_output *before = wlr_output_layout_get(fixture.layout, output);
    REQUIRE(before != NULL);
    int x = before->x, y = before->y;

    struct test_config config;
    config_begin(client, &config);
    kde_output_configuration_v2_enable(config.proxy, device->proxy, 0);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(!output->enabled);
    CHECK(wlr_output_layout_get(fixture.layout, output) == NULL);
    CHECK(device->enabled == 0);

    config_begin(client, &config);
    kde_output_configuration_v2_enable(config.proxy, device->proxy, 1);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(output->enabled);
    struct wlr_output_layout_output *after = wlr_output_layout_get(fixture.layout, output);
    REQUIRE(after != NULL);
    CHECK(after->x == x && after->y == y);
    CHECK(device->enabled == 1);

    // Enabling at a new position.
    config_begin(client, &config);
    kde_output_configuration_v2_enable(config.proxy, device->proxy, 0);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    config_begin(client, &config);
    kde_output_configuration_v2_enable(config.proxy, device->proxy, 1);
    kde_output_configuration_v2_position(config.proxy, device->proxy, 5000, 300);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    after = wlr_output_layout_get(fixture.layout, output);
    REQUIRE(after != NULL);
    CHECK(after->x == 5000 && after->y == 300);
}

static void test_last_output_stays(struct test_client *client) {
    struct test_config config;
    config_begin(client, &config);
    for (size_t i = 0; i < client->device_count; i++) {
        kde_output_configuration_v2_enable(config.proxy, client->device[i].proxy, 0);
    }
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "At least one output") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);
    for (size_t i = 0; i < fixture.output_count; i++) {
        CHECK(fixture.outputs[i]->enabled);
        CHECK(wlr_output_layout_get(fixture.layout, fixture.outputs[i]) != NULL);
    }
}

static void test_rollback(struct test_client *client) {
    struct wlr_output *first = fixture.outputs[0];
    struct wlr_output *fake = fixture.outputs[3];
    struct test_device *first_device = &client->device[0];
    struct test_device *fake_device = find_device(client, "FAKE-1");
    REQUIRE(fake_device != NULL);
    struct test_mode *fast = find_mode(fake_device, 1920, 1080, 144000);
    REQUIRE(fast != NULL);
    const float scale_before = first->scale;
    const enum wl_output_transform transform_before = first->transform;
    const struct wlr_output_mode *mode_before = fake->current_mode;
    struct wlr_output_layout_output *placement = wlr_output_layout_get(fixture.layout, first);
    REQUIRE(placement != NULL);
    const int x_before = placement->x, y_before = placement->y;

    // The first output commits, then the connector fails at the second: everything returns.
    struct test_config config;
    config_begin(client, &config);
    kde_output_configuration_v2_scale(config.proxy, first_device->proxy, wl_fixed_from_double(2.0));
    kde_output_configuration_v2_transform(config.proxy, first_device->proxy, WL_OUTPUT_TRANSFORM_180);
    kde_output_configuration_v2_position(config.proxy, first_device->proxy, 7777, 7);
    kde_output_configuration_v2_mode(config.proxy, fake_device->proxy, fast->proxy);
    fake_fail_commits = true;
    CHECK(config_finish(&config) == 2);
    fake_fail_commits = false;
    CHECK(strstr(config.reason, "could not apply") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(first->scale == scale_before);
    CHECK(first->transform == transform_before);
    CHECK(fake->current_mode == mode_before);
    placement = wlr_output_layout_get(fixture.layout, first);
    REQUIRE(placement != NULL);
    CHECK(placement->x == x_before && placement->y == y_before);

    // A host that cannot attach an output rolls an enable back as well.
    struct wlr_output *victim = fixture.outputs[2];
    struct test_device *victim_device = &client->device[2];
    config_begin(client, &config);
    kde_output_configuration_v2_enable(config.proxy, victim_device->proxy, 0);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(!victim->enabled);

    fixture.attach_fails_for = victim;
    config_begin(client, &config);
    kde_output_configuration_v2_enable(config.proxy, victim_device->proxy, 1);
    kde_output_configuration_v2_scale(config.proxy, first_device->proxy, wl_fixed_from_double(2.0));
    CHECK(config_finish(&config) == 2);
    kde_output_configuration_v2_destroy(config.proxy);
    fixture.attach_fails_for = NULL;
    CHECK(!victim->enabled);
    CHECK(wlr_output_layout_get(fixture.layout, victim) == NULL);
    CHECK(first->scale == scale_before);

    config_begin(client, &config);
    kde_output_configuration_v2_enable(config.proxy, victim_device->proxy, 1);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(victim->enabled);
}

static void test_priority(struct test_client *client) {
    struct test_device *first = &client->device[0];
    struct test_device *second = &client->device[1];
    struct test_config config;
    config_begin(client, &config);
    kde_output_configuration_v2_set_priority(config.proxy, first->proxy, 2);
    kde_output_configuration_v2_set_priority(config.proxy, second->proxy, 1);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_destroy(config.proxy);
    CHECK(fixture.priorities[0] == 2);
    CHECK(fixture.priorities[1] == 1);
    CHECK(first->priority == 2);
    CHECK(second->priority == 1);
}

static void test_locked_session(struct test_client *client) {
    struct test_config config;
    fixture.locked = true;
    config_begin(client, &config);
    kde_output_configuration_v2_position(config.proxy, client->device[0].proxy, 1, 1);
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "locked") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);
    fixture.locked = false;
}

static void test_already_applied(void) {
    struct test_client *client = clients[0];
    struct test_config config;
    config_begin(client, &config);
    CHECK(config_finish(&config) == 1);
    kde_output_configuration_v2_apply(config.proxy);
    pump();
    CHECK(wl_display_get_error(client->display) == EPROTO);
    const struct wl_interface *interface = NULL;
    uint32_t id = 0;
    CHECK(wl_display_get_protocol_error(client->display, &interface, &id) == KDE_OUTPUT_CONFIGURATION_V2_ERROR_ALREADY_APPLIED);
}

static void test_hotplug(struct test_client *client, struct test_client *reader, struct test_client *stranger) {
    size_t before = client->device_count;
    struct wlr_output *added = add_headless_output(&fixture, 1280, 720);
    pump();
    CHECK(client->device_count == before + 1);
    CHECK(reader->device_count == before + 1);
    CHECK(stranger->device_count == 0);
    struct test_device *device = &client->device[before];
    CHECK(device->done_count >= 1);
    CHECK(device->enabled == 1);
    CHECK(device->current != NULL && device->current->width == 1280);

    // Remove it again: the device and its mode report removal.
    forget_output(&fixture, added);
    wlr_output_destroy(added);
    pump();
    CHECK(device->removed);
    CHECK(device->current == NULL || device->current->removed);

    // A configuration that still names the removed output fails cleanly.
    struct test_config config;
    config_begin(client, &config);
    kde_output_configuration_v2_position(config.proxy, device->proxy, 1, 1);
    CHECK(config_finish(&config) == 2);
    CHECK(strstr(config.reason, "disconnected") != NULL);
    kde_output_configuration_v2_destroy(config.proxy);
    kde_output_device_v2_release(device->proxy);
    pump();
}

static void test_registry_stop(struct test_client *reader) {
    kde_output_device_registry_v2_stop(reader->devices);
    pump();
    CHECK(reader->finished);
}

struct api_seen {
    size_t outputs;
    bool found_fake;
    size_t fake_modes;
    float fake_scale;
};

static void api_visit(void *data, const struct output_management_info *info) {
    struct api_seen *seen = data;
    seen->outputs++;
    if (!strcmp(info->name, "FAKE-1")) {
        seen->found_fake = true;
        seen->fake_modes = info->mode_count;
        seen->fake_scale = info->scale;
    }
}

static void test_lavender_api(void) {
    struct api_seen seen = {0};
    output_management_foreach(fixture.management, api_visit, &seen);
    CHECK(seen.outputs == fixture.output_count);
    CHECK(seen.found_fake && seen.fake_modes == 3);

    struct output_management_request before[8];
    const size_t before_count = output_management_capture(fixture.management, before, 8);
    CHECK(before_count == fixture.output_count);

    char reason[160] = "";
    struct output_management_request change = {.has_scale = true, .scale = 1.5};
    snprintf(change.name, sizeof(change.name), "FAKE-1");
    CHECK(output_management_apply_requests(fixture.management, &change, 1, reason, sizeof(reason)));
    memset(&seen, 0, sizeof(seen));
    output_management_foreach(fixture.management, api_visit, &seen);
    CHECK(seen.fake_scale > 1.49f && seen.fake_scale < 1.51f);

    // An unknown display fails and changes nothing.
    snprintf(change.name, sizeof(change.name), "NOPE-9");
    CHECK(!output_management_apply_requests(fixture.management, &change, 1, reason, sizeof(reason)));
    CHECK(strstr(reason, "NOPE-9") != NULL);

    // A locked session refuses, like the protocol does.
    fixture.locked = true;
    snprintf(change.name, sizeof(change.name), "FAKE-1");
    CHECK(!output_management_apply_requests(fixture.management, &change, 1, reason, sizeof(reason)));
    fixture.locked = false;

    // Capture then apply returns to the earlier state.
    CHECK(output_management_apply_requests(fixture.management, before, before_count, reason, sizeof(reason)));
    memset(&seen, 0, sizeof(seen));
    output_management_foreach(fixture.management, api_visit, &seen);
    CHECK(seen.fake_scale > 0.99f && seen.fake_scale < 1.01f);
}

static void test_virtual_native_modes(void) {
    struct wlr_output *virtual = NULL;
    for (size_t i = 0; i < fixture.output_count; i++) {
        if (fixture.outputs[i]->enabled && wlr_output_is_headless(fixture.outputs[i])) {
            virtual = fixture.outputs[i];
            break;
        }
    }
    REQUIRE(virtual != NULL);
    struct output_management_request before[8];
    size_t before_count = output_management_capture(fixture.management, before, 8);
    struct output_management_request change[2] = {{
        .has_mode = true, .custom_mode = true, .mode_width = 1024, .mode_height = 768,
        .mode_refresh = 60000, .has_position = true, .x = 120, .y = 160,
    }, {
        .has_mode = true, .custom_mode = true, .mode_width = 1024, .mode_height = 768, .mode_refresh = 60000,
    }};
    snprintf(change[0].name, sizeof(change[0].name), "%s", virtual->name);
    snprintf(change[1].name, sizeof(change[1].name), "FAKE-1");
    int width = virtual->width, height = virtual->height;
    char reason[160] = "";
    // A physical connector cannot invent a mode, even in a native request.
    // The first virtual connector must remain untouched if either is refused.
    CHECK(!output_management_apply_requests(fixture.management, change, 2, reason, sizeof(reason)));
    CHECK(virtual->width == width && virtual->height == height);
    change[0].custom_mode = false;
    CHECK(!output_management_apply_requests(fixture.management, change, 1, reason, sizeof(reason)));
    change[0].custom_mode = true;
    CHECK(output_management_apply_requests(fixture.management, change, 1, reason, sizeof(reason)));
    CHECK(virtual->width == 1024 && virtual->height == 768);
    const struct wlr_output_layout_output *placed = wlr_output_layout_get(fixture.layout, virtual);
    REQUIRE(placed);
    CHECK(placed->x == 120 && placed->y == 160);
    CHECK(output_management_apply_requests(fixture.management, before, before_count, reason, sizeof(reason)));
    CHECK(virtual->width == width && virtual->height == height);

    // Auto placement first; explicitly retain that exact coordinate. The
    // native transaction must pin it, rather than let the next manual
    // connector shift the established display to its right.
    REQUIRE(wlr_output_layout_add_auto(fixture.layout, virtual));
    placed = wlr_output_layout_get(fixture.layout, virtual);
    REQUIRE(placed && placed->auto_configured);
    int x = placed->x, y = placed->y;
    struct output_management_request pin = {.has_position=true,.x=x,.y=y};
    snprintf(pin.name,sizeof(pin.name),"%s",virtual->name);
    CHECK(output_management_apply_requests(fixture.management,&pin,1,reason,sizeof(reason)));
    placed = wlr_output_layout_get(fixture.layout, virtual);
    REQUIRE(placed);
    CHECK(!placed->auto_configured && placed->x==x && placed->y==y);
    CHECK(output_management_apply_requests(fixture.management, before, before_count, reason, sizeof(reason)));
}

int main(void) {
    wlr_log_init(WLR_SILENT, NULL);
    fixture.display = wl_display_create();
    REQUIRE(fixture.display != NULL);
    fixture.loop = wl_display_get_event_loop(fixture.display);
    fixture.backend = wlr_headless_backend_create(fixture.loop);
    REQUIRE(fixture.backend != NULL);
    fixture.layout = wlr_output_layout_create(fixture.display);
    REQUIRE(fixture.layout != NULL);
    const struct output_management_host host = {
        .data = &fixture,
        .tier = host_tier,
        .busy = host_busy,
        .get_priority = host_get_priority,
        .set_priority = host_set_priority,
        .attach = host_attach,
        .detach = host_detach,
        .applied = host_applied,
        .can_auto_rotate = host_can_auto_rotate,
        .get_auto_rotate = host_get_auto_rotate,
        .set_auto_rotate = host_set_auto_rotate,
    };
    fixture.management = output_management_create(fixture.display, fixture.layout, &host);
    REQUIRE(fixture.management != NULL);
    wl_display_set_global_filter(fixture.display, global_filter, &fixture);
    REQUIRE(wlr_backend_start(fixture.backend));

    // A four-monitor workstation: three headless connectors and one with modes.
    add_headless_output(&fixture, 1920, 1080);
    add_headless_output(&fixture, 2560, 1440);
    add_headless_output(&fixture, 1920, 1080);
    fixture.auto_rotate = 1;
    fixture.rotatable = add_fake_output(&fixture, "FAKE-1");
    CHECK(fixture.output_count == 4);

    struct test_client *writer = connect_client(&fixture, &fixture.write_client);
    struct test_client *reader = connect_client(&fixture, &fixture.read_client);
    struct wl_client *stranger_side = NULL;
    struct test_client *stranger = connect_client(&fixture, &stranger_side);

    test_enumeration(writer);
    test_trust_tiers(reader, stranger);
    test_read_tier_cannot_apply(reader, writer);
    test_atomic_apply(writer);
    test_mode_and_vrr(writer);
    test_auto_rotate(writer);
    test_unsupported(writer);
    test_disable_and_enable(writer);
    test_last_output_stays(writer);
    test_rollback(writer);
    test_priority(writer);
    test_locked_session(writer);
    test_lavender_api();
    test_virtual_native_modes();
    test_hotplug(writer, reader, stranger);
    test_registry_stop(reader);
    test_already_applied();

    for (size_t i = 0; i < client_count; i++) {
        wl_display_disconnect(clients[i]->display);
    }
    wl_event_loop_dispatch(fixture.loop, 0);
    wl_display_destroy_clients(fixture.display);
    while (fixture.output_count > 0) {
        struct wlr_output *output = fixture.outputs[--fixture.output_count];
        wlr_output_destroy(output);
    }
    output_management_destroy(fixture.management);
    wlr_backend_destroy(fixture.backend);
    wlr_output_layout_destroy(fixture.layout);
    wl_display_destroy(fixture.display);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("output management: all checks passed\n");
    return 0;
}
