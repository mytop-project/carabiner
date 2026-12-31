#include "kglobalaccel_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Qt key codes. Plain values, so nothing from Qt is needed.
#define QT_SHIFT 0x02000000
#define QT_CTRL 0x04000000
#define QT_ALT 0x08000000
#define QT_META 0x10000000

int kglobalaccel_qt_key_from_keysym(uint32_t keysym) {
    if (keysym >= 'a' && keysym <= 'z') {
        return (int)(keysym - 'a' + 'A');
    }
    if (keysym >= 0x20 && keysym <= 0x7e) {
        return (int)keysym;
    }
    if (keysym >= 0xffbe && keysym <= 0xffbe + 34) { // F1 .. F35
        return 0x01000030 + (int)(keysym - 0xffbe);
    }
    switch (keysym) {
    case 0xff1b: return 0x01000000; // Escape
    case 0xff09: return 0x01000001; // Tab
    case 0xfe20: return 0x01000002; // ISO_Left_Tab, Qt's Backtab
    case 0xff08: return 0x01000003; // BackSpace
    case 0xff0d: return 0x01000004; // Return
    case 0xff8d: return 0x01000005; // KP_Enter
    case 0xff63: return 0x01000006; // Insert
    case 0xffff: return 0x01000007; // Delete
    case 0xff13: return 0x01000008; // Pause
    case 0xff61: return 0x01000009; // Print
    case 0xff50: return 0x01000010; // Home
    case 0xff57: return 0x01000011; // End
    case 0xff51: return 0x01000012; // Left
    case 0xff52: return 0x01000013; // Up
    case 0xff53: return 0x01000014; // Right
    case 0xff54: return 0x01000015; // Down
    case 0xff55: return 0x01000016; // Page_Up
    case 0xff56: return 0x01000017; // Page_Down
    case 0xff67: return 0x01000055; // Menu
    case 0x1008ff11: return 0x01000070; // AudioLowerVolume
    case 0x1008ff12: return 0x01000071; // AudioMute
    case 0x1008ff13: return 0x01000072; // AudioRaiseVolume
    case 0x1008ff14: return 0x01000080; // AudioPlay
    case 0x1008ff15: return 0x01000081; // AudioStop
    case 0x1008ff16: return 0x01000082; // AudioPrev
    case 0x1008ff17: return 0x01000083; // AudioNext
    default: return 0;
    }
}

int kglobalaccel_qt_combined(uint32_t keysym, uint32_t modifiers) {
    const int key = kglobalaccel_qt_key_from_keysym(keysym);
    if (!key) {
        return 0;
    }
    int combined = key;
    if (modifiers & KGLOBALACCEL_MOD_SHIFT) combined |= QT_SHIFT;
    if (modifiers & KGLOBALACCEL_MOD_CTRL) combined |= QT_CTRL;
    if (modifiers & KGLOBALACCEL_MOD_ALT) combined |= QT_ALT;
    if (modifiers & KGLOBALACCEL_MOD_LOGO) combined |= QT_META;
    return combined;
}

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <wlr/util/log.h>

#include "bus_call_log.h"
#include "caller_identity.h"

#define KGA_SERVICE "org.kde.kglobalaccel"
#define KGA_PATH "/kglobalaccel"
#define KGA_INTERFACE "org.kde.KGlobalAccel"
#define KGA_COMPONENT_INTERFACE "org.kde.kglobalaccel.Component"

#define MAX_COMPONENTS 256
#define MAX_ACTIONS 4096
#define MAX_KEYS 64
#define MAX_PRESSED 16

// SetShortcutFlag values of the interface.
#define FLAG_SET_PRESENT 0x2u
#define FLAG_NO_AUTOLOADING 0x4u
#define FLAG_IS_DEFAULT 0x8u

struct action {
    char *unique, *friendly;
    int *keys;
    size_t key_count;
    int *defaults;
    size_t default_count;
    bool inactive;  // its program is not running (setInactive, or loaded from the store): its keys stay reserved
    bool fresh;     // registered, but no keys set yet (GlobalShortcut::isFresh)
    // An action the compositor answers itself (as KWin does for its own components): run instead of a signal.
    kglobalaccel_internal_fn internal;
    void *internal_data;
};

struct component {
    char *unique, *friendly, *path;
    struct action **actions;
    size_t action_count;
    sd_bus_slot *slot;
};

struct pressed {
    uint32_t keycode;
    char *component, *action, *path;
    bool internal; // no globalShortcutReleased for it
};

struct kglobalaccel_host {
    struct wl_event_loop *loop;
    struct wl_event_source *source;
    struct kglobalaccel_host_callbacks callbacks;
    sd_bus *bus;
    sd_event *event;
    sd_bus_slot *slot;
    struct component **components;
    size_t component_count, total_actions;
    struct pressed pressed[MAX_PRESSED];
    bool blocked, trace;
    struct bus_call_log call_log;
    sd_bus_slot *call_log_slot;
    struct pending_call *pending; // guarded calls waiting for the person's answer
    bool loading;                 // reading the store: nothing is written back meanwhile
    // Modifier-only shortcuts, as kglobalacceld's GlobalShortcutsRegistry::keyEvent: the state and the
    // modifiers (Qt bits) of a press that so far had no other key, button or scroll.
    enum { MODIFIER_NORMAL, MODIFIER_PRESSING, MODIFIER_RELEASING } modifier_state;
    int current_modifiers;
};

// A guarded call held open while the compositor asks the person.
struct pending_call {
    struct kglobalaccel_host *host;
    sd_bus_message *message;
    enum kglobalaccel_guarded what;
    bool deciding, answered, allowed;
    struct pending_call *next;
};

static int guard(struct kglobalaccel_host *host, sd_bus_message *m, enum kglobalaccel_guarded what,
    const char *detail);
static void store_save(struct kglobalaccel_host *host);
static void store_load(struct kglobalaccel_host *host);

#define QT_MODIFIER_MASK ((int)0xfe000000u)
#define QT_KEY_SHIFT 0x01000020
#define QT_KEY_CONTROL 0x01000021
#define QT_KEY_META 0x01000022
#define QT_KEY_ALT 0x01000023
#define QT_KEY_SUPER_L 0x01000053
#define QT_KEY_SUPER_R 0x01000054

// The Qt modifier a modifier key's keysym stands for (Utils::keyToModifier), or 0.
static int modifier_for_keysym(uint32_t keysym) {
    switch (keysym) {
    case 0xffe1: case 0xffe2: return QT_SHIFT;          // Shift_L, Shift_R
    case 0xffe3: case 0xffe4: return QT_CTRL;           // Control_L, Control_R
    case 0xffe9: case 0xffea: return QT_ALT;            // Alt_L, Alt_R
    case 0xffe7: case 0xffe8: case 0xffeb: case 0xffec: // Meta_L, Meta_R, Super_L, Super_R
        return QT_META;
    default: return 0;
    }
}

static int qt_modifiers(uint32_t modifiers) {
    return kglobalaccel_qt_combined('a', modifiers) & QT_MODIFIER_MASK;
}

