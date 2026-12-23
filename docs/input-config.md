# Pointer settings file (old)

Mouse and touchpad settings are now set from Lavender Settings' stock KDE Mouse
and Touchpad pages, and kept where KDE keeps them: `kcminputrc` in the
session's config home, group `[Libinput][<vendor>][<product>][<device name>]`,
with `[Libinput][Defaults][Touchpad]` and `[Libinput][Defaults][Pointer]`
replacing the built-in defaults (`kwin_input_devices.h`, tracker #1017 K3).

Carabiner still reads `${XDG_CONFIG_HOME:-$HOME/.config}/mytop/input` from
before that, as a layer between the defaults and `kcminputrc`: a value saved
for a device in `kcminputrc` wins over this file. Nothing writes this file any
more. `tap=on` adds nothing (tap-to-click is already on by default, as in KDE);
`tap=off` still turns it off.

## Format

One line per entry: a device class, then `key=value` words. `#` starts a
comment. A later line overrides an earlier one, key by key. Invalid words are
skipped and logged; they never discard the rest of the file.

```text
# Laptop touchpad
touchpad tap=on natural-scroll=on accel=0.3 scroll=two-finger click=fingers
# External mouse
pointer accel=0 accel-profile=flat
```

Classes: `touchpad` (a pointer device that supports tap) and `pointer` (every
other pointer device).

| Key | Values | Applies to |
| --- | --- | --- |
| `tap` | on, off | touchpad |
| `natural-scroll` | on, off | both |
| `accel` | -1.0 to 1.0 (pointer speed) | both |
| `accel-profile` | flat, adaptive | both |
| `scroll` | two-finger, edge, button, none | both, where the device supports it |
| `click` | areas, fingers | touchpad |
| `disable-while-typing` | on, off | devices that support it |
| `left-handed` | on, off | devices that support it |
| `middle-emulation` | on, off | devices that support it |
| `disable-with-mouse` | on, off | touchpad |

Booleans also accept true/false, yes/no and 1/0.

## Defaults

With no file, touchpads get tap-to-click on. Everything else keeps the libinput
default for that device. A key that is not listed is never touched.

A setting a device does not support is skipped without an error.
