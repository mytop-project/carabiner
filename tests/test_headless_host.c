// Native libwayland test of admission and revocation, not a renderer test.
// Using the standard data-device-manager interface as the protected global
// here exercises the same generic pointer-identity policy as screencopy.
#include "harness.h"

#include <errno.h>
#include <fcntl.h>
#include <wayland-server-protocol.h>
#include "headless_host.h"

static struct headless_host *host;
static int disconnects;

static void disconnected(void *data) {
    int *count = data;
    (*count)++;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    return headless_host_filter_global(host, client, global, false, &visible) ? visible : true;
}

static int protected_binds;

static void bind_protected(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    (void)data;
    protected_binds++;
    struct wl_resource *resource = wl_resource_create(client, &wl_data_device_manager_interface, version, id);
    REQUIRE(resource != NULL);
}

static void bind_unused(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    (void)client; (void)data; (void)version; (void)id;
    REQUIRE(false);
}

static int owned_fd(int fd) {
    REQUIRE(fd >= 0);
    if (fd >= 3) return fd;
    // CI may launch this test with stdin closed. The production role never
    // accepts stdio; transfer a real descriptor above that reserved range.
    int copy = fcntl(fd, F_DUPFD, 3);
    REQUIRE(copy >= 3);
    close(fd);
    return copy;
}

static struct harness_client *connect_host(struct wl_global *protected, struct wl_global *second) {
    int fds[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    fds[0] = owned_fd(fds[0]);
    struct wl_global *const privileged[] = {protected, second};
    host = headless_host_create(harness_display, fds[0], privileged, 2, disconnected, &disconnects);
    REQUIRE(host);
    CHECK(fcntl(fds[0], F_GETFD) & FD_CLOEXEC);
    struct harness_client *client = calloc(1, sizeof(*client));
    REQUIRE(client);
    client->display = wl_display_connect_to_fd(fds[1]);
    REQUIRE(client->display);
    client->registry = wl_display_get_registry(client->display);
    wl_registry_add_listener(client->registry, &harness_registry_listener, client);
    REQUIRE(harness_client_count < HARNESS_MAX_CLIENTS);
    harness_clients[harness_client_count++] = client;
    harness_pump();
    return client;
}

static void invalid_unconnected_socket(struct wl_global *protected) {
    int fd = owned_fd(socket(AF_UNIX, SOCK_STREAM, 0));
    CHECK(headless_host_create(harness_display, fd, &protected, 1, NULL, NULL) == NULL);
    CHECK(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
}

static void invalid_sockets(struct wl_global *protected) {
    int fds[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds) == 0);
    fds[0] = owned_fd(fds[0]);
    CHECK(headless_host_create(harness_display, fds[0], &protected, 1, NULL, NULL) == NULL);
    CHECK(fcntl(fds[0], F_GETFD) == -1 && errno == EBADF);
    close(fds[1]);

    REQUIRE(pipe(fds) == 0);
    fds[0] = owned_fd(fds[0]);
    CHECK(headless_host_create(harness_display, fds[0], &protected, 1, NULL, NULL) == NULL);
    CHECK(fcntl(fds[0], F_GETFD) == -1 && errno == EBADF);
    close(fds[1]);
}

int main(int argc, char **argv) {
    harness_start();
    struct wl_global *protected = wl_global_create(harness_display, &wl_data_device_manager_interface,
        1, NULL, bind_protected);
    struct wl_global *second = wl_global_create(harness_display, &wl_shell_interface, 1, NULL, bind_unused);
    struct wl_global *output = wl_global_create(harness_display, &wl_output_interface, 1, NULL, bind_unused);
    struct wl_global *unrelated = wl_global_create(harness_display, &wl_subcompositor_interface, 1, NULL, bind_unused);
    REQUIRE(protected && second && output && unrelated);
    if (argc == 2 && strcmp(argv[1], "--unconnected-socket") == 0) {
        invalid_unconnected_socket(protected);
        const int result = harness_finish("headless host unconnected socket");
        wl_display_destroy(harness_display);
        return result;
    }
    REQUIRE(argc == 1);
    invalid_sockets(protected);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *trusted = connect_host(protected, second);
    struct harness_client *ordinary = harness_connect(NULL); // same Unix UID, different connection
    CHECK(harness_find(ordinary, "wl_data_device_manager") == NULL);
    CHECK(harness_find(ordinary, "wl_shell") == NULL);
    CHECK(harness_find(trusted, "wl_shell") != NULL);
    CHECK(harness_find(ordinary, "wl_output") != NULL);
    CHECK(harness_find(ordinary, "wl_subcompositor") != NULL);
    const struct harness_global *global = harness_find(trusted, "wl_data_device_manager");
    REQUIRE(global);
    CHECK(harness_find(trusted, "wl_output") != NULL);
    CHECK(harness_find(trusted, "wl_subcompositor") == NULL);

    // A supplied name is not permission to bind. Real libwayland rejects the
    // ordinary connection even if it knows the private global's numeric id.
    REQUIRE(wl_registry_bind(ordinary->registry, global->name, &wl_data_device_manager_interface, 1));
    harness_pump();
    CHECK(wl_display_get_error(ordinary->display) == EPROTO);
    CHECK(protected_binds == 0);
    struct harness_client *ordinary_second = harness_connect(NULL);
    const struct harness_global *hidden_second = harness_find(trusted, "wl_shell");
    REQUIRE(hidden_second);
    REQUIRE(wl_registry_bind(ordinary_second->registry, hidden_second->name, &wl_shell_interface, 1));
    harness_pump();
    CHECK(wl_display_get_error(ordinary_second->display) == EPROTO);
    REQUIRE(harness_bind(trusted, &wl_data_device_manager_interface, 1));
    harness_pump();
    CHECK(protected_binds == 1);
    CHECK(wl_display_get_error(trusted->display) == 0);

    // Revocation destroys an already-bound client rather than relying on its
    // registry no longer advertising a global. A subsequent normal connection
    // cannot inherit the host role.
    headless_host_revoke(host);
    harness_pump();
    CHECK(wl_display_get_error(trusted->display) != 0);
    CHECK(disconnects == 1);
    struct harness_client *after = harness_connect(NULL);
    CHECK(harness_find(after, "wl_data_device_manager") == NULL);
    CHECK(harness_find(after, "wl_shell") == NULL);

    headless_host_destroy(host);
    host = NULL;
    CHECK(disconnects == 1);
    wl_display_set_global_filter(harness_display, NULL, NULL);
    const int result = harness_finish("headless host admission");
    wl_display_destroy(harness_display);
    return result;
}