// kglobalacceld's normalizeKey: a modifier key becomes its modifier bit, and a combination of modifiers only is
// written with its last modifier as the key (Shift, then Alt, then Control, then Meta), so Meta alone is Key_Meta.
static int normalize_key(int combined) {
    int key = combined & ~QT_MODIFIER_MASK;
    int modifiers = combined & QT_MODIFIER_MASK;
    switch (key) {
    case QT_KEY_SHIFT: modifiers |= QT_SHIFT; key = 0; break;
    case QT_KEY_CONTROL: modifiers |= QT_CTRL; key = 0; break;
    case QT_KEY_ALT: modifiers |= QT_ALT; key = 0; break;
    case QT_KEY_META: case QT_KEY_SUPER_L: case QT_KEY_SUPER_R: modifiers |= QT_META; key = 0; break;
    default: break;
    }
    if (key) return key | modifiers;
    if (modifiers & QT_SHIFT) return QT_KEY_SHIFT | (modifiers & ~QT_SHIFT);
    if (modifiers & QT_ALT) return QT_KEY_ALT | (modifiers & ~QT_ALT);
    if (modifiers & QT_CTRL) return QT_KEY_CONTROL | (modifiers & ~QT_CTRL);
    if (modifiers & QT_META) return QT_KEY_META | (modifiers & ~QT_META);
    return modifiers;
}

static void free_action(struct action *action) {
    if (!action) return;
    free(action->unique);
    free(action->friendly);
    free(action->keys);
    free(action->defaults);
    free(action);
}

static void free_component(struct component *component) {
    if (!component) return;
    sd_bus_slot_unref(component->slot);
    for (size_t i = 0; i < component->action_count; i++) {
        free_action(component->actions[i]);
    }
    free(component->actions);
    free(component->unique);
    free(component->friendly);
    free(component->path);
    free(component);
}

static void clear_pressed(struct pressed *entry) {
    free(entry->component);
    free(entry->action);
    free(entry->path);
    memset(entry, 0, sizeof(*entry));
}

static struct component *find_component(const struct kglobalaccel_host *host, const char *unique) {
    for (size_t i = 0; i < host->component_count; i++) {
        if (!strcmp(host->components[i]->unique, unique)) return host->components[i];
    }
    return NULL;
}

static struct action *find_action(const struct component *component, const char *unique) {
    for (size_t i = 0; i < component->action_count; i++) {
        if (!strcmp(component->actions[i]->unique, unique)) return component->actions[i];
    }
    return NULL;
}

static const sd_bus_vtable component_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_SIGNAL("globalShortcutPressed", "ssx", 0),
    SD_BUS_SIGNAL("globalShortcutReleased", "ssx", 0),
    SD_BUS_SIGNAL("globalShortcutRepeated", "ssx", 0),
    SD_BUS_VTABLE_END,
};

static char *component_path(const char *unique) {
    static const char prefix[] = "/component/";
    char *path = malloc(sizeof(prefix) + strlen(unique) + 1);
    if (!path) return NULL;
    strcpy(path, prefix);
    char *out = path + sizeof(prefix) - 1;
    for (const char *p = unique; *p; p++) {
        const bool plain = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_';
        *out++ = plain ? *p : '_';
    }
    if (!*unique) *out++ = '_';
    *out = '\0';
    return path;
}

static struct component *ensure_component(struct kglobalaccel_host *host, const char *unique, const char *friendly) {
    struct component *component = find_component(host, unique);
    if (component) {
        if (friendly && *friendly && strcmp(friendly, component->friendly)) {
            char *copy = strdup(friendly);
            if (copy) {
                free(component->friendly);
                component->friendly = copy;
            }
        }
        return component;
    }
    if (host->component_count >= MAX_COMPONENTS || !*unique) return NULL;
    component = calloc(1, sizeof(*component));
    if (!component) return NULL;
    component->unique = strdup(unique);
    component->friendly = strdup(friendly && *friendly ? friendly : unique);
    component->path = component_path(unique);
    struct component **grown = realloc(host->components, (host->component_count + 1) * sizeof(*grown));
    if (!component->unique || !component->friendly || !component->path || !grown
            || sd_bus_add_object_vtable(host->bus, &component->slot, component->path,
                KGA_COMPONENT_INTERFACE, component_vtable, component) < 0) {
        if (grown) host->components = grown;
        free_component(component);
        return NULL;
    }
    host->components = grown;
    host->components[host->component_count++] = component;
    return component;
}

static struct action *ensure_action(struct kglobalaccel_host *host, struct component *component,
        const char *unique, const char *friendly) {
    struct action *action = find_action(component, unique);
    if (action) {
        if (friendly && *friendly && strcmp(friendly, action->friendly)) {
            char *copy = strdup(friendly);
            if (copy) {
                free(action->friendly);
                action->friendly = copy;
            }
        }
        return action;
    }
    if (host->total_actions >= MAX_ACTIONS) return NULL;
    action = calloc(1, sizeof(*action));
    struct action **grown = realloc(component->actions, (component->action_count + 1) * sizeof(*grown));
    if (!action || !grown) {
        free(action);
        return NULL;
    }
    component->actions = grown;
    action->unique = strdup(unique);
    action->friendly = strdup(friendly && *friendly ? friendly : unique);
    action->fresh = true;
    if (!action->unique || !action->friendly) {
        free_action(action);
        return NULL;
    }
    component->actions[component->action_count++] = action;
    host->total_actions++;
    return action;
}

// The four strings that name an action: component, action, and their
// friendly names.
struct action_id {
    char *part[4];
    size_t count;
};

static void free_action_id(struct action_id *id) {
    for (size_t i = 0; i < 4; i++) free(id->part[i]);
    memset(id, 0, sizeof(*id));
}

static int read_action_id(sd_bus_message *m, struct action_id *id) {
    memset(id, 0, sizeof(*id));
    int r = sd_bus_message_enter_container(m, 'a', "s");
    if (r < 0) return r;
    const char *text;
    while ((r = sd_bus_message_read_basic(m, 's', &text)) > 0) {
        if (id->count < 4) {
            id->part[id->count] = strdup(text);
            if (!id->part[id->count]) {
                free_action_id(id);
                return -ENOMEM;
            }
            id->count++;
        }
    }
    if (r < 0) {
        free_action_id(id);
        return r;
    }
    r = sd_bus_message_exit_container(m);
    if (r < 0) {
        free_action_id(id);
        return r;
    }
    for (size_t i = id->count; i < 4; i++) {
        id->part[i] = strdup("");
        if (!id->part[i]) {
            free_action_id(id);
            return -ENOMEM;
        }
    }
    return id->count >= 2 ? 0 : -EINVAL;
}

// "ai": a list of Qt key codes.
static int read_ints(sd_bus_message *m, int **keys, size_t *count) {
    *keys = NULL;
    *count = 0;
    int r = sd_bus_message_enter_container(m, 'a', "i");
    if (r < 0) return r;
    int value;
    while ((r = sd_bus_message_read_basic(m, 'i', &value)) > 0) {
        if (*count < MAX_KEYS) {
            int *grown = realloc(*keys, (*count + 1) * sizeof(**keys));
            if (!grown) {
                free(*keys);
                *keys = NULL;
                return -ENOMEM;
            }
            *keys = grown;
            (*keys)[(*count)++] = value;
        }
    }
    if (r < 0) {
        free(*keys);
        *keys = NULL;
        return r;
    }
    return sd_bus_message_exit_container(m);
}

