# Onii Lavender and Onii Lilac preview guide

## Choose a session

In a Fedora 45 preview environment prepared with the matching session packages, open the session selector at sign-in. Use the Linux desktop or mobile entry for your preview and the corresponding stock entry to return to the KDE session.

| Preview | Entry at sign-in | Stock session |
| --- | --- | --- |
| Onii Lavender desktop | **Lavender (Preview)**. [Lavender session entry](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-native-lavender.desktop) | **Plasma (Wayland)**. [KDE Plasma session entry](https://github.com/mytop-project/plasma-workspace/blob/dc161e0074bca6c73d5bf58bfb1d9558dc7fedd2/login-sessions/plasmawayland.desktop.cmake) |
| Onii Lilac Linux mobile | **Lilac (Preview)**. [Lilac session packaging](https://github.com/mytop-project/plasma-mobile/blob/23b802cb55034e53811785cded6d505dca9c2f92/packaging/fedora45/plasma-mobile-6.8.3.spec.patch) | **Plasma Mobile** (the stock mobile session in the same package). |

Lavender uses KDE Plasma desktop components. Lilac uses KDE Plasma Mobile components. The wiring launcher exposes `--native-lavender` and `--native-lilac`. An earlier Lavender package used `--native-plasma`. Use the installed greeter entry and compare its mode with the package revision if you are diagnosing startup. The frozen 6.8.3 wiring pair targets the Lavender trial. Confirm the separate mobile shell and greeter payload before trying Lilac. [Wiring launcher](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-session) · [Earlier Lavender entry](https://github.com/mytop-project/droidtop/blob/ada236fecc2fdac21bca2a6c80ae4bd00ad3e4e7/desktop-linux/mytop-native-plasma.desktop) · [Candidate worksheet](fedora45-preview-acceptance.md)

## Sign out and return to the stock session

After signing out of the preview, select the stock entry at the sign-in screen and sign in again. Graphical sign-in, sign-out and fallback still need verification in the Fedora 45 VM. The package job establishes the review artifact and install-check result. [Fedora 45 package job](https://github.com/mytop-project/plasma-workspace/actions/runs/46996792214/job/143878294445)

## Guide sections pending preview validation

- Getting started with the matching Fedora 45 preview packages.
- Lavender desktop controls and display settings.
- Lilac touch navigation, on-screen keyboard and rotation.

See [session troubleshooting](preview-session-troubleshooting.md) for a missing entry or failed sign-in.
