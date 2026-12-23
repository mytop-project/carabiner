// SPDX-License-Identifier: GPL-3.0-only
// Session restore without Wayland: the window-places store, its text form and limits, the layout hash,
// and the app list in the format of KDE's plasma-fallback-session-save.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "session_restore.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static char root[] = "/tmp/session-restore-XXXXXX";

static const char *const A = "0f0e0d0c-0b0a-4908-8706-050403020100";
static const char *const B = "11111111-2222-4333-8444-555555555555";

static struct session_window_state box(int x, int y, int width, int height) {
    return (struct session_window_state){
        .has_box = true, .x = x, .y = y, .width = width, .height = height, .layout = 7,
    };
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    static char text[65536];
    size_t length = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[length] = '\0';
    return text;
}

static void write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(1); }
    fputs(content, f);
    fclose(f);
}

static void test_utf8_and_ids(void) {
    CHECK(session_valid_utf8("", 10));
    CHECK(session_valid_utf8("org.kde.dolphin", 100));
    CHECK(session_valid_utf8("caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80", 100));
    CHECK(!session_valid_utf8("\xc0\xaf", 100));          // overlong
    CHECK(!session_valid_utf8("\xed\xa0\x80", 100));      // surrogate
    CHECK(!session_valid_utf8("\xf4\x90\x80\x80", 100));  // past U+10FFFF
    CHECK(!session_valid_utf8("\xe2\x82", 100));          // cut short
    CHECK(!session_valid_utf8("abcdef", 5));
    CHECK(session_valid_utf8("abcde", 5));
    CHECK(!session_valid_utf8("abc\xc3\xa9", 4));          // the last character would pass the limit
    CHECK(!session_valid_utf8(NULL, 5));

    char id[SESSION_ID_LENGTH + 1], other[SESSION_ID_LENGTH + 1];
    CHECK(session_new_id(id));
    CHECK(session_new_id(other));
    CHECK(session_valid_id(id));
    CHECK(strcmp(id, other) != 0);
    CHECK(id[14] == '4');
    CHECK(strchr("89ab", id[19]) != NULL);
    CHECK(session_valid_id(A));
    CHECK(!session_valid_id("0F0E0D0C-0B0A-4908-8706-050403020100"));  // made here: lowercase only
    CHECK(!session_valid_id("{0f0e0d0c-0b0a-4908-8706-050403020100}"));
    CHECK(!session_valid_id("0f0e0d0c0b0a49088706050403020100"));
    CHECK(!session_valid_id("../../etc/passwd"));
    CHECK(!session_valid_id(NULL));
}

static void test_store(void) {
    struct session_store *store = session_store_create();
    struct session_window_state state = box(10, 20, 640, 480), out;
    state.maximized = true;
    state.workspace = 3;

    CHECK(session_store_put(store, "host", A, "main", &state, 100));
    CHECK(session_store_has_session(store, "host", A));
    CHECK(!session_store_has_session(store, "compartment:work", A));  // another owner sees nothing
    CHECK(!session_store_has_session(store, "host", B));
    CHECK(session_store_lookup(store, "host", A, "main", &out));
    CHECK(out.has_box && out.x == 10 && out.y == 20 && out.width == 640 && out.height == 480);
    CHECK(out.maximized && !out.fullscreen && !out.minimized && out.workspace == 3 && out.layout == 7);
    CHECK(!session_store_lookup(store, "compartment:work", A, "main", &out));

    // Replacing keeps one entry.
    state.x = 30;
    CHECK(session_store_put(store, "host", A, "main", &state, 101));
    CHECK(session_store_count(store) == 1);
    CHECK(session_store_lookup(store, "host", A, "main", &out) && out.x == 30);

    // Bad input is refused.
    CHECK(!session_store_put(store, "host", "not-an-id", "x", &state, 1));
    CHECK(!session_store_put(store, "", A, "x", &state, 1));
    CHECK(!session_store_put(store, "host", A, "bad\xff", &state, 1));
    struct session_window_state broken = box(0, 0, 0, 10);
    CHECK(!session_store_put(store, "host", A, "x", &broken, 1));
    broken = box(5000000, 0, 10, 10);
    CHECK(!session_store_put(store, "host", A, "x", &broken, 1));
    struct session_window_state no_box = {.minimized = true};
    CHECK(session_store_put(store, "host", A, "nobox", &no_box, 1));

    // Rename.
    CHECK(session_store_put(store, "host", A, "second", &state, 102));
    CHECK(!session_store_rename(store, "host", A, "second", "main"));  // taken
    CHECK(session_store_rename(store, "host", A, "second", "third"));
    CHECK(!session_store_contains(store, "host", A, "second"));
    CHECK(session_store_contains(store, "host", A, "third"));
    CHECK(!session_store_rename(store, "host", A, "missing", "other"));

    // Removal.
    CHECK(session_store_put(store, "host", B, "main", &state, 103));
    CHECK(session_store_remove_window(store, "host", A, "third"));
    CHECK(!session_store_remove_window(store, "host", A, "third"));
    CHECK(!session_store_remove_session(store, "compartment:work", A));
    CHECK(session_store_remove_session(store, "host", A));
    CHECK(!session_store_has_session(store, "host", A));
    CHECK(session_store_has_session(store, "host", B));
    session_store_destroy(store);
}

