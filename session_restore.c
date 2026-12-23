// SPDX-License-Identifier: GPL-3.0-only
#include "session_restore.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kconfig_file.h"

#define STORE_HEADER "carabiner-session-restore v1\n"
#define STORE_MAX_FILE (2 * SESSION_STORE_MAX_BYTES)

struct store_entry {
    char *owner, *session, *name;
    struct session_window_state state;
    time_t used;
};

struct session_store {
    struct store_entry *entries;
    size_t count, capacity;
};

bool session_valid_utf8(const char *text, size_t max) {
    if (!text) return false;
    const unsigned char *p = (const unsigned char *)text;
    size_t length = 0;
    while (p[length]) {
        if (length >= max) return false;
        unsigned char c = p[length];
        size_t extra;
        uint32_t code;
        if (c < 0x80) {
            length++;
            continue;
        } else if (c >= 0xc2 && c <= 0xdf) {
            extra = 1;
            code = c & 0x1f;
        } else if (c >= 0xe0 && c <= 0xef) {
            extra = 2;
            code = c & 0x0f;
        } else if (c >= 0xf0 && c <= 0xf4) {
            extra = 3;
            code = c & 0x07;
        } else {
            return false;
        }
        for (size_t i = 1; i <= extra; i++) {
            unsigned char next = p[length + i];
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 0x3f);
        }
        // Overlong forms, surrogates and code points past U+10FFFF.
        if ((extra == 2 && code < 0x800) || (extra == 3 && (code < 0x10000 || code > 0x10ffff))
                || (code >= 0xd800 && code <= 0xdfff)) {
            return false;
        }
        length += extra + 1;
        if (length > max) return false;
    }
    return true;
}

static bool valid_owner(const char *owner) {
    return owner && *owner && session_valid_utf8(owner, SESSION_OWNER_MAX);
}

static bool valid_name(const char *name) {
    return name && session_valid_utf8(name, SESSION_NAME_MAX);
}

