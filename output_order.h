#pragma once

#include <stdbool.h>
#include <wayland-server-core.h>

struct output_order;

struct output_order_entry {
    struct wl_list link;
    const char *name;
    int priority;
    bool published, enabled;
};

struct output_order *output_order_create(struct wl_display *display, const char *preferred);
void output_order_destroy(struct output_order *order);
void output_order_update(struct output_order *order, struct output_order_entry *entry,
    const char *name, bool published, bool enabled);
// Changes the entry's priority and re-sorts it when it is published.
void output_order_set_priority(struct output_order *order, struct output_order_entry *entry, int priority);