static void test_text(void) {
    struct session_store *store = session_store_create();
    struct session_window_state state = box(-100, 50, 800, 600);
    state.fullscreen = true;
    const char *odd = "tab\there\nnew\\line\rend";
    CHECK(session_store_put(store, "compartment:work", A, odd, &state, 1234567890));
    CHECK(session_store_put(store, "host", B, "plain", &state, 5));
    size_t length;
    char *text = session_store_text(store, &length);
    CHECK(text && strncmp(text, "carabiner-session-restore v1\n", 29) == 0);
    CHECK(text && strlen(text) == length);
    // One line per window: the escapes keep the odd name on its line.
    size_t lines = 0;
    for (size_t i = 0; text && i < length; i++) lines += text[i] == '\n';
    CHECK(lines == 3);

    struct session_store *copy = session_store_create();
    session_store_load_text(copy, text, length);
    struct session_window_state out;
    CHECK(session_store_count(copy) == 2);
    CHECK(session_store_lookup(copy, "compartment:work", A, odd, &out));
    CHECK(out.x == -100 && out.y == 50 && out.width == 800 && out.height == 600 && out.fullscreen);
    CHECK(session_store_lookup(copy, "host", B, "plain", &out));
    free(text);

    // Damaged lines are skipped, good ones kept.
    const char damaged[] =
        "carabiner-session-restore v1\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\tgood\t1\t0\t0\t10\t10\t7\t1\t0\n"
        "W\thost\tnot-an-id\tbad\t1\t0\t0\t10\t10\t7\t1\t0\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\tflags\t1\t0\t0\t10\t10\t7\t99\t0\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\tescape\\q\t1\t0\t0\t10\t10\t7\t1\t0\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\tshort\t1\t0\t0\t10\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\textra\t1\t0\t0\t10\t10\t7\t1\t0\t9\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\tnumber\t1\t0x\t0\t10\t10\t7\t1\t0\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\tzero\t1\t0\t0\t0\t10\t7\t1\t0\n"
        "X\twhat\n"
        "W\thost\t" "0f0e0d0c-0b0a-4908-8706-050403020100" "\tunfinished\t1\t0\t0\t10\t10\t7\t1\t0";
    session_store_load_text(copy, damaged, sizeof(damaged) - 1);
    CHECK(session_store_count(copy) == 1);
    CHECK(session_store_contains(copy, "host", A, "good"));

    const char nul[] = "carabiner-session-restore v1\n"
        "W\thost\t0f0e0d0c-0b0a-4908-8706-050403020100\tna\0me\t1\t0\t0\t10\t10\t7\t1\t0\n";
    session_store_load_text(copy, nul, sizeof(nul) - 1);
    CHECK(session_store_count(copy) == 0);

    session_store_load_text(copy, "something else\n", 15);
    CHECK(session_store_count(copy) == 0);
    session_store_destroy(copy);
    session_store_destroy(store);
}