// "(ai)": one key sequence. Only a sequence of a single key is kept; the first
// key is returned through `key`, or 0 for a chord or an empty sequence.
static int read_sequence(sd_bus_message *m, int *key) {
    int *list;
    size_t count;
    int r = sd_bus_message_enter_container(m, 'r', "ai");
    if (r < 0) return r;
    r = read_ints(m, &list, &count);
    if (r < 0) return r;
    *key = 0;
    if (count > 0 && list[0]) {
        bool chord = false;
        for (size_t i = 1; i < count; i++) chord = chord || list[i];
        if (!chord) *key = list[0];
    }
    free(list);
    return sd_bus_message_exit_container(m);
}

// "a(ai)": a set of key sequences.
static int read_sequences(sd_bus_message *m, int **keys, size_t *count) {
    *keys = NULL;
    *count = 0;
    int r = sd_bus_message_enter_container(m, 'a', "(ai)");
    if (r < 0) return r;
    while ((r = sd_bus_message_at_end(m, 0)) == 0) {
        int key;
        r = read_sequence(m, &key);
        if (r < 0) {
            free(*keys);
            *keys = NULL;
            return r;
        }
        if (key && *count < MAX_KEYS) {
            int *grown = realloc(*keys, (*count + 1) * sizeof(**keys));
            if (!grown) {
                free(*keys);
                *keys = NULL;
                return -ENOMEM;
            }
            *keys = grown;
            (*keys)[(*count)++] = key;
        }
    }
    if (r < 0) {
        free(*keys);
        *keys = NULL;
        return r;
    }
    return sd_bus_message_exit_container(m);
}

static int append_ints(sd_bus_message *reply, const int *keys, size_t count) {
    int r = sd_bus_message_open_container(reply, 'a', "i");
    for (size_t i = 0; r >= 0 && i < count; i++) r = sd_bus_message_append_basic(reply, 'i', &keys[i]);
    return r < 0 ? r : sd_bus_message_close_container(reply);
}

static int append_sequence(sd_bus_message *reply, int key) {
    const int zero = 0;
    int r = sd_bus_message_open_container(reply, 'r', "ai");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "i");
    if (r >= 0) r = sd_bus_message_append_basic(reply, 'i', &key);
    for (int i = 1; r >= 0 && i < 4; i++) r = sd_bus_message_append_basic(reply, 'i', &zero);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    return r < 0 ? r : sd_bus_message_close_container(reply);
}

static int append_sequences(sd_bus_message *reply, const int *keys, size_t count) {
    int r = sd_bus_message_open_container(reply, 'a', "(ai)");
    for (size_t i = 0; r >= 0 && i < count; i++) r = append_sequence(reply, keys[i]);
    return r < 0 ? r : sd_bus_message_close_container(reply);
}

static int append_action_id(sd_bus_message *reply, const struct component *component, const struct action *action) {
    const char *parts[4] = {component->unique, action->unique, component->friendly, action->friendly};
    int r = sd_bus_message_open_container(reply, 'a', "s");
    for (size_t i = 0; r >= 0 && i < 4; i++) r = sd_bus_message_append_basic(reply, 's', parts[i]);
    return r < 0 ? r : sd_bus_message_close_container(reply);
}

static bool key_taken_by_other(const struct kglobalaccel_host *host, int key, const struct action *self) {
    for (size_t c = 0; c < host->component_count; c++) {
        for (size_t a = 0; a < host->components[c]->action_count; a++) {
            const struct action *other = host->components[c]->actions[a];
            // A program that is not running keeps its keys (GlobalShortcutsRegistry::getShortcutByKey).
            if (other == self) continue;
            for (size_t k = 0; k < other->key_count; k++) {
                if (other->keys[k] == key) return true;
            }
        }
    }
    return false;
}

static bool replace_list(int **target, size_t *target_count, const int *keys, size_t count) {
    int *copy = NULL;
    if (count) {
        copy = malloc(count * sizeof(*copy));
        if (!copy) return false;
        memcpy(copy, keys, count * sizeof(*copy));
    }
    free(*target);
    *target = copy;
    *target_count = count;
    return true;
}

// Keys of `action` after dropping ones another action already holds. Writes the
// kept keys back to `keys` and returns how many.
static size_t apply_keys(struct kglobalaccel_host *host, struct action *action, int *keys, size_t count,
        uint32_t flags) {
    if (flags & FLAG_IS_DEFAULT) {
        replace_list(&action->defaults, &action->default_count, keys, count);
        return count;
    }
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        bool duplicate = false;
        for (size_t j = 0; j < kept; j++) duplicate = duplicate || keys[j] == keys[i];
        if (!keys[i] || duplicate) continue;
        if (key_taken_by_other(host, keys[i], action)) {
            // The caller learns it from the keys in the reply (and the owner from yourShortcutGotChanged); the log
            // says who holds the key.
            const struct component *owner = NULL;
            const struct action *holder = NULL;
            for (size_t c = 0; c < host->component_count && !holder; c++) {
                for (size_t a = 0; a < host->components[c]->action_count && !holder; a++) {
                    const struct action *other = host->components[c]->actions[a];
                    for (size_t k = 0; other != action && k < other->key_count; k++) {
                        if (other->keys[k] == keys[i]) {
                            owner = host->components[c];
                            holder = other;
                            break;
                        }
                    }
                }
            }
            wlr_log(WLR_INFO, "Shortcut host: key 0x%x for %s is held by %s/%s%s", (unsigned)keys[i], action->unique,
                owner ? owner->unique : "?", holder ? holder->unique : "?",
                holder && holder->inactive ? " (not running)" : "");
            continue;
        }
        keys[kept++] = keys[i];
    }
    if (replace_list(&action->keys, &action->key_count, keys, kept)) {
        action->inactive = false;
        action->fresh = false;
    } else {
        kept = 0;
    }
    return kept;
}

static int reply_ok(sd_bus_message *m) {
    const int r = sd_bus_reply_method_return(m, NULL);
    return r < 0 ? r : 1;
}

static int bad_arguments(sd_bus_message *m) {
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Unusable arguments (signature %s)",
        sd_bus_message_get_signature(m, 1));
}

static int method_register(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kglobalaccel_host *host = userdata;
    struct action_id id;
    if (read_action_id(m, &id) < 0) return reply_ok(m); // the interface ignores a short id
    struct component *component = ensure_component(host, id.part[0], id.part[2]);
    if (component) ensure_action(host, component, id.part[1], id.part[3]);
    free_action_id(&id);
    return reply_ok(m);
}

static int method_unregister_id(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kglobalaccel_host *host = userdata;
    struct action_id id;
    if (read_action_id(m, &id) < 0) return reply_ok(m);
    struct component *component = find_component(host, id.part[0]);
    if (component) {
        for (size_t i = 0; i < component->action_count; i++) {
            if (!strcmp(component->actions[i]->unique, id.part[1])) {
                free_action(component->actions[i]);
                memmove(&component->actions[i], &component->actions[i + 1],
                    (component->action_count - i - 1) * sizeof(*component->actions));
                component->action_count--;
                host->total_actions--;
                store_save(host);
                break;
            }
        }
    }
    free_action_id(&id);
    return reply_ok(m);
}

