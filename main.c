#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <xkbcommon/xkbcommon.h>

struct server {
    struct wl_display *display;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    struct wlr_scene *scene;
    struct wlr_output_layout *layout;
    struct wlr_scene_output_layout *scene_layout;
    struct wlr_cursor *cursor;
    struct wlr_xcursor_manager *cursor_theme;
    struct wlr_seat *seat;
    struct wl_list devices;
    struct wl_list mapped_windows;
    struct wl_listener new_output, new_input, new_toplevel, new_popup;
    struct wl_listener motion, absolute_motion, button, axis, frame, set_cursor, set_selection;
};

struct output {
    struct server *server;
    struct wlr_output *handle;
    struct wl_listener frame, request_state, destroy;
};

struct device {
    struct server *server;
    struct wlr_input_device *handle;
    struct wl_list link;
    struct wl_listener key, modifiers, destroy;
};

struct window {
    struct server *server;
    struct wlr_xdg_toplevel *handle;
    struct wlr_scene_tree *tree;
    struct wl_list mapped_link;
    struct wl_listener map, unmap, commit, destroy;
};

struct popup {
    struct wlr_xdg_popup *handle;
    struct wl_listener commit, destroy;
};

static void listen(struct wl_signal *signal, struct wl_listener *listener,
        wl_notify_func_t callback) {
    listener->notify = callback;
    wl_signal_add(signal, listener);
}

static void output_frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *output = wl_container_of(listener, output, frame);
    struct wlr_scene_output *view = wlr_scene_get_scene_output(output->server->scene, output->handle);
    if (view && wlr_scene_output_commit(view, NULL)) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        wlr_scene_output_send_frame_done(view, &now);
    }
}

static void output_request_state(struct wl_listener *listener, void *data) {
    struct output *output = wl_container_of(listener, output, request_state);
    const struct wlr_output_event_request_state *event = data;
    if (!wlr_output_commit_state(output->handle, event->state)) {
        wlr_log(WLR_ERROR, "Could not apply requested state for %s", output->handle->name);
    }
}

static void output_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *output = wl_container_of(listener, output, destroy);
    wl_list_remove(&output->frame.link);
    wl_list_remove(&output->request_state.link);
    wl_list_remove(&output->destroy.link);
    free(output);
}

static void new_output(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_output);
    struct wlr_output *handle = data;
    struct output *output = calloc(1, sizeof(*output));
    if (!output || !wlr_output_init_render(handle, server->allocator, server->renderer)) {
        free(output);
        wlr_log(WLR_ERROR, "Could not initialize %s", handle->name);
        return;
    }
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, true);
    struct wlr_output_mode *mode = wlr_output_preferred_mode(handle);
    if (mode) {
        wlr_output_state_set_mode(&state, mode);
    }
    bool enabled = wlr_output_commit_state(handle, &state);
    wlr_output_state_finish(&state);
    if (!enabled) {
        free(output);
        wlr_log(WLR_ERROR, "Could not enable %s", handle->name);
        return;
    }
    struct wlr_scene_output *view = wlr_scene_output_create(server->scene, handle);
    struct wlr_output_layout_output *layout_output = view
        ? wlr_output_layout_add_auto(server->layout, handle) : NULL;
    if (!layout_output) {
        if (view) {
            wlr_scene_output_destroy(view);
        }
        free(output);
        wlr_log(WLR_ERROR, "Could not attach %s to the scene", handle->name);
        return;
    }
    wlr_scene_output_layout_add_output(server->scene_layout, layout_output, view);
    output->server = server;
    output->handle = handle;
    listen(&handle->events.frame, &output->frame, output_frame);
    listen(&handle->events.request_state, &output->request_state, output_request_state);
    listen(&handle->events.destroy, &output->destroy, output_destroy);
}

