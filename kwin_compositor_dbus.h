// KWin's /Compositor object (org.kde.kwin.Compositing) on org.kde.KWin, as KWin 6.8 has it
// (src/org.kde.kwin.Compositing.xml). Tracker issue 1017, item K18. On Wayland compositing is always on and cannot be
// switched off, so the answers are fixed apart from the renderer: active and compositingPossible are true,
// compositingNotPossibleReason is empty, openGLIsBroken is false, platformRequiresCompositing is true,
// reinitialize() is accepted and changes nothing, and compositingToggled never fires.
#ifndef MYTOP_KWIN_COMPOSITOR_DBUS_H
#define MYTOP_KWIN_COMPOSITOR_DBUS_H

struct kwin_compositor_dbus;

// KWin's name for a wlroots renderer: "gles" for GLES2, "qpainter" for the software (pixman) renderer. Vulkan has no
// KWin value and is reported as "gles". `renderer` is "gles2", "pixman", "vulkan" or NULL (unknown: "gles").
const char *kwin_compositor_type_for_renderer(const char *renderer);

// Registers /Compositor on the bus the facade holds (an sd_bus *). `renderer` as above; it is copied.
struct kwin_compositor_dbus *kwin_compositor_dbus_create(void *sd_bus_handle, const char *renderer);
void kwin_compositor_dbus_destroy(struct kwin_compositor_dbus *compositor);

#endif
