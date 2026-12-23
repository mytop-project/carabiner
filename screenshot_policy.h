// Screenshots for KDE tools (tracker issue 1017, piece H): who may take one, and how the picture is laid out. This
// module only decides and computes; it has no Wayland, no bus and no pixels, so all of it is unit-tested.
//
// Who may capture (display control is a secure privilege, tracker issue 1004). KWin 6.8 lets any program on the bus
// call ScreenShot2. Lavender lets a program capture only when:
//  - its executable, and the directory holding it, belong to root and nobody else can write them, so the user's own
//    processes cannot swap the program;
//  - a desktop file in a system applications directory, itself root-owned and not writable by anyone else, names that
//    executable in Exec= and lists the interface in X-KDE-DBUS-Restricted-Interfaces (KDE's own key; Spectacle's
//    desktop file carries it). Desktop files in the user's home never count: any program could write one.
// The caller's identity (same user, executable not replaced) is checked by the caller with caller_identity.h first.
#ifndef MYTOP_SCREENSHOT_POLICY_H
#define MYTOP_SCREENSHOT_POLICY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct screenshot_policy_config {
    const char *const *application_dirs; // where desktop files are trusted
    size_t application_dir_count;
    const char *const *program_dirs;     // where a bare program name in Exec= is looked up, in order
    size_t program_dir_count;
    uid_t trusted_owner;                 // root in the compositor; the test's own user in tests
};

// /usr/share/applications and /usr/local/share/applications; /usr/bin, /usr/local/bin, /usr/sbin, /usr/libexec, /bin.
const struct screenshot_policy_config *screenshot_policy_system(void);

// True when the file and the directory holding it are owned by `owner` and writable by nobody else. Symbolic links
// are followed only through stat(); the check is on what they point to.
bool screenshot_policy_file_trusted(const char *path, uid_t owner);

// Reads a desktop file's text. True when its [Desktop Entry] group lists `interface` in
// X-KDE-DBUS-Restricted-Interfaces (separated by ';' or ','); `program` then gets the first word of Exec=, quotes
// removed. False for a missing Exec= or a program longer than `program_size`.
bool screenshot_policy_desktop_grants(const char *contents, const char *interface, char *program, size_t program_size);

// The full decision for a caller running `exe` (the canonical path /proc reports). `why` gets a short reason when
// the answer is no.
bool screenshot_policy_allows(const struct screenshot_policy_config *config, const char *exe, const char *interface,
    char *why, size_t why_size);

// Picture layout. All rectangles are logical (layout) coordinates.
#define SHOT_MAX_SOURCES 16
#define SHOT_MAX_SIDE 16384
#define SHOT_MAX_BYTES (256u * 1024u * 1024u)
#define SHOT_WINDOW ((size_t)-1)

struct shot_rect {
    int x, y, width, height;
};

struct shot_screen {
    const char *name;
    struct shot_rect box;
    double scale;
};

// One captured thing and where it lands in the picture, in logical units relative to the picture's top left.
struct shot_source {
    size_t screen; // index into the screens given, or SHOT_WINDOW
    double x, y, width, height;
};

struct shot_plan {
    struct shot_rect area;   // what the picture shows
    double scale;            // pixels per logical unit
    uint32_t width, height;  // picture size in pixels
    struct shot_source sources[SHOT_MAX_SOURCES];
    size_t source_count;
};

// A logical area across the screens. With `native`, the scale is the largest among the screens it touches, as in
// KWin; otherwise 1. False when the area is empty, touches no screen, or the picture would be too large.
bool shot_plan_area(const struct shot_screen *screens, size_t count, struct shot_rect area, bool native,
    struct shot_plan *out);
// Every screen together (CaptureWorkspace).
bool shot_plan_workspace(const struct shot_screen *screens, size_t count, bool native, struct shot_plan *out);
// One screen (CaptureScreen, CaptureActiveScreen). With `native` its own scale, else 1.
bool shot_plan_screen(const struct shot_screen *screens, size_t count, size_t index, bool native,
    struct shot_plan *out);
// One window of logical size `width` x `height`. `native_scale` is the scale of the screens it is on.
bool shot_plan_window(int width, int height, double native_scale, bool native, struct shot_plan *out);

// The index of the screen with this name, or SIZE_MAX.
size_t shot_find_screen(const struct shot_screen *screens, size_t count, const char *name);

// The helper's report: "ok WIDTH HEIGHT STRIDE FORMAT\n". True only for that exact shape with values that match
// the plan (width, height, stride = width * 4, a known format).
bool shot_parse_status(const char *line, const struct shot_plan *plan, uint32_t *stride, uint32_t *format);

// QImage::Format_ARGB32_Premultiplied: what the helper writes (cairo ARGB32, native byte order).
#define SHOT_QIMAGE_ARGB32_PREMULTIPLIED 6u

#endif