static void focus_window(struct server *server, struct window *window) {
    struct window *previous = NULL;
    if (!wl_list_empty(&server->mapped_windows)) {
        previous = wl_container_of(server->mapped_windows.next, previous, mapped_link);
    }
    if (previous && previous != window) {
        wlr_xdg_toplevel_set_activated(previous->handle, false);
    }
    wlr_xdg_toplevel_set_activated(window->handle, true);
    wlr_scene_node_raise_to_top(&window->tree->node);
    wl_list_remove(&window->mapped_link);
    wl_list_insert(&server->mapped_windows, &window->mapped_link);
    struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
    if (keyboard) {
        wlr_seat_keyboard_notify_enter(server->seat, window->handle->base->surface,
            keyboard->keycodes, keyboard->num_keycodes, &keyboard->modifiers);
    }
}

static void window_map(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, map);
    struct wlr_box box;
    struct server *server = window->server;
    struct wlr_output *output = wlr_output_layout_output_at(server->layout, server->cursor->x, server->cursor->y);
    wlr_output_layout_get_box(server->layout, output, &box);
    int offset = 24 + (wl_list_length(&server->mapped_windows) % 8) * 24;
    wlr_scene_node_set_position(&window->tree->node, box.x + offset, box.y + offset);
    focus_window(server, window);
}

static void window_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, unmap);
    struct server *server = window->server;
    bool active = server->mapped_windows.next == &window->mapped_link;
    wl_list_remove(&window->mapped_link);
    wl_list_init(&window->mapped_link);
    if (active && !wl_list_empty(&server->mapped_windows)) {
        struct window *next = wl_container_of(server->mapped_windows.next, next, mapped_link);
        focus_window(server, next);
    } else if (active) {
        wlr_seat_keyboard_notify_clear_focus(server->seat);
    }
}

static void window_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, commit);
    if (window->handle->base->initial_commit) {
        wlr_xdg_toplevel_set_size(window->handle, 0, 0);
    }
}

static void window_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct window *window = wl_container_of(listener, window, destroy);
    window->handle->base->data = NULL;
    wl_list_remove(&window->mapped_link);
    wl_list_remove(&window->map.link);
    wl_list_remove(&window->unmap.link);
    wl_list_remove(&window->commit.link);
    wl_list_remove(&window->destroy.link);
    wlr_scene_node_destroy(&window->tree->node);
    free(window);
}

static void new_toplevel(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_toplevel);
    struct wlr_xdg_toplevel *handle = data;
    struct window *window = calloc(1, sizeof(*window));
    if (!window) {
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    window->server = server;
    window->handle = handle;
    struct wlr_scene_tree *container = wlr_scene_tree_create(&server->scene->tree);
    if (!container) {
        wl_resource_post_no_memory(handle->resource);
        free(window);
        return;
    }
    struct wlr_scene_tree *contents = wlr_scene_xdg_surface_create(container, handle->base);
    if (!contents) {
        wl_resource_post_no_memory(handle->resource);
        wlr_scene_node_destroy(&container->node);
        free(window);
        return;
    }
    window->tree = container;
    container->node.data = window;
    handle->base->data = contents;
    wl_list_init(&window->mapped_link);
    listen(&handle->base->surface->events.map, &window->map, window_map);
    listen(&handle->base->surface->events.unmap, &window->unmap, window_unmap);
    listen(&handle->base->surface->events.commit, &window->commit, window_commit);
    listen(&handle->events.destroy, &window->destroy, window_destroy);
}

static void popup_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *popup = wl_container_of(listener, popup, commit);
    if (popup->handle->base->initial_commit) {
        wlr_xdg_surface_schedule_configure(popup->handle->base);
    }
}

static void popup_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *popup = wl_container_of(listener, popup, destroy);
    popup->handle->base->data = NULL;
    wl_list_remove(&popup->commit.link);
    wl_list_remove(&popup->destroy.link);
    free(popup);
}