static int method_unregister_pair(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kglobalaccel_host *host = userdata;
    const char *component_name, *action_name;
    if (sd_bus_message_read(m, "ss", &component_name, &action_name) < 0) return bad_arguments(m);
    bool removed = false;
    struct component *component = find_component(host, component_name);
    if (component) {
        for (size_t i = 0; i < component->action_count; i++) {
            if (!strcmp(component->actions[i]->unique, action_name)) {
                free_action(component->actions[i]);
                memmove(&component->actions[i], &component->actions[i + 1],
                    (component->action_count - i - 1) * sizeof(*component->actions));
                component->action_count--;
                host->total_actions--;
                removed = true;
                store_save(host);
                break;
            }
        }
    }
    return sd_bus_reply_method_return(m, "b", removed) < 0 ? -EIO : 1;
}

// Shared body of setShortcut and setShortcutKeys. `legacy` selects "ai" over "a(ai)".
static int set_shortcut(sd_bus_message *m, void *userdata, bool legacy) {
    struct kglobalaccel_host *host = userdata;
    struct action_id id;
    int *keys = NULL;
    size_t count = 0;
    uint32_t flags = 0;
    if (read_action_id(m, &id) < 0) return bad_arguments(m);
    int r = legacy ? read_ints(m, &keys, &count) : read_sequences(m, &keys, &count);
    if (r >= 0) r = sd_bus_message_read_basic(m, 'u', &flags);
    if (r < 0) {
        free_action_id(&id);
        free(keys);
        return bad_arguments(m);
    }
    struct component *component = ensure_component(host, id.part[0], id.part[2]);
    struct action *action = component ? ensure_action(host, component, id.part[1], id.part[3]) : NULL;
    const int *answer = keys;
    size_t kept = 0;
    if (action && !(flags & FLAG_IS_DEFAULT) && !(flags & FLAG_NO_AUTOLOADING) && !action->fresh) {
        // Autoloading (KGlobalAccelD::setShortcut): an action that already has keys keeps them, so a program starting
        // again never puts its own defaults back over what the person chose. The reply carries the keys it has.
        if (flags & FLAG_SET_PRESENT) action->inactive = false;
        answer = action->keys;
        kept = action->key_count;
    } else if (action) {
        kept = apply_keys(host, action, keys, count, flags);
        store_save(host);
    }
    sd_bus_message *reply = NULL;
    r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = legacy ? append_ints(reply, answer, kept) : append_sequences(reply, answer, kept);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    free_action_id(&id);
    free(keys);
    return r < 0 ? r : 1;
}

static int method_set_shortcut(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return set_shortcut(m, userdata, true);
}

static int method_set_shortcut_keys(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return set_shortcut(m, userdata, false);
}

static int apply_foreign(struct kglobalaccel_host *host, sd_bus_message *m, bool legacy) {
    struct action_id id;
    int *keys = NULL;
    size_t count = 0;
    if (read_action_id(m, &id) < 0) return bad_arguments(m);
    if ((legacy ? read_ints(m, &keys, &count) : read_sequences(m, &keys, &count)) < 0) {
        free_action_id(&id);
        return bad_arguments(m);
    }
    struct component *component = find_component(host, id.part[0]);
    struct action *action = component ? find_action(component, id.part[1]) : NULL;
    if (action) {
        const bool was_inactive = action->inactive;
        const size_t kept = apply_keys(host, action, keys, count, 0);
        action->inactive = was_inactive; // a rebinding does not start the program
        store_save(host);
        // KGlobalAccelD::setForeignShortcut: the owner hears which keys it ended up with, refused ones left out.
        sd_bus_message *signal = NULL;
        int r = sd_bus_message_new_signal(host->bus, &signal, KGA_PATH, KGA_INTERFACE,
            legacy ? "yourShortcutGotChanged" : "yourShortcutsChanged");
        if (r >= 0) r = append_action_id(signal, component, action);
        if (r >= 0) r = legacy ? append_ints(signal, keys, kept) : append_sequences(signal, keys, kept);
        if (r >= 0) r = sd_bus_send(NULL, signal, NULL);
        sd_bus_message_unref(signal);
        if (r < 0) wlr_log(WLR_DEBUG, "Could not tell %s that its shortcut changed", component->unique);
    }
    free_action_id(&id);
    free(keys);
    return reply_ok(m);
}

// Changing another program's shortcut is guarded; a shortcut that does not exist changes nothing and asks nothing.
static int set_foreign(sd_bus_message *m, void *userdata, bool legacy) {
    struct kglobalaccel_host *host = userdata;
    struct action_id id;
    if (read_action_id(m, &id) < 0) return bad_arguments(m);
    struct component *component = find_component(host, id.part[0]);
    struct action *action = component ? find_action(component, id.part[1]) : NULL;
    char detail[160];
    snprintf(detail, sizeof(detail), "Shortcut \"%s\" of \"%s\"", id.part[1], id.part[0]);
    free_action_id(&id);
    if (!action) return reply_ok(m);
    if (sd_bus_message_rewind(m, true) < 0) return bad_arguments(m);
    const int r = guard(host, m, KGLOBALACCEL_GUARD_FOREIGN, detail);
    if (r <= 0) return r < 0 ? r : 1;
    if (sd_bus_message_rewind(m, true) < 0) return bad_arguments(m);
    return apply_foreign(host, m, legacy);
}

static int method_set_foreign(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return set_foreign(m, userdata, true);
}

static int method_set_foreign_keys(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return set_foreign(m, userdata, false);
}

// Shared body of the four getters: which list, and in which wire form.
static int get_keys(sd_bus_message *m, void *userdata, bool defaults, bool legacy) {
    struct kglobalaccel_host *host = userdata;
    struct action_id id;
    if (read_action_id(m, &id) < 0) return bad_arguments(m);
    const struct component *component = find_component(host, id.part[0]);
    const struct action *action = component ? find_action(component, id.part[1]) : NULL;
    const int *keys = action ? (defaults ? action->defaults : action->keys) : NULL;
    const size_t count = action ? (defaults ? action->default_count : action->key_count) : 0;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = legacy ? append_ints(reply, keys, count) : append_sequences(reply, keys, count);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    free_action_id(&id);
    return r < 0 ? r : 1;
}

static int method_shortcut(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return get_keys(m, userdata, false, true);
}

static int method_shortcut_keys(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return get_keys(m, userdata, false, false);
}

static int method_default_shortcut(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return get_keys(m, userdata, true, true);
}

static int method_default_shortcut_keys(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return get_keys(m, userdata, true, false);
}

static int method_get_component(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    const char *name;
    if (sd_bus_message_read(m, "s", &name) < 0) return bad_arguments(m);
    const struct component *component = find_component(userdata, name);
    if (!component) {
        return sd_bus_reply_method_errorf(m, "org.kde.kglobalaccel.NoSuchComponent",
            "The component '%s' doesn't exist.", name);
    }
    return sd_bus_reply_method_return(m, "o", component->path) < 0 ? -EIO : 1;
}

