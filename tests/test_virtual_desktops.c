// Virtual desktops as KWin 6.8 keeps them: loading and saving kwinrc [Desktops], add, remove,
// rename, rows, the current desktop and wrapping (tracker #1017, K7).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "kconfig_file.h"
#include "virtual_desktops.h"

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

struct events {
    int created, removed, renamed, rows, current, wrapping;
    unsigned last_position;
    char last_removed[VIRTUAL_DESKTOP_ID_SIZE];
};

static void on_created(void *data, unsigned position) {
    struct events *events = data;
    events->created++;
    events->last_position = position;
}

static void on_removed(void *data, unsigned position, const char *id) {
    struct events *events = data;
    events->removed++;
    events->last_position = position;
    snprintf(events->last_removed, sizeof(events->last_removed), "%s", id);
}

static void on_renamed(void *data, unsigned position) {
    struct events *events = data;
    events->renamed++;
    events->last_position = position;
}

static void on_rows(void *data) {
    ((struct events *)data)->rows++;
}

static void on_current(void *data) {
    ((struct events *)data)->current++;
}

static void on_wrapping(void *data) {
    ((struct events *)data)->wrapping++;
}

static bool file_value(const char *path, const char *key, const char *want) {
    char value[256];
    if (!want) return !kconfig_file_value(path, "Desktops", key, value, sizeof(value));
    return kconfig_file_value(path, "Desktops", key, value, sizeof(value)) && !strcmp(value, want);
}

static void write_file(const char *path, const char *text) {
    REQUIRE(kconfig_file_write(path, text));
}