bool session_valid_id(const char *text) {
    if (!text || strlen(text) != SESSION_ID_LENGTH) return false;
    for (size_t i = 0; i < SESSION_ID_LENGTH; i++) {
        const char c = text[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

bool session_new_id(char out[SESSION_ID_LENGTH + 1]) {
    unsigned char bytes[16];
    size_t have = 0;
    while (have < sizeof(bytes)) {
        ssize_t got = getrandom(bytes + have, sizeof(bytes) - have, 0);
        if (got < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        have += (size_t)got;
    }
    bytes[6] = (unsigned char)((bytes[6] & 0x0f) | 0x40);
    bytes[8] = (unsigned char)((bytes[8] & 0x3f) | 0x80);
    static const char hex[] = "0123456789abcdef";
    size_t at = 0;
    for (size_t i = 0; i < sizeof(bytes); i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out[at++] = '-';
        out[at++] = hex[bytes[i] >> 4];
        out[at++] = hex[bytes[i] & 0x0f];
    }
    out[at] = '\0';
    return true;
}

struct session_store *session_store_create(void) {
    return calloc(1, sizeof(struct session_store));
}

static void free_entry(struct store_entry *entry) {
    free(entry->owner);
    free(entry->session);
    free(entry->name);
}

static void clear(struct session_store *store) {
    for (size_t i = 0; i < store->count; i++) free_entry(&store->entries[i]);
    store->count = 0;
}

void session_store_destroy(struct session_store *store) {
    if (!store) return;
    clear(store);
    free(store->entries);
    free(store);
}

size_t session_store_count(const struct session_store *store) {
    return store->count;
}

static struct store_entry *find(const struct session_store *store, const char *owner, const char *session,
        const char *name) {
    if (!owner || !session || !name) return NULL;
    for (size_t i = 0; i < store->count; i++) {
        struct store_entry *entry = &store->entries[i];
        if (strcmp(entry->session, session) == 0 && strcmp(entry->owner, owner) == 0
                && strcmp(entry->name, name) == 0) {
            return entry;
        }
    }
    return NULL;
}

static void remove_at(struct session_store *store, size_t index) {
    free_entry(&store->entries[index]);
    memmove(&store->entries[index], &store->entries[index + 1],
        (store->count - index - 1) * sizeof(*store->entries));
    store->count--;
}

static size_t oldest(const struct session_store *store) {
    size_t found = 0;
    for (size_t i = 1; i < store->count; i++) {
        if (store->entries[i].used < store->entries[found].used) found = i;
    }
    return found;
}

bool session_store_has_session(const struct session_store *store, const char *owner, const char *session) {
    if (!owner || !session) return false;
    for (size_t i = 0; i < store->count; i++) {
        if (strcmp(store->entries[i].session, session) == 0 && strcmp(store->entries[i].owner, owner) == 0) {
            return true;
        }
    }
    return false;
}

bool session_store_contains(const struct session_store *store, const char *owner, const char *session,
        const char *name) {
    return find(store, owner, session, name) != NULL;
}

bool session_store_lookup(const struct session_store *store, const char *owner, const char *session,
        const char *name, struct session_window_state *state) {
    const struct store_entry *entry = find(store, owner, session, name);
    if (!entry) return false;
    *state = entry->state;
    return true;
}

static bool sane_state(const struct session_window_state *state) {
    if (!state->has_box) return true;
    // Layout coordinates and sizes that fit a 16-bit display many times over; anything else is damage.
    const int limit = 1 << 20;
    return state->x > -limit && state->x < limit && state->y > -limit && state->y < limit
        && state->width > 0 && state->width < limit && state->height > 0 && state->height < limit;
}

static bool append(struct session_store *store, const char *owner, const char *session, const char *name,
        const struct session_window_state *state, time_t used) {
    if (store->count == store->capacity) {
        size_t capacity = store->capacity ? store->capacity * 2 : 16;
        struct store_entry *entries = realloc(store->entries, capacity * sizeof(*entries));
        if (!entries) return false;
        store->entries = entries;
        store->capacity = capacity;
    }
    struct store_entry entry = {
        .owner = strdup(owner),
        .session = strdup(session),
        .name = strdup(name),
        .state = *state,
        .used = used,
    };
    if (!entry.owner || !entry.session || !entry.name) {
        free_entry(&entry);
        return false;
    }
    store->entries[store->count++] = entry;
    return true;
}

bool session_store_put(struct session_store *store, const char *owner, const char *session, const char *name,
        const struct session_window_state *state, time_t now) {
    if (!valid_owner(owner) || !session_valid_id(session) || !valid_name(name) || !sane_state(state)) {
        return false;
    }
    struct store_entry *entry = find(store, owner, session, name);
    if (entry) {
        entry->state = *state;
        entry->used = now;
        return true;
    }
    while (store->count >= SESSION_STORE_MAX_WINDOWS) remove_at(store, oldest(store));
    return append(store, owner, session, name, state, now);
}

bool session_store_remove_session(struct session_store *store, const char *owner, const char *session) {
    bool changed = false;
    for (size_t i = store->count; i-- > 0;) {
        if (strcmp(store->entries[i].session, session) == 0 && strcmp(store->entries[i].owner, owner) == 0) {
            remove_at(store, i);
            changed = true;
        }
    }
    return changed;
}

bool session_store_remove_window(struct session_store *store, const char *owner, const char *session,
        const char *name) {
    struct store_entry *entry = find(store, owner, session, name);
    if (!entry) return false;
    remove_at(store, (size_t)(entry - store->entries));
    return true;
}

bool session_store_rename(struct session_store *store, const char *owner, const char *session,
        const char *old_name, const char *new_name) {
    if (!valid_name(new_name) || strcmp(old_name, new_name) == 0) return false;
    struct store_entry *entry = find(store, owner, session, old_name);
    if (!entry || find(store, owner, session, new_name)) return false;
    char *copy = strdup(new_name);
    if (!copy) return false;
    free(entry->name);
    entry->name = copy;
    return true;
}

// Text form. One window per line, tab-separated:
//   W owner session name used x y width height layout flags workspace
// flags: 1 has_box, 2 maximized, 4 fullscreen, 8 minimized. In the three strings, backslash, tab,
// newline and carriage return are written as \\ \t \n \r.

struct buffer {
    char *data;
    size_t length, capacity;
    bool failed;
};

static void put(struct buffer *buffer, const char *text, size_t length) {
    if (buffer->failed) return;
    if (buffer->length + length + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 4096;
        while (buffer->length + length + 1 > capacity) capacity *= 2;
        char *data = realloc(buffer->data, capacity);
        if (!data) {
            buffer->failed = true;
            return;
        }
        buffer->data = data;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->length, text, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
}

static void put_text(struct buffer *buffer, const char *text) {
    put(buffer, text, strlen(text));
}

static void put_escaped(struct buffer *buffer, const char *text) {
    for (const char *p = text; *p; p++) {
        switch (*p) {
        case '\\': put_text(buffer, "\\\\"); break;
        case '\t': put_text(buffer, "\\t"); break;
        case '\n': put_text(buffer, "\\n"); break;
        case '\r': put_text(buffer, "\\r"); break;
        default: put(buffer, p, 1); break;
        }
    }
}

static void put_entry(struct buffer *buffer, const struct store_entry *entry) {
    char numbers[160];
    const struct session_window_state *s = &entry->state;
    const unsigned flags = (s->has_box ? 1u : 0u) | (s->maximized ? 2u : 0u) | (s->fullscreen ? 4u : 0u)
        | (s->minimized ? 8u : 0u);
    put_text(buffer, "W\t");
    put_escaped(buffer, entry->owner);
    put_text(buffer, "\t");
    put_escaped(buffer, entry->session);
    put_text(buffer, "\t");
    put_escaped(buffer, entry->name);
    snprintf(numbers, sizeof(numbers), "\t%" PRId64 "\t%d\t%d\t%d\t%d\t%" PRIu32 "\t%u\t%u\n",
        (int64_t)entry->used, s->x, s->y, s->width, s->height, s->layout, flags, s->workspace);
    put_text(buffer, numbers);
}

static size_t entry_size(const struct store_entry *entry) {
    struct buffer line = {0};
    put_entry(&line, entry);
    const size_t length = line.failed ? SIZE_MAX : line.length;
    free(line.data);
    return length;
}

char *session_store_text(struct session_store *store, size_t *length) {
    size_t total = strlen(STORE_HEADER);
    for (size_t i = 0; i < store->count; i++) {
        const size_t size = entry_size(&store->entries[i]);
        if (size == SIZE_MAX) return NULL;
        total += size;
    }
    while (total > SESSION_STORE_MAX_BYTES && store->count > 0) {
        const size_t index = oldest(store);
        total -= entry_size(&store->entries[index]);
        remove_at(store, index);
    }
    struct buffer buffer = {0};
    put_text(&buffer, STORE_HEADER);
    for (size_t i = 0; i < store->count; i++) put_entry(&buffer, &store->entries[i]);
    if (buffer.failed) {
        free(buffer.data);
        return NULL;
    }
    if (length) *length = buffer.length;
    return buffer.data;
}

// Unescapes one field in place; false on a stray or unknown escape.
static bool unescape(char *field) {
    char *out = field;
    for (char *p = field; *p; p++) {
        if (*p != '\\') {
            *out++ = *p;
            continue;
        }
        p++;
        switch (*p) {
        case '\\': *out++ = '\\'; break;
        case 't': *out++ = '\t'; break;
        case 'n': *out++ = '\n'; break;
        case 'r': *out++ = '\r'; break;
        default: return false;
        }
    }
    *out = '\0';
    return true;
}

static bool parse_long(const char *text, long long minimum, long long maximum, long long *out) {
    if (!*text) return false;
    char *end;
    errno = 0;
    long long value = strtoll(text, &end, 10);
    if (errno || *end || value < minimum || value > maximum) return false;
    *out = value;
    return true;
}

static void parse_line(struct session_store *store, char *line) {
    char *fields[12];
    size_t count = 0;
    char *start = line;
    for (char *p = line;; p++) {
        if (*p == '\t' || *p == '\0') {
            if (count == 12) return;
            const bool last = *p == '\0';
            *p = '\0';
            fields[count++] = start;
            if (last) break;
            start = p + 1;
        }
    }
    if (count != 12 || strcmp(fields[0], "W") != 0) return;
    if (!unescape(fields[1]) || !unescape(fields[2]) || !unescape(fields[3])) return;
    long long used, x, y, width, height, layout, flags, workspace;
    if (!parse_long(fields[4], 0, INT64_MAX, &used) || !parse_long(fields[5], INT32_MIN, INT32_MAX, &x)
            || !parse_long(fields[6], INT32_MIN, INT32_MAX, &y)
            || !parse_long(fields[7], INT32_MIN, INT32_MAX, &width)
            || !parse_long(fields[8], INT32_MIN, INT32_MAX, &height)
            || !parse_long(fields[9], 0, UINT32_MAX, &layout) || !parse_long(fields[10], 0, 15, &flags)
            || !parse_long(fields[11], 0, 1023, &workspace)) {
        return;
    }
    const struct session_window_state state = {
        .has_box = flags & 1,
        .x = (int)x,
        .y = (int)y,
        .width = (int)width,
        .height = (int)height,
        .layout = (uint32_t)layout,
        .maximized = flags & 2,
        .fullscreen = flags & 4,
        .minimized = flags & 8,
        .workspace = (unsigned)workspace,
    };
    if (!valid_owner(fields[1]) || !session_valid_id(fields[2]) || !valid_name(fields[3]) || !sane_state(&state)) {
        return;
    }
    if (find(store, fields[1], fields[2], fields[3])) return;
    if (store->count >= SESSION_STORE_MAX_WINDOWS) return;
    append(store, fields[1], fields[2], fields[3], &state, (time_t)used);
}

void session_store_load_text(struct session_store *store, const char *text, size_t length) {
    clear(store);
    const size_t header = strlen(STORE_HEADER);
    if (!text || length < header || memcmp(text, STORE_HEADER, header) != 0) return;
    char *copy = malloc(length - header + 1);
    if (!copy) return;
    memcpy(copy, text + header, length - header);
    copy[length - header] = '\0';
    char *line = copy;
    while (line < copy + (length - header)) {
        char *end = memchr(line, '\n', (size_t)(copy + (length - header) - line));
        if (!end) break;  // a line without its newline was cut short
        *end = '\0';
        // An embedded NUL makes the line shorter than it claims; skip such lines whole.
        if ((size_t)(end - line) == strlen(line)) parse_line(store, line);
        line = end + 1;
    }
    free(copy);
}

void session_store_load(struct session_store *store, const char *path) {
    clear(store);
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return;
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size <= 0 || info.st_size > STORE_MAX_FILE) {
        close(fd);
        return;
    }
    size_t size = (size_t)info.st_size;
    char *text = malloc(size);
    size_t have = 0;
    while (text && have < size) {
        ssize_t got = read(fd, text + have, size - have);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        have += (size_t)got;
    }
    close(fd);
    if (text) session_store_load_text(store, text, have);
    free(text);
}

static bool make_parent(const char *path) {
    char directory[4096];
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path || (size_t)(slash - path) >= sizeof(directory)) return false;
    memcpy(directory, path, (size_t)(slash - path));
    directory[slash - path] = '\0';
    for (char *p = directory + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(directory, 0700) != 0 && errno != EEXIST) return false;
        *p = '/';
    }
    return mkdir(directory, 0700) == 0 || errno == EEXIST;
}

static bool write_file(const char *path, const char *text, size_t length) {
    if (!make_parent(path)) return false;
    char temp[4200];
    if (snprintf(temp, sizeof(temp), "%s.new-%ld", path, (long)getpid()) >= (int)sizeof(temp)) return false;
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    bool ok = true;
    size_t done = 0;
    while (done < length) {
        ssize_t wrote = write(fd, text + done, length - done);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) {
            ok = false;
            break;
        }
        done += (size_t)wrote;
    }
    if (close(fd) != 0) ok = false;
    if (!ok || rename(temp, path) != 0) {
        unlink(temp);
        return false;
    }
    return true;
}

bool session_store_save(struct session_store *store, const char *path) {
    size_t length;
    char *text = session_store_text(store, &length);
    if (!text) return false;
    bool ok = write_file(path, text, length);
    free(text);
    return ok;
}

static bool state_path(const char *name, char *out, size_t size) {
    const char *state = getenv("XDG_STATE_HOME");
    int written;
    if (state && state[0] == '/') {
        written = snprintf(out, size, "%s/%s", state, name);
    } else {
        const char *home = getenv("HOME");
        if (!home || home[0] != '/') return false;
        written = snprintf(out, size, "%s/.local/state/%s", home, name);
    }
    return written > 0 && (size_t)written < size;
}

bool session_store_path(char *out, size_t size) {
    return state_path("carabiner/session-restore.v1", out, size);
}

bool session_app_list_path(char *out, size_t size) {
    // KSharedConfig::openStateConfig() for the application name "plasmasessionrestore".
    return state_path("plasmasessionrestorestaterc", out, size);
}

uint32_t session_layout_hash(const struct session_output *outputs, size_t count) {
    // FNV-1a over the displays in name order, so the order they were plugged in doesn't matter.
    uint32_t hash = 2166136261u;
    const struct session_output *previous = NULL;
    for (size_t done = 0; done < count; done++) {
        const struct session_output *next = NULL;
        for (size_t i = 0; i < count; i++) {
            const struct session_output *candidate = &outputs[i];
            const char *name = candidate->name ? candidate->name : "";
            if (previous) {
                const int order = strcmp(name, previous->name ? previous->name : "");
                if (order < 0 || (order == 0 && candidate <= previous)) continue;
            }
            if (!next || strcmp(name, next->name ? next->name : "") < 0) next = candidate;
        }
        if (!next) break;
        char text[512];
        const int length = snprintf(text, sizeof(text), "%s|%d|%d|%d|%d|%d;", next->name ? next->name : "",
            next->x, next->y, next->width, next->height, next->scale_milli);
        for (int i = 0; i < length && i < (int)sizeof(text) - 1; i++) {
            hash ^= (unsigned char)text[i];
            hash *= 16777619u;
        }
        previous = next;
    }
    return hash;
}

enum session_login_mode session_login_mode_from_text(const char *ksmserverrc_text) {
    char mode[64];
    if (!ksmserverrc_text || !kconfig_text_value(ksmserverrc_text, "General", "loginMode", mode, sizeof(mode))) {
        return SESSION_LOGIN_RESTORE_PREVIOUS;
    }
    if (strcmp(mode, "restoreSavedSession") == 0) return SESSION_LOGIN_RESTORE_SAVED;
    if (strcmp(mode, "emptySession") == 0) return SESSION_LOGIN_EMPTY;
    return SESSION_LOGIN_RESTORE_PREVIOUS;
}

bool session_app_excluded(const char *exclude_apps, const char *storage_id) {
    if (!exclude_apps || !storage_id || !*storage_id) return false;
    const size_t length = strlen(storage_id);
    const char *start = exclude_apps;
    for (;;) {
        const char *end = start + strcspn(start, ",:");
        if ((size_t)(end - start) == length && strncmp(start, storage_id, length) == 0) return true;
        if (!*end) return false;
        start = end + 1;
    }
}

static bool valid_storage_id(const char *id) {
    if (!id || !*id || strlen(id) > 255) return false;
    for (const char *p = id; *p; p++) {
        // A desktop file name: no line breaks or brackets that would break the KConfig text.
        if (*p == '\n' || *p == '\r' || *p == '[' || *p == ']' || *p == '=' || (unsigned char)*p < 0x20) return false;
    }
    return session_valid_utf8(id, 255);
}

char *session_app_list_text(const char *const *storage_ids, size_t count, const char *exclude_apps) {
    struct buffer buffer = {0};
    put_text(&buffer, "");
    size_t group = 0;
    for (size_t i = 0; i < count; i++) {
        const char *id = storage_ids[i];
        if (!valid_storage_id(id) || session_app_excluded(exclude_apps, id)) continue;
        bool seen = false;
        for (size_t j = 0; j < i && !seen; j++) {
            seen = storage_ids[j] && strcmp(storage_ids[j], id) == 0;
        }
        if (seen) continue;
        char header[32];
        snprintf(header, sizeof(header), "%s[%zu]\nappId=", group ? "\n" : "", group);
        put_text(&buffer, header);
        put_text(&buffer, id);
        put_text(&buffer, "\n");
        group++;
    }
    if (buffer.failed) {
        free(buffer.data);
        return NULL;
    }
    return buffer.data;
}

bool session_save_app_list(const char *const *storage_ids, size_t count) {
    char config[4096];
    char text_mode[64] = "";
    char exclude[4096] = "";
    if (kconfig_config_path("ksmserverrc", config, sizeof(config))) {
        kconfig_file_value(config, "General", "loginMode", text_mode, sizeof(text_mode));
        kconfig_file_value(config, "General", "excludeApps", exclude, sizeof(exclude));
    }
    char rc[160];
    snprintf(rc, sizeof(rc), "[General]\nloginMode=%s\n", text_mode);
    if (session_login_mode_from_text(rc) != SESSION_LOGIN_RESTORE_PREVIOUS) return true;
    char path[4096];
    if (!session_app_list_path(path, sizeof(path))) return false;
    char *text = session_app_list_text(storage_ids, count, exclude);
    if (!text) return false;
    const bool ok = write_file(path, text, strlen(text));
    free(text);
    return ok;
}