static int method_all_components(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    const struct kglobalaccel_host *host = userdata;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "o");
    for (size_t i = 0; r >= 0 && i < host->component_count; i++) {
        r = sd_bus_message_append_basic(reply, 'o', host->components[i]->path);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

// The first action of every component stands for the component ("main
// components"), the same shape the interface returns.
static int method_all_main_components(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    const struct kglobalaccel_host *host = userdata;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "as");
    for (size_t i = 0; r >= 0 && i < host->component_count; i++) {
        const struct component *component = host->components[i];
        const char *parts[4] = {component->unique, "", component->friendly, ""};
        r = sd_bus_message_open_container(reply, 'a', "s");
        for (size_t j = 0; r >= 0 && j < 4; j++) r = sd_bus_message_append_basic(reply, 's', parts[j]);
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

static int method_all_actions(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct action_id id;
    if (read_action_id(m, &id) < 0) return bad_arguments(m);
    const struct component *component = find_component(userdata, id.part[0]);
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "as");
    for (size_t i = 0; r >= 0 && component && i < component->action_count; i++) {
        r = append_action_id(reply, component, component->actions[i]);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    free_action_id(&id);
    return r < 0 ? r : 1;
}

static int reply_owner_of_key(sd_bus_message *m, const struct kglobalaccel_host *host, int key) {
    const struct component *owner = NULL;
    const struct action *owned = NULL;
    for (size_t c = 0; key && !owned && c < host->component_count; c++) {
        const struct component *component = host->components[c];
        for (size_t a = 0; !owned && a < component->action_count; a++) {
            const struct action *action = component->actions[a];
            for (size_t k = 0; k < action->key_count; k++) {
                if (action->keys[k] == key) {
                    owner = component;
                    owned = action;
                    break;
                }
            }
        }
    }
    // Keys are exclusive, so at most one action answers; none gives an empty list.
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0 && owned) {
        r = append_action_id(reply, owner, owned);
    } else if (r >= 0) {
        r = sd_bus_message_open_container(reply, 'a', "s");
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

static int method_action(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    int key;
    if (sd_bus_message_read(m, "i", &key) < 0) return bad_arguments(m);
    return reply_owner_of_key(m, userdata, key);
}

static int method_action_list(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    int key;
    if (read_sequence(m, &key) < 0) return bad_arguments(m);
    return reply_owner_of_key(m, userdata, key);
}

static bool available_for(const struct kglobalaccel_host *host, int key, const char *component_name) {
    for (size_t c = 0; c < host->component_count; c++) {
        const struct component *component = host->components[c];
        if (!strcmp(component->unique, component_name)) continue;
        for (size_t a = 0; a < component->action_count; a++) {
            const struct action *action = component->actions[a];
            for (size_t k = 0; k < action->key_count; k++) {
                if (action->keys[k] == key) return false;
            }
        }
    }
    return true;
}

static int method_is_available(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    int key;
    const char *component;
    if (sd_bus_message_read(m, "is", &key, &component) < 0) return bad_arguments(m);
    return sd_bus_reply_method_return(m, "b", (int)available_for(userdata, key, component)) < 0 ? -EIO : 1;
}

static int method_sequence_available(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    int key;
    const char *component;
    if (read_sequence(m, &key) < 0 || sd_bus_message_read(m, "s", &component) < 0) return bad_arguments(m);
    return sd_bus_reply_method_return(m, "b", (int)available_for(userdata, key, component)) < 0 ? -EIO : 1;
}

static int method_set_inactive(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct action_id id;
    if (read_action_id(m, &id) < 0) return reply_ok(m);
    struct component *component = find_component(userdata, id.part[0]);
    struct action *action = component ? find_action(component, id.part[1]) : NULL;
    if (action) action->inactive = true;
    free_action_id(&id);
    return reply_ok(m);
}

static int deny_guarded(sd_bus_message *m, enum kglobalaccel_guarded what) {
    const int r = sd_bus_reply_method_errorf(m, SD_BUS_ERROR_ACCESS_DENIED, what == KGLOBALACCEL_GUARD_BLOCK
        ? "Not allowed to block global shortcuts" : "Not allowed to change another program's shortcuts");
    return r < 0 ? r : 0;
}

static const char *guarded_name(enum kglobalaccel_guarded what) {
    return what == KGLOBALACCEL_GUARD_BLOCK ? "blockGlobalShortcuts" : "setForeignShortcut";
}

static void unlink_pending(struct pending_call *call) {
    for (struct pending_call **link = &call->host->pending; *link; link = &(*link)->next) {
        if (*link == call) {
            *link = call->next;
            return;
        }
    }
}

static void free_pending(struct pending_call *call) {
    unlink_pending(call);
    sd_bus_message_unref(call->message);
    free(call);
}

// Carries out a guarded call the person allowed, from the start of its arguments.
static void run_guarded(struct kglobalaccel_host *host, sd_bus_message *m, enum kglobalaccel_guarded what) {
    if (sd_bus_message_rewind(m, true) < 0) {
        bad_arguments(m);
        return;
    }
    if (what == KGLOBALACCEL_GUARD_BLOCK) {
        int blocked;
        if (sd_bus_message_read(m, "b", &blocked) < 0) {
            bad_arguments(m);
            return;
        }
        host->blocked = blocked;
        reply_ok(m);
    } else {
        const char *member = sd_bus_message_get_member(m);
        apply_foreign(host, m, member && strcmp(member, "setForeignShortcut") == 0);
    }
}

static void finish_pending(struct pending_call *call, bool allowed) {
    if (allowed) {
        wlr_log(WLR_INFO, "%s allowed by the person", guarded_name(call->what));
        run_guarded(call->host, call->message, call->what);
    } else {
        wlr_log(WLR_INFO, "%s refused by the person or the rules", guarded_name(call->what));
        deny_guarded(call->message, call->what);
    }
    free_pending(call);
}

static void pending_answer(void *data, bool allowed) {
    struct pending_call *call = data;
    if (!call || call->answered) return;
    call->answered = true;
    call->allowed = allowed;
    if (!call->deciding) finish_pending(call, allowed);
}

// Returns 1 when the call may go ahead now, 0 when it was refused or is waiting for the person (the reply is sent
// or will be), or a negative error.
static int guard(struct kglobalaccel_host *host, sd_bus_message *m, enum kglobalaccel_guarded what,
        const char *detail) {
    if (!host->callbacks.access) return 1;
    struct caller_identity caller;
    char who[320];
    if (!caller_identity_from_message(m, &caller)) {
        wlr_log(WLR_ERROR, "%s refused: the bus could not say who asked", guarded_name(what));
        return deny_guarded(m, what);
    }
    caller_identity_describe(&caller, who, sizeof(who));
    struct pending_call *call = calloc(1, sizeof(*call));
    if (!call) return deny_guarded(m, what);
    call->host = host;
    call->message = sd_bus_message_ref(m);
    call->what = what;
    call->deciding = true;
    call->next = host->pending;
    host->pending = call;
    const enum kglobalaccel_access verdict = host->callbacks.access(host->callbacks.data, &caller, what,
        detail ? detail : "", pending_answer, call);
    call->deciding = false;
    if (verdict == KGLOBALACCEL_ASK) {
        wlr_log(WLR_INFO, "%s: asking the person about %s", guarded_name(what), who);
        if (call->answered) finish_pending(call, call->allowed);
        return 0;
    }
    free_pending(call);
    if (verdict == KGLOBALACCEL_ALLOW) return 1;
    wlr_log(WLR_ERROR, "%s refused for %s", guarded_name(what), who);
    return deny_guarded(m, what);
}

static int method_block(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kglobalaccel_host *host = userdata;
    int blocked;
    if (sd_bus_message_read(m, "b", &blocked) < 0) return bad_arguments(m);
    if (blocked) {
        // Silencing every hotkey, the lock key included, is not something any program may do.
        const int r = guard(host, m, KGLOBALACCEL_GUARD_BLOCK, "");
        if (r <= 0) return r < 0 ? r : 1;
    }
    host->blocked = blocked;
    return reply_ok(m);
}

// Contexts are not modelled: every action lives in the default context.
static int method_activate_context(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata;
    (void)error;
    return reply_ok(m);
}

static const sd_bus_vtable host_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("doRegister", "as", "", method_register, 0),
    SD_BUS_METHOD("unRegister", "as", "", method_unregister_id, 0),
    SD_BUS_METHOD("unregister", "ss", "b", method_unregister_pair, 0),
    SD_BUS_METHOD("setShortcut", "asaiu", "ai", method_set_shortcut, 0),
    SD_BUS_METHOD("setShortcutKeys", "asa(ai)u", "a(ai)", method_set_shortcut_keys, 0),
    SD_BUS_METHOD("setForeignShortcut", "asai", "", method_set_foreign, 0),
    SD_BUS_METHOD("setForeignShortcutKeys", "asa(ai)", "", method_set_foreign_keys, 0),
    SD_BUS_METHOD("shortcut", "as", "ai", method_shortcut, 0),
    SD_BUS_METHOD("shortcutKeys", "as", "a(ai)", method_shortcut_keys, 0),
    SD_BUS_METHOD("defaultShortcut", "as", "ai", method_default_shortcut, 0),
    SD_BUS_METHOD("defaultShortcutKeys", "as", "a(ai)", method_default_shortcut_keys, 0),
    SD_BUS_METHOD("getComponent", "s", "o", method_get_component, 0),
    SD_BUS_METHOD("allComponents", "", "ao", method_all_components, 0),
    SD_BUS_METHOD("allMainComponents", "", "aas", method_all_main_components, 0),
    SD_BUS_METHOD("allActionsForComponent", "as", "aas", method_all_actions, 0),
    SD_BUS_METHOD("action", "i", "as", method_action, 0),
    SD_BUS_METHOD("actionList", "(ai)", "as", method_action_list, 0),
    SD_BUS_METHOD("isGlobalShortcutAvailable", "is", "b", method_is_available, 0),
    SD_BUS_METHOD("globalShortcutAvailable", "(ai)s", "b", method_sequence_available, 0),
    SD_BUS_METHOD("setInactive", "as", "", method_set_inactive, 0),
    SD_BUS_METHOD("blockGlobalShortcuts", "b", "", method_block, 0),
    SD_BUS_METHOD("activateGlobalShortcutContext", "ss", "", method_activate_context, 0),
    SD_BUS_SIGNAL("yourShortcutGotChanged", "asai", 0),
    SD_BUS_SIGNAL("yourShortcutsChanged", "asa(ai)", 0),
    SD_BUS_VTABLE_END,
};

static int bus_ready(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct kglobalaccel_host *host = data;
    while (sd_event_run(host->event, 0) > 0) {
    }
    return 0;
}

struct kglobalaccel_host *kglobalaccel_host_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const struct kglobalaccel_host_callbacks *callbacks) {
    struct kglobalaccel_host *host = calloc(1, sizeof(*host));
    if (!host) return NULL;
    host->loop = loop;
    host->bus = sd_bus_ref(sd_bus_handle);
    if (callbacks) host->callbacks = *callbacks;
    if (sd_event_new(&host->event) < 0 || sd_bus_attach_event(host->bus, host->event, 0) < 0
            || sd_bus_add_object_vtable(host->bus, &host->slot, KGA_PATH, KGA_INTERFACE, host_vtable, host) < 0) {
        kglobalaccel_host_destroy(host);
        return NULL;
    }
    bus_call_log_init(&host->call_log, KGA_SERVICE, host->bus, &host->call_log_slot);
    store_load(host);
    host->source = wl_event_loop_add_fd(loop, sd_event_get_fd(host->event), WL_EVENT_READABLE, bus_ready, host);
    if (!host->source) {
        kglobalaccel_host_destroy(host);
        return NULL;
    }
    bus_ready(-1, 0, host);
    return host;
}

struct kglobalaccel_host *kglobalaccel_host_create(struct wl_event_loop *loop,
        const struct kglobalaccel_host_callbacks *callbacks) {
    sd_bus *bus = NULL;
    int r = sd_bus_open_user(&bus);
    if (r < 0) {
        wlr_log(WLR_INFO, "No session bus for the global shortcut host: %s", strerror(-r));
        return NULL;
    }
    struct kglobalaccel_host *host = kglobalaccel_host_create_on_bus(loop, bus, callbacks);
    if (!host) {
        sd_bus_flush_close_unref(bus);
        return NULL;
    }
    // The host holds its own reference; the request can only be made once the
    // event loop is attached so the answer is processed.
    r = sd_bus_request_name(host->bus, KGA_SERVICE, 0);
    sd_bus_unref(bus);
    if (r < 0) {
        wlr_log(WLR_INFO, "Not serving " KGA_SERVICE " (%s); another process may own it", strerror(-r));
        kglobalaccel_host_destroy(host);
        return NULL;
    }
    wlr_log(WLR_INFO, "Serving " KGA_SERVICE " on the session bus");
    return host;
}

void kglobalaccel_host_destroy(struct kglobalaccel_host *host) {
    if (!host) return;
    // The compositor answers or forgets its questions before this; anything left goes unanswered with the bus.
    while (host->pending) free_pending(host->pending);
    if (host->source) wl_event_source_remove(host->source);
    for (size_t i = 0; i < MAX_PRESSED; i++) clear_pressed(&host->pressed[i]);
    sd_bus_slot_unref(host->slot);
    sd_bus_slot_unref(host->call_log_slot);
    bus_call_log_finish(&host->call_log);
    for (size_t i = 0; i < host->component_count; i++) free_component(host->components[i]);
    free(host->components);
    if (host->bus) {
        sd_bus_detach_event(host->bus);
        sd_bus_flush_close_unref(host->bus);
    }
    sd_event_unref(host->event);
    free(host);
}

void kglobalaccel_host_set_trace(struct kglobalaccel_host *host, bool trace) {
    if (host) host->trace = trace;
}

bool kglobalaccel_host_active(const struct kglobalaccel_host *host) {
    if (!host || host->blocked) return false;
    for (size_t c = 0; c < host->component_count; c++) {
        for (size_t a = 0; a < host->components[c]->action_count; a++) {
            const struct action *action = host->components[c]->actions[a];
            if (!action->inactive && action->key_count) return true;
        }
    }
    for (size_t i = 0; i < MAX_PRESSED; i++) {
        if (host->pressed[i].component) return true;
    }
    return false;
}

static void emit(struct kglobalaccel_host *host, const char *path, const char *signal, const char *component,
        const char *action, uint32_t time_msec) {
    const int64_t time = time_msec;
    if (sd_bus_emit_signal(host->bus, path, KGA_COMPONENT_INTERFACE, signal, "ssx", component, action, time) < 0) {
        wlr_log(WLR_DEBUG, "Could not emit %s for %s/%s", signal, component, action);
    }
}

static struct action *action_for_key(const struct kglobalaccel_host *host, int combined,
        const struct component **owner) {
    for (size_t c = 0; c < host->component_count; c++) {
        const struct component *component = host->components[c];
        for (size_t a = 0; a < component->action_count; a++) {
            struct action *action = component->actions[a];
            for (size_t k = 0; !action->inactive && k < action->key_count; k++) {
                if (normalize_key(action->keys[k]) == combined) {
                    if (owner) *owner = component;
                    return action;
                }
            }
        }
    }
    return NULL;
}

// GlobalShortcutsRegistry::keyEvent on the release of a modifier pressed alone: the action whose key is that
// modifier (or those modifiers) is pressed and released at once.
static void modifier_only(struct kglobalaccel_host *host, int modifiers, uint32_t time_msec) {
    if (host->blocked || (host->callbacks.locked && host->callbacks.locked(host->callbacks.data))) return;
    const struct component *component = NULL;
    struct action *action = action_for_key(host, normalize_key(modifiers), &component);
    if (host->trace) wlr_log(WLR_INFO, "Shortcut host: modifier-only 0x%x %s", modifiers, action ? "matched" : "unheld");
    if (!action) return;
    if (action->internal) {
        action->internal(action->internal_data);
        return;
    }
    emit(host, component->path, "globalShortcutPressed", component->unique, action->unique, time_msec);
    emit(host, component->path, "globalShortcutReleased", component->unique, action->unique, time_msec);
}

void kglobalaccel_host_cancel_modifier_only(struct kglobalaccel_host *host) {
    if (host) host->modifier_state = MODIFIER_NORMAL;
}

bool kglobalaccel_host_holds_modifier_only(const struct kglobalaccel_host *host, uint32_t modifier) {
    return host && !host->blocked && action_for_key(host, normalize_key(qt_modifiers(modifier)), NULL) != NULL;
}

bool kglobalaccel_host_key(struct kglobalaccel_host *host, uint32_t time_msec, uint32_t keycode,
        uint32_t keysym, uint32_t modifiers, bool pressed) {
    if (!host) return false;
    if (host->trace) {
        wlr_log(WLR_INFO, "Shortcut host: key %u keysym 0x%x modifiers 0x%x %s qt 0x%x blocked=%d locked=%d",
            keycode, keysym, modifiers, pressed ? "pressed" : "released", kglobalaccel_qt_combined(keysym, modifiers),
            host->blocked, host->callbacks.locked ? host->callbacks.locked(host->callbacks.data) : 0);
    }
    const int modifier = modifier_for_keysym(keysym);
    if (modifier) {
        bool handled = false;
        if (!pressed) {
            for (size_t i = 0; i < MAX_PRESSED; i++) {
                struct pressed *entry = &host->pressed[i];
                if (entry->component && entry->keycode == keycode) {
                    if (!entry->internal) {
                        emit(host, entry->path, "globalShortcutReleased", entry->component, entry->action, time_msec);
                    }
                    clear_pressed(entry);
                    handled = true;
                }
            }
            if (host->modifier_state == MODIFIER_PRESSING) {
                host->modifier_state = MODIFIER_RELEASING;
                modifier_only(host, host->current_modifiers, time_msec);
            }
            host->current_modifiers = qt_modifiers(modifiers) & ~modifier;
            if (host->modifier_state == MODIFIER_RELEASING && !host->current_modifiers) {
                host->modifier_state = MODIFIER_NORMAL;
            }
        } else {
            host->modifier_state = MODIFIER_PRESSING;
            host->current_modifiers = modifier | qt_modifiers(modifiers);
        }
        // The modifier itself still reaches the focused window, as with kglobalacceld.
        return handled;
    }
    host->modifier_state = MODIFIER_NORMAL;
    if (!pressed) {
        for (size_t i = 0; i < MAX_PRESSED; i++) {
            struct pressed *entry = &host->pressed[i];
            if (entry->component && entry->keycode == keycode) {
                if (!entry->internal) {
                    emit(host, entry->path, "globalShortcutReleased", entry->component, entry->action, time_msec);
                }
                clear_pressed(entry);
                return true;
            }
        }
        return false;
    }
    if (host->blocked || (host->callbacks.locked && host->callbacks.locked(host->callbacks.data))) {
        return false;
    }
    const int combined = kglobalaccel_qt_combined(keysym, modifiers);
    if (!combined) {
        if (host->trace) wlr_log(WLR_INFO, "Shortcut host: keysym 0x%x has no Qt key code", keysym);
        return false;
    }
    for (size_t c = 0; c < host->component_count; c++) {
        struct component *component = host->components[c];
        for (size_t a = 0; a < component->action_count; a++) {
            struct action *action = component->actions[a];
            for (size_t k = 0; !action->inactive && k < action->key_count; k++) {
                if (normalize_key(action->keys[k]) != combined) continue;
                struct pressed *slot = NULL;
                for (size_t i = 0; i < MAX_PRESSED && !slot; i++) {
                    if (!host->pressed[i].component || host->pressed[i].keycode == keycode) slot = &host->pressed[i];
                }
                if (slot) {
                    clear_pressed(slot);
                    slot->keycode = keycode;
                    slot->component = strdup(component->unique);
                    slot->action = strdup(action->unique);
                    slot->path = strdup(component->path);
                    slot->internal = action->internal != NULL;
                    if (!slot->component || !slot->action || !slot->path) clear_pressed(slot);
                }
                if (action->internal) {
                    action->internal(action->internal_data);
                } else {
                    emit(host, component->path, "globalShortcutPressed", component->unique, action->unique, time_msec);
                }
                return true;
            }
        }
    }
    if (host->trace) wlr_log(WLR_INFO, "Shortcut host: no action holds Qt key 0x%x", combined);
    return false;
}

// The store (tracker #1040, item 04): keys, defaults and names of every action that has had keys set, in Lavender's own
// file, so a rebinding survives the login and a program that is not running keeps its keys. Line form:
//   component<TAB>unique<TAB>friendly
//   action<TAB>unique<TAB>friendly<TAB>keys<TAB>defaults      (Qt key codes, comma-separated; "-" none; "?" not set yet)

static void store_text(FILE *file, const char *text) {
    for (const char *c = text; *c; c++) fputc(*c == '\t' || *c == '\n' || *c == '\r' ? ' ' : *c, file);
}

static void store_keys(FILE *file, const int *keys, size_t count) {
    if (!count) fputc('-', file);
    for (size_t i = 0; i < count; i++) fprintf(file, "%s%d", i ? "," : "", keys[i]);
}

static void store_save(struct kglobalaccel_host *host) {
    const char *path = host->callbacks.store_path;
    if (!path || !path[0] || host->loading) return;
    char directory[4096], temporary[4096];
    snprintf(directory, sizeof(directory), "%s", path);
    char *slash = strrchr(directory, '/');
    if (slash && slash != directory) {
        *slash = '\0';
        mkdir(directory, 0700);
    }
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    const int fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    FILE *file = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!file) {
        if (fd >= 0) close(fd);
        wlr_log(WLR_ERROR, "Could not store the global shortcuts in %s", path);
        return;
    }
    fputs("# Lavender global shortcuts. Written by the compositor.\n", file);
    for (size_t c = 0; c < host->component_count; c++) {
        const struct component *component = host->components[c];
        bool header = false;
        for (size_t a = 0; a < component->action_count; a++) {
            const struct action *action = component->actions[a];
            if (action->fresh && !action->default_count) continue;
            if (!header) {
                fputs("component\t", file);
                store_text(file, component->unique);
                fputc('\t', file);
                store_text(file, component->friendly);
                fputc('\n', file);
                header = true;
            }
            fputs("action\t", file);
            store_text(file, action->unique);
            fputc('\t', file);
            store_text(file, action->friendly);
            fputc('\t', file);
            if (action->fresh) {
                fputc('?', file); // only defaults so far: the program has not set its keys
            } else {
                store_keys(file, action->keys, action->key_count);
            }
            fputc('\t', file);
            store_keys(file, action->defaults, action->default_count);
            fputc('\n', file);
        }
    }
    const bool written = fflush(file) == 0 && fsync(fileno(file)) == 0;
    if (fclose(file) != 0 || !written || rename(temporary, path) != 0) {
        unlink(temporary);
        wlr_log(WLR_ERROR, "Could not store the global shortcuts in %s", path);
    }
}