static void new_popup(struct wl_listener *listener, void *data) {
    (void)listener;
    struct wlr_xdg_popup *handle = data;
    struct wlr_xdg_surface *parent = handle->parent
        ? wlr_xdg_surface_try_from_wlr_surface(handle->parent) : NULL;
    if (!parent || !parent->data) {
        wl_resource_post_error(handle->base->client->resource,
            XDG_WM_BASE_ERROR_INVALID_POPUP_PARENT, "Popup requires an xdg-shell parent");
        return;
    }
    struct popup *popup = calloc(1, sizeof(*popup));
    if (!popup) {
        wl_resource_post_no_memory(handle->resource);
        return;
    }
    handle->base->data = wlr_scene_xdg_surface_create(parent->data, handle->base);
    if (!handle->base->data) {
        wl_resource_post_no_memory(handle->resource);
        free(popup);
        return;
    }
    popup->handle = handle;
    listen(&handle->base->surface->events.commit, &popup->commit, popup_commit);
    listen(&handle->events.destroy, &popup->destroy, popup_destroy);
}

static void update_seat_devices(struct server *server) {
    uint32_t capabilities = 0;
    struct wlr_keyboard *keyboard = NULL;
    struct device *device;
    wl_list_for_each(device, &server->devices, link) {
        if (device->handle->type == WLR_INPUT_DEVICE_POINTER) {
            capabilities |= WL_SEAT_CAPABILITY_POINTER;
        } else {
            capabilities |= WL_SEAT_CAPABILITY_KEYBOARD;
            if (!keyboard) {
                keyboard = wlr_keyboard_from_input_device(device->handle);
            }
        }
    }
    struct wlr_keyboard *old_keyboard = wlr_seat_get_keyboard(server->seat);
    wlr_seat_set_keyboard(server->seat, keyboard);
    wlr_seat_set_capabilities(server->seat, capabilities);
    if (keyboard && !old_keyboard && !wl_list_empty(&server->mapped_windows)) {
        struct window *window = wl_container_of(server->mapped_windows.next, window, mapped_link);
        focus_window(server, window);
    }
}

static void keyboard_key(struct wl_listener *listener, void *data) {
    struct device *device = wl_container_of(listener, device, key);
    struct wlr_keyboard_key_event *event = data;
    wlr_seat_set_keyboard(device->server->seat, wlr_keyboard_from_input_device(device->handle));
    wlr_seat_keyboard_notify_key(device->server->seat, event->time_msec, event->keycode, event->state);
}

static void keyboard_modifiers(struct wl_listener *listener, void *data) {
    (void)data;
    struct device *device = wl_container_of(listener, device, modifiers);
    struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device->handle);
    wlr_seat_set_keyboard(device->server->seat, keyboard);
    wlr_seat_keyboard_notify_modifiers(device->server->seat, &keyboard->modifiers);
}

static void device_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct device *device = wl_container_of(listener, device, destroy);
    if (device->handle->type == WLR_INPUT_DEVICE_KEYBOARD) {
        wl_list_remove(&device->key.link);
        wl_list_remove(&device->modifiers.link);
    }
    wl_list_remove(&device->link);
    wl_list_remove(&device->destroy.link);
    update_seat_devices(device->server);
    free(device);
}

static void new_input(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, new_input);
    struct wlr_input_device *handle = data;
    if (handle->type != WLR_INPUT_DEVICE_KEYBOARD && handle->type != WLR_INPUT_DEVICE_POINTER) {
        return;
    }
    struct device *device = calloc(1, sizeof(*device));
    if (!device) {
        return;
    }
    device->server = server;
    device->handle = handle;
    if (handle->type == WLR_INPUT_DEVICE_POINTER) {
        wlr_cursor_attach_input_device(server->cursor, handle);
    } else {
        struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(handle);
        struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        struct xkb_keymap *keymap = context
            ? xkb_keymap_new_from_names(context, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
        bool configured = keymap && wlr_keyboard_set_keymap(keyboard, keymap);
        xkb_keymap_unref(keymap);
        xkb_context_unref(context);
        if (!configured) {
            wlr_log(WLR_ERROR, "Could not configure keyboard %s", handle->name);
            free(device);
            return;
        }
        wlr_keyboard_set_repeat_info(keyboard, 25, 600);
        listen(&keyboard->events.key, &device->key, keyboard_key);
        listen(&keyboard->events.modifiers, &device->modifiers, keyboard_modifiers);
    }
    wl_list_insert(&server->devices, &device->link);
    listen(&handle->events.destroy, &device->destroy, device_destroy);
    update_seat_devices(server);
}