static void test_limits(void) {
    struct session_store *store = session_store_create();
    struct session_window_state state = box(0, 0, 100, 100);
    char name[32];
    for (int i = 0; i < SESSION_STORE_MAX_WINDOWS + 10; i++) {
        snprintf(name, sizeof(name), "w%d", i);
        CHECK(session_store_put(store, "host", A, name, &state, 1000 + i));
    }
    CHECK(session_store_count(store) == SESSION_STORE_MAX_WINDOWS);
    CHECK(!session_store_contains(store, "host", A, "w0"));   // the least recently used went first
    CHECK(!session_store_contains(store, "host", A, "w9"));
    CHECK(session_store_contains(store, "host", A, "w10"));
    session_store_destroy(store);

    // The text stays under its byte limit by dropping the oldest windows.
    store = session_store_create();
    static char big[SESSION_NAME_MAX + 1];
    for (int i = 0; i < 400; i++) {
        memset(big, 'a' + i % 26, 4000);
        snprintf(big + 4000, sizeof(big) - 4000, "%d", i);
        CHECK(session_store_put(store, "host", A, big, &state, i));
    }
    size_t length;
    char *text = session_store_text(store, &length);
    CHECK(text && length <= SESSION_STORE_MAX_BYTES);
    CHECK(session_store_count(store) < 400 && session_store_count(store) > 200);
    memset(big, 'a' + 399 % 26, 4000);
    snprintf(big + 4000, sizeof(big) - 4000, "%d", 399);
    CHECK(session_store_contains(store, "host", A, big));
    free(text);
    session_store_destroy(store);
}

static void test_files(void) {
    char state_home[512], path[4096];
    snprintf(state_home, sizeof(state_home), "%s/state", root);
    setenv("XDG_STATE_HOME", state_home, 1);
    CHECK(session_store_path(path, sizeof(path)));
    char expected[600];
    snprintf(expected, sizeof(expected), "%s/carabiner/session-restore.v1", state_home);
    CHECK(strcmp(path, expected) == 0);

    struct session_store *store = session_store_create();
    struct session_window_state state = box(1, 2, 3, 4);
    CHECK(session_store_put(store, "host", A, "main", &state, 9));
    CHECK(session_store_save(store, path));
    struct stat info;
    CHECK(stat(path, &info) == 0 && (info.st_mode & 0777) == 0600);
    struct session_store *loaded = session_store_create();
    session_store_load(loaded, path);
    CHECK(session_store_contains(loaded, "host", A, "main"));
    char missing[4200];
    snprintf(missing, sizeof(missing), "%s.missing", path);
    session_store_load(loaded, missing);
    CHECK(session_store_count(loaded) == 0);
    session_store_destroy(loaded);
    session_store_destroy(store);

    setenv("XDG_STATE_HOME", "relative", 1);
    setenv("HOME", root, 1);
    CHECK(session_app_list_path(path, sizeof(path)));
    snprintf(expected, sizeof(expected), "%s/.local/state/plasmasessionrestorestaterc", root);
    CHECK(strcmp(path, expected) == 0);
}

static void test_layout_hash(void) {
    struct session_output one[] = {
        {.name = "eDP-1", .x = 0, .y = 0, .width = 1920, .height = 1200, .scale_milli = 1500},
        {.name = "DP-2", .x = 1280, .y = 0, .width = 2560, .height = 1440, .scale_milli = 1000},
    };
    struct session_output swapped[] = { one[1], one[0] };
    CHECK(session_layout_hash(one, 2) == session_layout_hash(swapped, 2));
    struct session_output moved[] = { one[0], one[1] };
    moved[1].x = 1281;
    CHECK(session_layout_hash(one, 2) != session_layout_hash(moved, 2));
    CHECK(session_layout_hash(one, 1) != session_layout_hash(one, 2));
    struct session_output twins[] = { one[0], one[0] };
    CHECK(session_layout_hash(twins, 2) != session_layout_hash(twins, 1));
}

