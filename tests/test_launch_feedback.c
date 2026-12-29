// SPDX-License-Identifier: GPL-3.0-only
// Launch feedback logic: klaunchrc, desktop file lookup, and KWin's size and bounce maths.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "launch_feedback.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static char root[] = "/tmp/launch-feedback-XXXXXX";

static void write_file(const char *relative, const char *content) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    // Create parent directories.
    for (char *p = path + strlen(root) + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(path, 0700);
            *p = '/';
        }
    }
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(1); }
    fputs(content, f);
    fclose(f);
}

static void test_config(void) {
    struct launch_feedback_config c;
    launch_feedback_config_defaults(&c);
    CHECK(c.pointer && c.bouncing && !c.blinking && c.timeout_ms == 5000);

    char path[512];
    snprintf(path, sizeof(path), "%s/missing", root);
    launch_feedback_read_config(path, &c);
    CHECK(c.pointer && c.bouncing && c.timeout_ms == 5000);

    write_file("klaunchrc", "[FeedbackStyle]\nBusyCursor=false\nTaskbarButton=true\n\n[BusyCursorSettings]\n"
        "Bouncing=false\nBlinking=true\nTimeout=12\n[TaskbarButtonSettings]\nTimeout=30\n");
    snprintf(path, sizeof(path), "%s/klaunchrc", root);
    launch_feedback_read_config(path, &c);
    CHECK(!c.pointer && !c.bouncing && c.blinking && c.timeout_ms == 12000);

    // Bad values keep what was there; the task manager's timeout is not ours.
    launch_feedback_config_defaults(&c);
    write_file("klaunchrc", "[BusyCursorSettings]\nTimeout=0\nBouncing=maybe\n[TaskbarButtonSettings]\nTimeout=30\n");
    launch_feedback_read_config(path, &c);
    CHECK(c.bouncing && c.timeout_ms == 5000);
}

static void test_app_ids(void) {
    CHECK(launch_feedback_valid_app_id("org.kde.dolphin"));
    CHECK(launch_feedback_valid_app_id("firefox"));
    CHECK(launch_feedback_valid_app_id("com.oniimediaworks.lavendersettings"));
    CHECK(!launch_feedback_valid_app_id(""));
    CHECK(!launch_feedback_valid_app_id(NULL));
    CHECK(!launch_feedback_valid_app_id("../../etc/passwd"));
    CHECK(!launch_feedback_valid_app_id("a/b"));
    CHECK(!launch_feedback_valid_app_id(".hidden"));
    char longer[260];
    memset(longer, 'a', sizeof(longer) - 1);
    longer[sizeof(longer) - 1] = '\0';
    CHECK(!launch_feedback_valid_app_id(longer));
}