static struct window *pointer_window(struct server *server, struct wlr_surface **surface,
        double *sx, double *sy) {
    struct wlr_scene_node *node = wlr_scene_node_at(&server->scene->tree.node,
        server->cursor->x, server->cursor->y, sx, sy);
    if (!node || node->type != WLR_SCENE_NODE_BUFFER) {
        return NULL;
    }
    struct wlr_scene_surface *hit = wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
    if (!hit) {
        return NULL;
    }
    *surface = hit->surface;
    struct wlr_scene_tree *tree = node->parent;
    while (tree && !tree->node.data) {
        tree = tree->node.parent;
    }
    return tree ? tree->node.data : NULL;
}

static void pointer_motion(struct server *server, uint32_t time) {
    struct wlr_surface *surface = NULL;
    double sx, sy;
    pointer_window(server, &surface, &sx, &sy);
    if (!surface) {
        wlr_seat_pointer_notify_clear_focus(server->seat);
        wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
        return;
    }
    wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
    wlr_seat_pointer_notify_motion(server->seat, time, sx, sy);
}

static void cursor_motion(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, motion);
    struct wlr_pointer_motion_event *event = data;
    wlr_cursor_move(server->cursor, &event->pointer->base, event->delta_x, event->delta_y);
    pointer_motion(server, event->time_msec);
}

static void cursor_absolute_motion(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, absolute_motion);
    struct wlr_pointer_motion_absolute_event *event = data;
    wlr_cursor_warp_absolute(server->cursor, &event->pointer->base, event->x, event->y);
    pointer_motion(server, event->time_msec);
}

static void cursor_button(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, button);
    struct wlr_pointer_button_event *event = data;
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED &&
            !wlr_seat_pointer_has_grab(server->seat)) {
        pointer_motion(server, event->time_msec);
        struct wlr_surface *surface = NULL;
        double sx, sy;
        struct window *window = pointer_window(server, &surface, &sx, &sy);
        if (window) {
            focus_window(server, window);
        }
    }
    wlr_seat_pointer_notify_button(server->seat, event->time_msec, event->button, event->state);
    if (event->state == WL_POINTER_BUTTON_STATE_RELEASED &&
            !wlr_seat_pointer_has_grab(server->seat)) {
        pointer_motion(server, event->time_msec);
    }
}

static void cursor_axis(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, axis);
    struct wlr_pointer_axis_event *event = data;
    wlr_seat_pointer_notify_axis(server->seat, event->time_msec, event->orientation,
        event->delta, event->delta_discrete, event->source, event->relative_direction);
}

static void cursor_frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *server = wl_container_of(listener, server, frame);
    wlr_seat_pointer_notify_frame(server->seat);
}

static void set_cursor(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, set_cursor);
    struct wlr_seat_pointer_request_set_cursor_event *event = data;
    if (server->seat->pointer_state.focused_client == event->seat_client) {
        wlr_cursor_set_surface(server->cursor, event->surface, event->hotspot_x, event->hotspot_y);
    }
}

static void set_selection(struct wl_listener *listener, void *data) {
    struct server *server = wl_container_of(listener, server, set_selection);
    struct wlr_seat_request_set_selection_event *event = data;
    wlr_seat_set_selection(server->seat, event->source, event->serial);
}

static int stop(int signal, void *data) {
    (void)signal;
    wl_display_terminate(data);
    return 0;
}