// Reads "1,2,3" or "-" into a new list. False for anything else.
static bool store_parse_keys(const char *text, int **keys, size_t *count) {
    *keys = NULL;
    *count = 0;
    if (!strcmp(text, "-")) return true;
    int *list = calloc(MAX_KEYS, sizeof(*list));
    if (!list) return false;
    const char *p = text;
    while (*p && *count < MAX_KEYS) {
        char *end = NULL;
        errno = 0;
        const long value = strtol(p, &end, 10);
        if (errno || end == p || value == 0 || value < INT32_MIN || value > INT32_MAX) {
            free(list);
            return false;
        }
        list[(*count)++] = (int)value;
        p = end;
        if (*p == ',') {
            p++;
        } else if (*p) {
            free(list);
            return false;
        }
    }
    *keys = list;
    return true;
}

static void store_load(struct kglobalaccel_host *host) {
    const char *path = host->callbacks.store_path;
    if (!path || !path[0]) return;
    FILE *file = fopen(path, "re");
    if (!file) return;
    host->loading = true;
    char line[4096];
    struct component *component = NULL;
    size_t loaded = 0;
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\n")] = '\0';
        char *fields[6] = {0};
        size_t n = 0;
        char *save = NULL;
        for (char *field = strtok_r(line, "\t", &save); field && n < 6; field = strtok_r(NULL, "\t", &save)) {
            fields[n++] = field;
        }
        if (n == 3 && !strcmp(fields[0], "component")) {
            component = ensure_component(host, fields[1], fields[2]);
        } else if (n == 5 && !strcmp(fields[0], "action") && component) {
            int *keys = NULL, *defaults = NULL;
            size_t key_count = 0, default_count = 0;
            const bool fresh = !strcmp(fields[3], "?");
            if ((!fresh && !store_parse_keys(fields[3], &keys, &key_count))
                    || !store_parse_keys(fields[4], &defaults, &default_count)) {
                free(keys);
                continue;
            }
            struct action *action = ensure_action(host, component, fields[1], fields[2]);
            if (action) {
                replace_list(&action->keys, &action->key_count, keys, key_count);
                replace_list(&action->defaults, &action->default_count, defaults, default_count);
                action->fresh = fresh;
                action->inactive = true; // until its program says it is running
                loaded++;
            }
            free(keys);
            free(defaults);
        }
    }
    fclose(file);
    host->loading = false;
    if (loaded) wlr_log(WLR_INFO, "Shortcut host: %zu shortcut(s) kept from earlier sessions", loaded);
}

