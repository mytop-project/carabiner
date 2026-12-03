#include "output_order.h"

#include <stdlib.h>
#include <string.h>

#include <wlr/util/log.h>

#include "kde-output-order-v1-server-protocol.h"

struct output_order {
    struct wl_global *global;
    struct wl_event_loop *loop;
    struct wl_event_source *pending;
    struct wl_list entries;
    struct wl_list bindings;
    const char *preferred;
};

struct output_order_binding {
    struct wl_list link;
    struct wl_resource *resource;
};

static void send_order(const struct output_order *order, struct wl_resource *resource) {
    const struct output_order_entry *entry;
    wl_list_for_each(entry, &order->entries, link) {
        kde_output_order_v1_send_output(resource, entry->name);
    }
    kde_output_order_v1_send_done(resource);
}

static void broadcast(void *data) {
    struct output_order *order = data;
    order->pending = NULL;
    const struct output_order_entry *primary =
        wl_list_empty(&order->entries) ? NULL : wl_container_of(order->entries.next, primary, link);
    if (primary && primary->enabled) {
        wlr_log(WLR_INFO, "Lavender primary display: %s", primary->name);
        if (order->preferred && strcmp(primary->name, order->preferred) != 0) {
            wlr_log(WLR_INFO, "Preferred display %s is unavailable, using %s",
                order->preferred, primary->name);
        }
    } else {
        wlr_log(WLR_INFO, "Lavender primary display: no enabled outputs");
    }
    size_t index = 0;
    const struct output_order_entry *entry;
    wl_list_for_each(entry, &order->entries, link) {
        wlr_log(WLR_INFO, "Lavender display order [%zu]: %s (%s, priority %d)",
            index++, entry->name, entry->enabled ? "enabled" : "disabled", entry->priority);
    }
    struct output_order_binding *binding;
    wl_list_for_each(binding, &order->bindings, link) {
        send_order(order, binding->resource);
    }
}

static void unbind(struct wl_resource *resource) {
    struct output_order_binding *binding = wl_resource_get_user_data(resource);
    wl_list_remove(&binding->link);
    free(binding);
}

static void destroy_resource(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct kde_output_order_v1_interface implementation = {
    .destroy = destroy_resource,
};

static void bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct output_order *order = data;
    struct output_order_binding *binding = calloc(1, sizeof(*binding));
    if (!binding) {
        wl_client_post_no_memory(client);
        return;
    }
    binding->resource = wl_resource_create(client, &kde_output_order_v1_interface, version, id);
    if (!binding->resource) {
        free(binding);
        wl_client_post_no_memory(client);
        return;
    }
    wl_list_insert(&order->bindings, &binding->link);
    wl_resource_set_implementation(binding->resource, &implementation, binding, unbind);
    send_order(order, binding->resource);
}

struct output_order *output_order_create(struct wl_display *display, const char *preferred) {
    struct output_order *order = calloc(1, sizeof(*order));
    if (!order) {
        return NULL;
    }
    order->loop = wl_display_get_event_loop(display);
    order->preferred = preferred;
    wl_list_init(&order->entries);
    wl_list_init(&order->bindings);
    order->global = wl_global_create(display, &kde_output_order_v1_interface, 1, order, bind);
    if (!order->global) {
        free(order);
        return NULL;
    }
    return order;
}

void output_order_destroy(struct output_order *order) {
    if (!order) {
        return;
    }
    if (order->pending) {
        wl_event_source_remove(order->pending);
    }
    struct output_order_binding *binding, *next;
    wl_list_for_each_safe(binding, next, &order->bindings, link) {
        wl_resource_destroy(binding->resource);
    }
    wl_global_destroy(order->global);
    free(order);
}

// Plasma matches the ordered names to every wl_output it can see. A disabled
// output may retain its global, so keep it in the list after enabled outputs.
static bool precedes(const struct output_order *order,
        const struct output_order_entry *first, const struct output_order_entry *second) {
    if (first->enabled != second->enabled) {
        return first->enabled;
    }
    if (first->enabled && order->preferred) {
        bool first_preferred = strcmp(first->name, order->preferred) == 0;
        bool second_preferred = strcmp(second->name, order->preferred) == 0;
        if (first_preferred != second_preferred) {
            return first_preferred;
        }
    }
    if (first->enabled && first->priority != second->priority) {
        return first->priority > 0 && (second->priority == 0 || first->priority < second->priority);
    }
    return strcmp(first->name, second->name) < 0;
}

static void insert_sorted(struct output_order *order, struct output_order_entry *entry) {
    struct wl_list *previous = &order->entries;
    struct output_order_entry *other;
    wl_list_for_each(other, &order->entries, link) {
        if (precedes(order, entry, other)) {
            break;
        }
        previous = &other->link;
    }
    wl_list_insert(previous, &entry->link);
}

static void schedule_broadcast(struct output_order *order) {
    // Coalesce related backend changes and send after the wl_output globals update.
    if (!order->pending) {
        order->pending = wl_event_loop_add_idle(order->loop, broadcast, order);
        if (!order->pending) {
            broadcast(order);
        }
    }
}

void output_order_update(struct output_order *order, struct output_order_entry *entry,
        const char *name, bool published, bool enabled) {
    if (!order || (entry->published == published && entry->enabled == enabled)) {
        return;
    }
    if (entry->published) {
        wl_list_remove(&entry->link);
    }
    entry->published = published;
    entry->enabled = enabled;
    if (published) {
        entry->name = name;
        insert_sorted(order, entry);
    }
    schedule_broadcast(order);
}

void output_order_set_priority(struct output_order *order, struct output_order_entry *entry, int priority) {
    if (!order || entry->priority == priority) {
        return;
    }
    entry->priority = priority;
    if (entry->published) {
        wl_list_remove(&entry->link);
        insert_sorted(order, entry);
        schedule_broadcast(order);
    }
}
