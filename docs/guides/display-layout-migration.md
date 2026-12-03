# Move a KDE Plasma display layout to Lavender

The Fedora preview packaging installs the snapshot converter as `lavender-display-layout`. The converter reads JSON from standard input and writes Lavender settings only when invoked with `install-new`. [RPM specification](../../packaging/mytop-desktop.spec#L134) · [Converter source](../../tools/plasma-display-layout.py) · [Command reference](../man/lavender-display-layout.1)

**Check the session revision before installing.** The donor RPM uses the normal per-user settings directory. The wiring launcher uses a profile-specific `XDG_CONFIG_HOME` under `~/.local/share/lavender/`. Keep to print-only review until the desktop owner confirms the artifact and the target profile. [Wiring profile source](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-lavender-env) · [Wiring launcher reference](../man/mytop-session.1)

For maintainers reviewing the wiring revision, the launcher chooses `session` or `nested` and appends `-mobile` for Lilac. The compositor reads `mytop/output-layout` below the resulting profile's `config` directory. For example, the desktop greeter profile resolves to `~/.local/share/lavender/session/config/mytop/output-layout`; the nested mobile profile resolves to `~/.local/share/lavender/nested-mobile/config/mytop/output-layout`. The launcher also retains the host config path for selected launcher settings, such as lock-before-sleep. Confirm the running session's effective path before making a change. [Profile helper](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-lavender-env#L21-L35) · [Launcher](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-session#L110-L157) · [Compositor configuration reader](https://github.com/mytop-project/carabiner/blob/b1431b1eb7e3608ed4054ee1a0c70283fb6b6c8f/output_config.c#L23-L37)

## Capture and review

From the stock KDE Plasma session, save the current layout and inspect the conversion. These converter modes print to standard output. Keep the display connections the same during review. Choose a fresh snapshot filename if you already have a file at the example path.

```sh
kscreen-doctor --json > "$HOME/stock-display-snapshot.json"
lavender-display-layout output-layout < "$HOME/stock-display-snapshot.json"
lavender-display-layout primary-output < "$HOME/stock-display-snapshot.json"
```


## Apply to the confirmed preview profile

After confirming the candidate and the intended per-user profile with the desktop owner, set `XDG_CONFIG_HOME` for just the converter command. For example, the pinned wiring launcher uses the path below for the non-nested Lavender desktop profile. Use the confirmed mobile or nested path for other profiles, and the normal per-user config root for the older donor.

```sh
XDG_CONFIG_HOME="$HOME/.local/share/lavender/session/config" \
  lavender-display-layout install-new < "$HOME/stock-display-snapshot.json"
```

Compare the printed destination with the intended profile. The converter reports a conflict and preserves an existing layout or primary override. Leave that setting in place and record the conflict.

Save open work and use the [session selector](lavender-lilac.md#choose-a-session) to start the preview. Compare the displays and primary output with stock KDE. If the preview layout is unsuitable, sign out and choose the stock entry. This switches sessions and retains the preview settings file for review.

The converter checks that the snapshot has one active primary display and rejects mirrored or same-origin active displays. It also checks connector names, positions, scale, rotation and current modes before installing. A successful conversion establishes that the snapshot met those input checks. Verify display behavior in the actual graphical session. [Converter source](../../tools/plasma-display-layout.py) · [Fedora 45 acceptance worksheet](fedora45-preview-acceptance.md)
