# Fedora 45 preview acceptance

Use this worksheet to record an authorized graphical sign-in trial in an isolated Fedora 45 VM. The desktop owner selects the candidate and runs the trial. The [preview guide](lavender-lilac.md) lists the session selector entries.

## Candidate record

- Fedora image and architecture, plus the KDE package version under review.
- Workflow run and job for each artifact, artifact IDs and digests, and exact source revisions from each manifest.
- Package versions present during the trial and the stock session entries available before sign-in.

## Fedora 45 wiring candidate

The first wiring review uses the matching x86_64 Fedora 45 artifacts for KDE 6.8.3.

| Artifact | Source revision and package CI |
| --- | --- |
| `mytop-fedora-45-x86_64-unstable` | Carabiner `b1431b1eb7e3608ed4054ee1a0c70283fb6b6c8f`. [Package run](https://github.com/mytop-project/carabiner/actions/runs/47166270395) |
| `lavender-fedora-45-x86_64-workspace-6.8.3` | Lavender Workspace `8e959ca1a6f7b05462c6985505b6198271b92fd0`. [Package run](https://github.com/mytop-project/lavender-workspace/actions/runs/47166277713) |

In the Carabiner artifact, compare `source-revisions.txt` with the expected launcher revision `db309e89ef77d31e05af832597e017629300b576` and container companion revision `198f8efc36d7521cc49502ff870b29d8673ef4c4`. Record the manifest and verified hashes alongside the installed package versions. The source checks for those companion revisions cover commit hygiene. [Launcher hygiene](https://github.com/mytop-project/oniidroid/actions/runs/47166267354) · [Containers hygiene](https://github.com/mytop-project/mytop-containers/actions/runs/47170629356)

The pinned RPM spec declares these executable payloads. Compare the installed files with those declarations when recording the candidate. The linked manuals are source references in this documentation series. [Wiring RPM file lists](https://github.com/mytop-project/carabiner/blob/b1431b1eb7e3608ed4054ee1a0c70283fb6b6c8f/packaging/mytop-desktop.spec#L208-L235)

| RPM | Declared executable | Source reference |
| --- | --- | --- |
| Main compositor RPM | `mytop-compositor` | [Compositor manual](../man/mytop-compositor.1) |
| `mytop-session-common` | `mytop-session` | [Launcher manual](../man/mytop-session.1) |
| `lavender-session` | `lavender-display-layout` | [Layout converter manual](../man/lavender-display-layout.1) |

Record each result at the level exercised. The nested wiring trial starts the installed launcher with `mytop-session --native-lavender` and observes the test window and teardown. Graphical greeter login, direct GPU use and return to stock KDE each require separate evidence. [Launcher reference](../man/mytop-session.1) · [Display backend evidence](../architecture/display-backend.md#evidence-for-a-candidate)

The wiring Workspace workflow builds desktop Workspace packages, and the Carabiner RPM spec declares the Lavender entry. Before scoring Lilac rows, confirm a matching Lilac shell and session entry in the intended mobile package set. Keep those rows pending while that payload is unverified. [Workspace workflow](https://github.com/mytop-project/lavender-workspace/blob/8e959ca1a6f7b05462c6985505b6198271b92fd0/.github/workflows/fedora-lavender-workspace.yml) · [Carabiner package spec](https://github.com/mytop-project/carabiner/blob/b1431b1eb7e3608ed4054ee1a0c70283fb6b6c8f/packaging/mytop-desktop.spec)

## Graphical trial

Record pass, fail, or pending for each row. Attach the observed session name, compositor process and executable, and a screenshot or a short relevant log excerpt where available.

| Check | Pass evidence |
| --- | --- |
| Lavender sign-in | Select **Lavender (Preview)** and reach an interactive desktop. Record the actual compositor and open one visible application window. |
| Lavender sign-out and fallback | Sign out to the greeter, select **Plasma (Wayland)**, and reach an interactive stock desktop. Record the actual compositor again. |
| Lilac sign-in | Select **Lilac (Preview)** and reach an interactive mobile shell. Record the actual compositor and open one visible application window. |
| Lilac sign-out and fallback | Sign out to the greeter, select **Plasma Mobile**, and reach an interactive stock mobile shell. Record the actual compositor again. |

Check the running process for the signed-in session. The [compositor entry point](../../main.c#L5758) and the launcher sources linked in the preview guide describe expected behavior. The package results cover the cited build revisions. Graphical results belong to the exact candidate installed in the VM.

For a failure, record the last visible step and whether the greeter or stock session remains reachable. Keep unpublished trial evidence with the owning review.
