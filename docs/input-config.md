# Pointer settings file

Carabiner applies touchpad and mouse settings from
`${XDG_CONFIG_HOME:-$HOME/.config}/mytop/input` when it starts, and to each
pointer device as it appears. Restart the session after editing. This is the
file Lavender Settings' Mouse and Touchpad pages will write.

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
