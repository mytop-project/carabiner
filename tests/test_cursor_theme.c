// The pointer theme choice as KWin 6.8 makes it (tracker #1017, piece K, K24): environment first at start when
// both values are set, else kcminputrc [Mouse], with KWin's defaults; theme names that can't leave an icon directory.

#include <stdio.h>
#include <string.h>

#include "cursor_theme.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static bool is(const struct cursor_theme_choice *choice, const char *name, int size) {
    const bool equal = !strcmp(choice->name, name) && choice->size == size;
    if (!equal) fprintf(stderr, "got %s %d, want %s %d\n", choice->name, choice->size, name, size);
    return equal;
}

static void test_names(void) {
    CHECK(cursor_theme_name_valid("breeze_cursors"));
    CHECK(cursor_theme_name_valid("Breeze_Light"));
    CHECK(cursor_theme_name_valid("Adwaita"));
    CHECK(cursor_theme_name_valid("My Theme 2"));
    CHECK(!cursor_theme_name_valid(NULL));
    CHECK(!cursor_theme_name_valid(""));
    CHECK(!cursor_theme_name_valid("."));
    CHECK(!cursor_theme_name_valid(".."));
    CHECK(!cursor_theme_name_valid("../../etc"));
    CHECK(!cursor_theme_name_valid("/usr/share/icons/breeze"));
    CHECK(!cursor_theme_name_valid("a\\b"));
    CHECK(!cursor_theme_name_valid(" leading"));
    CHECK(!cursor_theme_name_valid("trailing "));
    CHECK(!cursor_theme_name_valid("tab\there"));
    char long_name[200];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    CHECK(!cursor_theme_name_valid(long_name));
}

static void test_kcminputrc(void) {
    struct cursor_theme_choice choice;
    // KWin's defaults with no file, no group or no keys.
    cursor_theme_from_kcminputrc(NULL, &choice);
    CHECK(is(&choice, "default", 24));
    cursor_theme_from_kcminputrc("[Keyboard]\nRepeatRate=25\n", &choice);
    CHECK(is(&choice, "default", 24));
    // What the Cursors page writes.
    cursor_theme_from_kcminputrc("[Mouse]\ncursorTheme=Breeze_Light\ncursorSize=36\n", &choice);
    CHECK(is(&choice, "Breeze_Light", 36));
    // One key alone.
    cursor_theme_from_kcminputrc("[Mouse]\ncursorSize=48\n", &choice);
    CHECK(is(&choice, "default", 48));
    // Bad values fall back one by one.
    cursor_theme_from_kcminputrc("[Mouse]\ncursorTheme=../../tmp/x\ncursorSize=4\n", &choice);
    CHECK(is(&choice, "default", 24));
    cursor_theme_from_kcminputrc("[Mouse]\ncursorTheme=Adwaita\ncursorSize=lots\n", &choice);
    CHECK(is(&choice, "Adwaita", 24));
    cursor_theme_from_kcminputrc("[Mouse]\ncursorTheme=Adwaita\ncursorSize=9999\n", &choice);
    CHECK(is(&choice, "Adwaita", 24));
    // Keys in another group don't count.
    cursor_theme_from_kcminputrc("[Touchpad]\ncursorTheme=Adwaita\n[Mouse]\nX11LibInputXAccelProfileFlat=true\n", &choice);
    CHECK(is(&choice, "default", 24));
}

static void test_initial(void) {
    struct cursor_theme_choice choice;
    const char *rc = "[Mouse]\ncursorTheme=Breeze_Light\ncursorSize=32\n";
    // Both environment values set: they win, as in Cursor::loadThemeSettings.
    cursor_theme_initial("Adwaita", "48", rc, &choice);
    CHECK(is(&choice, "Adwaita", 48));
    // Only one set, or a bad one: kcminputrc.
    cursor_theme_initial("Adwaita", NULL, rc, &choice);
    CHECK(is(&choice, "Breeze_Light", 32));
    cursor_theme_initial(NULL, "48", rc, &choice);
    CHECK(is(&choice, "Breeze_Light", 32));
    cursor_theme_initial("", "48", rc, &choice);
    CHECK(is(&choice, "Breeze_Light", 32));
    cursor_theme_initial("Adwaita", "abc", rc, &choice);
    CHECK(is(&choice, "Breeze_Light", 32));
    cursor_theme_initial("../x", "48", rc, &choice);
    CHECK(is(&choice, "Breeze_Light", 32));
    // Nothing anywhere: KWin's defaults.
    cursor_theme_initial(NULL, NULL, NULL, &choice);
    CHECK(is(&choice, "default", 24));
}

static void test_equal(void) {
    struct cursor_theme_choice a = {.name = "breeze_cursors", .size = 24};
    struct cursor_theme_choice b = a;
    CHECK(cursor_theme_choice_equal(&a, &b));
    b.size = 32;
    CHECK(!cursor_theme_choice_equal(&a, &b));
    b = a;
    snprintf(b.name, sizeof(b.name), "Adwaita");
    CHECK(!cursor_theme_choice_equal(&a, &b));
}

int main(void) {
    test_names();
    test_kcminputrc();
    test_initial();
    test_equal();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("cursor theme: all checks passed\n");
    return 0;
}