void kglobalaccel_host_release_all(struct kglobalaccel_host *host, uint32_t time_msec) {
    if (!host) return;
    for (size_t i = 0; i < MAX_PRESSED; i++) {
        struct pressed *entry = &host->pressed[i];
        if (!entry->component) continue;
        if (!entry->internal) {
            emit(host, entry->path, "globalShortcutReleased", entry->component, entry->action, time_msec);
        }
        clear_pressed(entry);
    }
    host->modifier_state = MODIFIER_NORMAL;
    host->current_modifiers = 0;
}

bool kglobalaccel_host_add_internal(struct kglobalaccel_host *host, const char *component_unique,
        const char *component_friendly, const char *action_unique, const char *action_friendly,
        const int *default_keys, size_t default_count, kglobalaccel_internal_fn fn, void *data) {
    if (!host || !fn || default_count > MAX_KEYS) return false;
    struct component *component = ensure_component(host, component_unique, component_friendly);
    struct action *action = component ? ensure_action(host, component, action_unique, action_friendly) : NULL;
    if (!action) return false;
    action->internal = fn;
    action->internal_data = data;
    action->inactive = false; // the compositor is always running, also when its keys came from the store
    int *defaults = default_count ? malloc(default_count * sizeof(*defaults)) : NULL;
    int *keys = default_count ? malloc(default_count * sizeof(*keys)) : NULL;
    if (default_count && (!defaults || !keys)) {
        free(defaults);
        free(keys);
        return false;
    }
    if (default_count) {
        memcpy(defaults, default_keys, default_count * sizeof(*defaults));
        memcpy(keys, default_keys, default_count * sizeof(*keys));
    }
    free(action->defaults);
    action->defaults = defaults;
    action->default_count = default_count;
    // KGlobalAccel::setGlobalShortcut: the defaults are the keys unless something else already holds them.
    if (action->fresh && default_count) apply_keys(host, action, keys, default_count, 0);
    free(keys);
    store_save(host);
    return true;
}