int main(void) {
    wlr_log_init(WLR_INFO, NULL);
    struct server server = {0};
    int status = EXIT_FAILURE;
    bool listening = false;
    wl_list_init(&server.devices);
    wl_list_init(&server.mapped_windows);
    server.display = wl_display_create();
    if (!server.display) {
        return status;
    }
    struct wl_event_loop *loop = wl_display_get_event_loop(server.display);
    struct wlr_backend *backend = wlr_backend_autocreate(loop, NULL);
    if (!backend) {
        goto cleanup;
    }
    server.renderer = wlr_renderer_autocreate(backend);
    if (!server.renderer || !wlr_renderer_init_wl_display(server.renderer, server.display)) {
        goto cleanup;
    }
    server.allocator = wlr_allocator_autocreate(backend, server.renderer);
    server.layout = wlr_output_layout_create(server.display);
    server.scene = wlr_scene_create();
    if (!server.allocator || !server.layout || !server.scene) {
        goto cleanup;
    }
    server.scene_layout = wlr_scene_attach_output_layout(server.scene, server.layout);
    server.cursor = wlr_cursor_create();
    server.cursor_theme = wlr_xcursor_manager_create(NULL, 24);
    server.seat = wlr_seat_create(server.display, "seat0");
    if (!server.scene_layout || !server.cursor || !server.cursor_theme || !server.seat) {
        goto cleanup;
    }
    wlr_cursor_attach_output_layout(server.cursor, server.layout);
    wlr_cursor_set_xcursor(server.cursor, server.cursor_theme, "default");
    struct wlr_xdg_shell *xdg = wlr_xdg_shell_create(server.display, 3);
    if (!xdg || !wlr_compositor_create(server.display, 5, server.renderer)
            || !wlr_subcompositor_create(server.display)
            || !wlr_data_device_manager_create(server.display)) {
        goto cleanup;
    }

    listen(&backend->events.new_output, &server.new_output, new_output);
    listen(&backend->events.new_input, &server.new_input, new_input);
    listen(&xdg->events.new_toplevel, &server.new_toplevel, new_toplevel);
    listen(&xdg->events.new_popup, &server.new_popup, new_popup);
    listen(&server.cursor->events.motion, &server.motion, cursor_motion);
    listen(&server.cursor->events.motion_absolute, &server.absolute_motion, cursor_absolute_motion);
    listen(&server.cursor->events.button, &server.button, cursor_button);
    listen(&server.cursor->events.axis, &server.axis, cursor_axis);
    listen(&server.cursor->events.frame, &server.frame, cursor_frame);
    listen(&server.seat->events.request_set_cursor, &server.set_cursor, set_cursor);
    listen(&server.seat->events.request_set_selection, &server.set_selection, set_selection);
    listening = true;
    if (!wl_event_loop_add_signal(loop, SIGINT, stop, server.display)
            || !wl_event_loop_add_signal(loop, SIGTERM, stop, server.display)) {
        goto cleanup;
    }
    const char *socket = wl_display_add_socket_auto(server.display);
    if (!socket || !wlr_backend_start(backend)) {
        goto cleanup;
    }
    printf("WAYLAND_DISPLAY=%s\n", socket);
    fflush(stdout);
    wl_display_run(server.display);
    status = EXIT_SUCCESS;

cleanup:
    if (status != EXIT_SUCCESS) {
        wlr_log(WLR_ERROR, "Could not start the Mytop Wayland compositor");
    }
    wl_display_destroy_clients(server.display);
    if (listening) {
        wl_list_remove(&server.new_output.link);
        wl_list_remove(&server.new_input.link);
        wl_list_remove(&server.new_toplevel.link);
        wl_list_remove(&server.new_popup.link);
        wl_list_remove(&server.motion.link);
        wl_list_remove(&server.absolute_motion.link);
        wl_list_remove(&server.button.link);
        wl_list_remove(&server.axis.link);
        wl_list_remove(&server.frame.link);
        wl_list_remove(&server.set_cursor.link);
        wl_list_remove(&server.set_selection.link);
    }
    if (backend) {
        wlr_backend_destroy(backend);
    }
    if (server.cursor) {
        wlr_cursor_destroy(server.cursor);
    }
    if (server.cursor_theme) {
        wlr_xcursor_manager_destroy(server.cursor_theme);
    }
    if (server.scene) {
        wlr_scene_node_destroy(&server.scene->tree.node);
    }
    if (server.layout) {
        wlr_output_layout_destroy(server.layout);
    }
    if (server.allocator) {
        wlr_allocator_destroy(server.allocator);
    }
    if (server.renderer) {
        wlr_renderer_destroy(server.renderer);
    }
    wl_display_destroy(server.display);
    return status;
}
