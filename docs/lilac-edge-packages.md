# Lilac on Alpine edge

The first-stage `onii-lilac` package integrates Android Translation Layer,
KDE Connect, the Rainbow device agent, and the Devices page with stock
Plasma Mobile. The separately installable `onii-lilac-shell` package is
the Lilac shell fork; it installs under `/usr/lib/lilac` alongside stock
Plasma Mobile. Installing it does not select or launch it.

The composite repository uses the exact aarch64 and x86_64 artifacts
from the same successful Lilac workspace run (see
`packaging/lavender-lockstep.env`), checks the workflow identity, source,
archive digest and original APK signature, then re-signs the package
into the edge repository. The stable Alpine lane is unchanged.
Composite install qualification must check the first-stage metapackage
does not select the optional shell, explicit installation of the optional
shell, stock shell metadata unchanged, and the separate Lilac plugin
identity/files.

This is package availability and coexistence, not native session
qualification. The shell APK's existing build still uses the stock
Plasma Mobile workspace contract. Carabiner-native launch, touch/input,
DRM, suspend/resume and resource behavior on a device require separate
qualification. Stock Plasma Mobile remains the fallback.