#else // !MYTOP_HAVE_LOGIND

void kglobalaccel_host_release_all(struct kglobalaccel_host *host, uint32_t time_msec) {
    (void)host;
    (void)time_msec;
}

void kglobalaccel_host_cancel_modifier_only(struct kglobalaccel_host *host) {
    (void)host;
}

bool kglobalaccel_host_holds_modifier_only(const struct kglobalaccel_host *host, uint32_t modifier) {
    (void)host;
    (void)modifier;
    return false;
}

bool kglobalaccel_host_add_internal(struct kglobalaccel_host *host, const char *component_unique,
        const char *component_friendly, const char *action_unique, const char *action_friendly,
        const int *default_keys, size_t default_count, kglobalaccel_internal_fn fn, void *data) {
    (void)host;
    (void)component_unique;
    (void)component_friendly;
    (void)action_unique;
    (void)action_friendly;
    (void)default_keys;
    (void)default_count;
    (void)fn;
    (void)data;
    return false;
}

void kglobalaccel_host_set_trace(struct kglobalaccel_host *host, bool trace) {
    (void)host;
    (void)trace;
}

struct kglobalaccel_host *kglobalaccel_host_create(struct wl_event_loop *loop,
        const struct kglobalaccel_host_callbacks *callbacks) {
    (void)loop;
    (void)callbacks;
    return NULL;
}

struct kglobalaccel_host *kglobalaccel_host_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const struct kglobalaccel_host_callbacks *callbacks) {
    (void)loop;
    (void)sd_bus_handle;
    (void)callbacks;
    return NULL;
}

void kglobalaccel_host_destroy(struct kglobalaccel_host *host) {
    (void)host;
}

bool kglobalaccel_host_active(const struct kglobalaccel_host *host) {
    (void)host;
    return false;
}

bool kglobalaccel_host_key(struct kglobalaccel_host *host, uint32_t time_msec, uint32_t keycode,
        uint32_t keysym, uint32_t modifiers, bool pressed) {
    (void)host;
    (void)time_msec;
    (void)keycode;
    (void)keysym;
    (void)modifiers;
    (void)pressed;
    return false;
}

#endif