static void test_desktop_files(void) {
    char home[512], dirs[1100];
    snprintf(home, sizeof(home), "%s/home", root);
    snprintf(dirs, sizeof(dirs), "%s/local:%s/system", root, root);

    write_file("system/applications/org.kde.dolphin.desktop",
        "[Desktop Entry]\nName=Dolphin\nIcon=system-file-manager\nExec=dolphin %u\n"
        "[Desktop Action new]\nIcon=window-new\n");
    write_file("system/applications/quiet.desktop", "[Desktop Entry]\nIcon=quiet\nStartupNotify=false\n");
    write_file("system/applications/kdequiet.desktop",
        "[Desktop Entry]\nIcon=kq\nStartupNotify=true\nX-KDE-StartupNotify=false\n");
    write_file("system/applications/hidden.desktop", "[Desktop Entry]\nIcon=h\nHidden=true\n");
    write_file("home/applications/masked.desktop", "[Desktop Entry]\nHidden=true\n");
    write_file("system/applications/masked.desktop", "[Desktop Entry]\nIcon=system-masked\n");
    write_file("local/applications/masked-local.desktop", "[Desktop Entry]\nHidden=true\n");
    write_file("system/applications/masked-local.desktop", "[Desktop Entry]\nIcon=system-masked\n");
    write_file("system/applications/badicon.desktop", "[Desktop Entry]\nIcon=../../evil\n");
    write_file("system/applications/pathicon.desktop", "[Desktop Entry]\nIcon=/usr/share/pixmaps/app.png\n");
    write_file("local/applications/override.desktop", "[Desktop Entry]\nIcon=from-local\n");
    write_file("system/applications/override.desktop", "[Desktop Entry]\nIcon=from-system\n");
    write_file("home/applications/override.desktop", "[Desktop Entry]\nIcon=from-home\n");
    write_file("system/applications/noentry.desktop", "[Something Else]\nIcon=x\n");

    struct launch_app app;
    CHECK(launch_feedback_find_app("org.kde.dolphin", home, dirs, &app));
    CHECK(app.found && app.notify && strcmp(app.icon, "system-file-manager") == 0);
    CHECK(launch_feedback_find_app("quiet", home, dirs, &app) && !app.notify);
    CHECK(launch_feedback_find_app("kdequiet", home, dirs, &app) && !app.notify);
    CHECK(!launch_feedback_find_app("hidden", home, dirs, &app) && !app.found);
    CHECK(!launch_feedback_find_app("masked", home, dirs, &app) && !app.found);
    CHECK(!launch_feedback_find_app("masked-local", home, dirs, &app) && !app.found);
    CHECK(launch_feedback_find_app("badicon", home, dirs, &app) && app.icon[0] == '\0');
    CHECK(launch_feedback_find_app("pathicon", home, dirs, &app) && strcmp(app.icon, "/usr/share/pixmaps/app.png") == 0);
    CHECK(launch_feedback_find_app("override", home, dirs, &app) && strcmp(app.icon, "from-home") == 0);
    CHECK(launch_feedback_find_app("override", NULL, dirs, &app) && strcmp(app.icon, "from-local") == 0);
    CHECK(!launch_feedback_find_app("noentry", home, dirs, &app));
    CHECK(!launch_feedback_find_app("absent", home, dirs, &app));
    CHECK(!launch_feedback_find_app("../system/applications/quiet", home, dirs, &app));
}

static void test_maths(void) {
    CHECK(launch_feedback_icon_size(24) == 16);
    CHECK(launch_feedback_icon_size(48) == 32);
    CHECK(launch_feedback_icon_size(1) == 16);
    CHECK(launch_feedback_offset(16) == 15);
    CHECK(launch_feedback_offset(24) == 23);
    CHECK(launch_feedback_offset(48) == 31);
    CHECK(launch_feedback_offset(64) == 39);

    struct launch_feedback_frame f;
    launch_feedback_frame_at(24, false, 1234, &f);
    CHECK(f.dx == 23 && f.dy == 23 && f.width == 16 && f.height == 16);

    // Bouncing: rests 8 px low at the start of each 500 ms period, 16 px high in the middle.
    launch_feedback_frame_at(24, true, 0, &f);
    CHECK(f.dy >= 23 + 8 && f.dy <= 23 + 8 + 2);
    launch_feedback_frame_at(24, true, 250, &f);
    CHECK(f.dy <= 23 - 16 + 3);
    launch_feedback_frame_at(24, true, 500, &f);
    struct launch_feedback_frame g;
    launch_feedback_frame_at(24, true, 0, &g);
    CHECK(f.dx == g.dx && f.dy == g.dy && f.width == g.width && f.height == g.height);
    // The squash never goes beyond 12/64 of the size.
    for (uint32_t t = 0; t < 500; t += 10) {
        launch_feedback_frame_at(24, true, t, &f);
        CHECK(f.width >= 13 && f.width <= 19 && f.height >= 13 && f.height <= 19);
    }

    // Clamp: near the bottom right corner of a 1000x800 output the icon stays inside, margin 5 px.
    launch_feedback_frame_at(24, false, 0, &f);
    launch_feedback_clamp(24, 995, 795, 0, 0, 1000, 800, &f);
    CHECK(995 + f.dx + f.width <= 1000 - 5);
    CHECK(795 + f.dy + f.height <= 800 - 5);
    launch_feedback_frame_at(24, false, 0, &f);
    launch_feedback_clamp(24, 100, 100, 0, 0, 1000, 800, &f);
    CHECK(f.dx == 23 && f.dy == 23);
}

int main(void) {
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }
    test_config();
    test_app_ids();
    test_desktop_files();
    test_maths();
    char command[600];
    snprintf(command, sizeof(command), "rm -rf -- '%s'", root);
    if (system(command) != 0) fprintf(stderr, "could not remove %s\n", root);
    if (failures) {
        fprintf(stderr, "launch feedback: %d check(s) failed\n", failures);
        return 1;
    }
    printf("launch feedback: all checks passed\n");
    return 0;
}
