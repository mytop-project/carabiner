# Fedora 45 preview acceptance

Use this worksheet to record an authorized graphical sign-in trial in an isolated Fedora 45 VM. The desktop owner selects the candidate and runs the trial. The [preview guide](lavender-lilac.md) lists the session selector entries.

## Candidate record

- Fedora image and architecture, plus the KDE package version under review.
- Workflow run and job for each artifact, artifact IDs and digests, and exact source revisions from each manifest.
- Package versions present during the trial and the stock session entries available before sign-in.

Use one matching artifact set for the entire trial. The Workspace job at `e6dd08ff92fb795a3310f05cd7b64a770da00194` built review packages for 6.8.3 and 6.8.4. The compositor packaging job at `06e58087eee4ec522a1d9ec74fad8687441059ef` passed for Fedora 44 and 45. Record which version and Fedora artifact the VM actually uses. [Workspace package run](https://github.com/mytop-project/plasma-workspace/actions/runs/47154260936) · [Compositor package run](https://github.com/mytop-project/mytop-compositor/actions/runs/47161767236)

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