static void test_app_list(void) {
    CHECK(session_login_mode_from_text(NULL) == SESSION_LOGIN_RESTORE_PREVIOUS);
    CHECK(session_login_mode_from_text("[General]\nconfirmLogout=false\n") == SESSION_LOGIN_RESTORE_PREVIOUS);
    CHECK(session_login_mode_from_text("[General]\nloginMode=emptySession\n") == SESSION_LOGIN_EMPTY);
    CHECK(session_login_mode_from_text("[General]\nloginMode=restoreSavedSession\n") == SESSION_LOGIN_RESTORE_SAVED);
    CHECK(session_login_mode_from_text("[Other]\nloginMode=emptySession\n") == SESSION_LOGIN_RESTORE_PREVIOUS);

    CHECK(session_app_excluded("org.kde.konsole.desktop,firefox.desktop", "firefox.desktop"));
    CHECK(session_app_excluded("a.desktop:b.desktop", "b.desktop"));
    CHECK(!session_app_excluded("org.kde.konsole.desktop", "konsole.desktop"));
    CHECK(!session_app_excluded("", "a.desktop"));
    CHECK(!session_app_excluded(NULL, "a.desktop"));

    const char *ids[] = {
        "org.kde.dolphin.desktop", "", NULL, "org.kde.dolphin.desktop", "firefox.desktop",
        "bad]id.desktop", "org.kde.konsole.desktop",
    };
    char *text = session_app_list_text(ids, sizeof(ids) / sizeof(*ids), "firefox.desktop");
    CHECK(text && strcmp(text,
        "[0]\nappId=org.kde.dolphin.desktop\n\n[1]\nappId=org.kde.konsole.desktop\n") == 0);
    free(text);
    text = session_app_list_text(ids, 0, NULL);
    CHECK(text && *text == '\0');
    free(text);

    char config[512], state[512], rc[600];
    snprintf(config, sizeof(config), "%s/config", root);
    snprintf(state, sizeof(state), "%s/state2", root);
    mkdir(config, 0700);
    setenv("XDG_CONFIG_HOME", config, 1);
    setenv("XDG_STATE_HOME", state, 1);
    char path[4096];
    CHECK(session_app_list_path(path, sizeof(path)));
    const char *two[] = { "org.kde.kate.desktop", "org.kde.okular.desktop" };

    // No ksmserverrc: KDE's default, restore the previous logout.
    CHECK(session_save_app_list(two, 2));
    const char *written = read_file(path);
    CHECK(written && strcmp(written, "[0]\nappId=org.kde.kate.desktop\n\n[1]\nappId=org.kde.okular.desktop\n") == 0);

    snprintf(rc, sizeof(rc), "%s/ksmserverrc", config);
    write_file(rc, "[General]\nexcludeApps=org.kde.kate.desktop\n");
    CHECK(session_save_app_list(two, 2));
    written = read_file(path);
    CHECK(written && strcmp(written, "[0]\nappId=org.kde.okular.desktop\n") == 0);

    // Other modes leave the file as it is, as KDE does at logout.
    write_file(rc, "[General]\nloginMode=restoreSavedSession\n");
    CHECK(session_save_app_list(two, 1));
    written = read_file(path);
    CHECK(written && strcmp(written, "[0]\nappId=org.kde.okular.desktop\n") == 0);
    write_file(rc, "[General]\nloginMode=emptySession\n");
    CHECK(session_save_app_list(two, 1));
    written = read_file(path);
    CHECK(written && strcmp(written, "[0]\nappId=org.kde.okular.desktop\n") == 0);
}

int main(void) {
    if (!mkdtemp(root)) {
        perror("mkdtemp");
        return 1;
    }
    test_utf8_and_ids();
    test_store();
    test_text();
    test_limits();
    test_files();
    test_layout_hash();
    test_app_list();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("session restore: all checks passed");
    return 0;
}