int main(void) {
    char dir[] = "/tmp/virtual-desktops-test-XXXXXX";
    REQUIRE(mkdtemp(dir));
    char path[512];
    snprintf(path, sizeof(path), "%s/kwinrc", dir);

    // No kwinrc: KWin's defaults, one desktop named "Desktop 1", rows clamped to it, no wrapping.
    struct virtual_desktops *desktops = virtual_desktops_create(path);
    REQUIRE(desktops);
    CHECK(virtual_desktops_count(desktops) == 1);
    CHECK(virtual_desktops_rows(desktops) == 1);
    CHECK(virtual_desktops_current(desktops) == 0);
    CHECK(!virtual_desktops_wrapping(desktops));
    CHECK(!strcmp(virtual_desktops_name(desktops, 0), "Desktop 1"));
    const char *first_id = virtual_desktops_id(desktops, 0);
    CHECK(first_id && strlen(first_id) == 36 && first_id[14] == '4');
    // The last desktop is never removed.
    CHECK(!virtual_desktops_remove(desktops, 0));
    virtual_desktops_destroy(desktops);

    // A KDE kwinrc: names, ids and rows are read; a missing id gets a new one; a repeated one too.
    write_file(path,
        "[Windows]\nRollOverDesktops=true\n\n[Desktops]\nNumber=4\nRows=2\n"
        "Id_1=aaaaaaaa-0000-4000-8000-000000000001\nName_1=Mail\n"
        "Id_2=aaaaaaaa-0000-4000-8000-000000000002\n"
        "Id_3=aaaaaaaa-0000-4000-8000-000000000001\nName_3=Code\n"
        "Name_4=Music\n");
    desktops = virtual_desktops_create(path);
    REQUIRE(desktops);
    CHECK(virtual_desktops_count(desktops) == 4);
    CHECK(virtual_desktops_rows(desktops) == 2);
    CHECK(virtual_desktops_columns(desktops) == 2);
    CHECK(virtual_desktops_wrapping(desktops));
    CHECK(!strcmp(virtual_desktops_name(desktops, 0), "Mail"));
    CHECK(!strcmp(virtual_desktops_name(desktops, 1), "Desktop 2"));
    CHECK(!strcmp(virtual_desktops_name(desktops, 2), "Code"));
    CHECK(!strcmp(virtual_desktops_id(desktops, 0), "aaaaaaaa-0000-4000-8000-000000000001"));
    CHECK(!strcmp(virtual_desktops_id(desktops, 1), "aaaaaaaa-0000-4000-8000-000000000002"));
    CHECK(strcmp(virtual_desktops_id(desktops, 2), "aaaaaaaa-0000-4000-8000-000000000001") != 0);
    CHECK(strlen(virtual_desktops_id(desktops, 3)) == 36);
    CHECK(virtual_desktops_find(desktops, "aaaaaaaa-0000-4000-8000-000000000002") == 1);
    CHECK(virtual_desktops_find(desktops, "nope") == -1);

    struct events events = {0};
    const struct virtual_desktops_listener listener = {
        .data = &events, .created = on_created, .removed = on_removed, .renamed = on_renamed,
        .rows_changed = on_rows, .current_changed = on_current, .wrapping_changed = on_wrapping,
    };
    REQUIRE(virtual_desktops_add_listener(desktops, &listener));

    // Next and previous wrap only when wrapping is on.
    CHECK(virtual_desktops_previous(desktops) == 3);
    virtual_desktops_set_wrapping(desktops, false);
    CHECK(events.wrapping == 1);
    CHECK(virtual_desktops_previous(desktops) == 0 && virtual_desktops_next(desktops) == 1);
    virtual_desktops_set_current(desktops, 3);
    CHECK(events.current == 1 && virtual_desktops_next(desktops) == 3);
    virtual_desktops_set_current(desktops, 9);   // past the end: ignored
    CHECK(events.current == 1 && virtual_desktops_current(desktops) == 3);

    // Insert before the current desktop: it moves up; the file follows.
    CHECK(virtual_desktops_insert(desktops, 1, "Chat") == 1);
    CHECK(events.created == 1 && events.last_position == 1 && events.current == 2);
    CHECK(virtual_desktops_current(desktops) == 4);
    CHECK(virtual_desktops_count(desktops) == 5);
    CHECK(file_value(path, "Number", "5"));
    CHECK(file_value(path, "Name_2", "Chat"));
    // "Desktop 2" moved to position 3 keeps its name, which is no longer the default there (as in KWin).
    CHECK(file_value(path, "Name_3", "Desktop 2"));
    CHECK(file_value(path, "Id_3", "aaaaaaaa-0000-4000-8000-000000000002"));
    CHECK(file_value(path, "Rows", "2"));
    // An empty name becomes the default; a position past the end goes at the end.
    CHECK(virtual_desktops_insert(desktops, 99, "") == 5);
    CHECK(!strcmp(virtual_desktops_name(desktops, 5), "Desktop 6"));

    // Rename: unchanged names announce nothing; a name with a newline is not stored.
    CHECK(virtual_desktops_rename(desktops, 1, "Talk"));
    CHECK(events.renamed == 1 && file_value(path, "Name_2", "Talk"));
    CHECK(!virtual_desktops_rename(desktops, 1, "Talk"));
    CHECK(virtual_desktops_rename(desktops, 1, "bad\n[Windows]"));
    CHECK(!strcmp(virtual_desktops_name(desktops, 1), "Desktop 2"));
    CHECK(file_value(path, "Name_2", NULL));

    // Rows: 0, more than the count and the same value are ignored.
    CHECK(!virtual_desktops_set_rows(desktops, 0));
    CHECK(!virtual_desktops_set_rows(desktops, 7));
    CHECK(!virtual_desktops_set_rows(desktops, 2));
    const int rows_before = events.rows;
    CHECK(virtual_desktops_set_rows(desktops, 3));
    CHECK(events.rows == rows_before + 1 && file_value(path, "Rows", "3"));
    CHECK(virtual_desktops_columns(desktops) == 2);

    // Remove the current desktop (position 4): the one that took its place becomes current.
    char removed_id[VIRTUAL_DESKTOP_ID_SIZE];
    snprintf(removed_id, sizeof(removed_id), "%s", virtual_desktops_id(desktops, 4));
    const int current_before = events.current;
    CHECK(virtual_desktops_remove(desktops, 4));
    CHECK(events.removed == 1 && events.last_position == 4 && !strcmp(events.last_removed, removed_id));
    CHECK(virtual_desktops_current(desktops) == 4 && events.current == current_before + 1);
    CHECK(virtual_desktops_fallback(desktops, 4) == 4);
    // Remove the last desktop while it is current: the new last one becomes current.
    CHECK(virtual_desktops_remove(desktops, 4));
    CHECK(virtual_desktops_current(desktops) == 3 && virtual_desktops_count(desktops) == 4);
    CHECK(virtual_desktops_fallback(desktops, 4) == 3);
    // Remove one before the current: the current moves down.
    CHECK(virtual_desktops_remove(desktops, 0));
    CHECK(virtual_desktops_current(desktops) == 2 && virtual_desktops_count(desktops) == 3);
    CHECK(virtual_desktops_rows(desktops) == 3);
    CHECK(file_value(path, "Number", "3"));
    CHECK(file_value(path, "Id_4", NULL) && file_value(path, "Id_5", NULL) && file_value(path, "Name_4", NULL));
    // Another kwinrc group is left alone.
    char value[32];
    CHECK(kconfig_file_value(path, "Windows", "RollOverDesktops", value, sizeof(value)) && !strcmp(value, "true"));

    // KDE's settings page writes RollOverDesktops and sends reloadConfig.
    virtual_desktops_set_wrapping(desktops, false);
    virtual_desktops_reload_settings(desktops);
    CHECK(virtual_desktops_wrapping(desktops));

    // The maximum is KWin's 25.
    while (virtual_desktops_count(desktops) < VIRTUAL_DESKTOPS_MAX) {
        REQUIRE(virtual_desktops_insert(desktops, 0, NULL) == 0);
    }
    CHECK(virtual_desktops_insert(desktops, 0, NULL) == -1);

    // What was saved loads back the same.
    struct virtual_desktops *again = virtual_desktops_create(path);
    REQUIRE(again);
    CHECK(virtual_desktops_count(again) == VIRTUAL_DESKTOPS_MAX);
    for (unsigned i = 0; i < VIRTUAL_DESKTOPS_MAX; i++) {
        CHECK(!strcmp(virtual_desktops_id(again, i), virtual_desktops_id(desktops, i)));
        CHECK(!strcmp(virtual_desktops_name(again, i), virtual_desktops_name(desktops, i)));
    }
    virtual_desktops_destroy(again);

    virtual_desktops_remove_listener(desktops, &listener);
    const int created_before = events.created;
    virtual_desktops_remove(desktops, 0);
    CHECK(events.created == created_before && events.removed == 3);
    virtual_desktops_destroy(desktops);

    // No file at all (tests, nested sessions): everything in memory.
    desktops = virtual_desktops_create(NULL);
    REQUIRE(desktops);
    CHECK(virtual_desktops_insert(desktops, 1, "B") == 1 && virtual_desktops_count(desktops) == 2);
    virtual_desktops_destroy(desktops);

    unlink(path);
    rmdir(dir);
    if (failures) {
        fprintf(stderr, "virtual desktops: %d check(s) failed\n", failures);
        return 1;
    }
    printf("virtual desktops: all checks passed\n");
    return 0;
}
