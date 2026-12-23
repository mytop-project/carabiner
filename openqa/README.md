# openQA: Lavender against KDE Plasma

Real-login tests of the Lavender desktop, compared with stock KDE Plasma on the same Fedora 45 install, run by
`.github/workflows/openqa.yml` on GitHub-hosted runners with KVM. Design and results: tracker issues #1006 and #1003.

- `prepare-image.sh`: Fedora Cloud 45 image, then (first boot, cloud-init) the KDE Plasma environment group,
  `onii-lavender-desktop` from the unstable repository and Plasma Login, in one image.
- `run-desktop.sh`: runs os-autoinst's `isotovideo` (openQA's test engine) in its upstream container for
  `DESKTOP=kde` or `DESKTOP=lavender`. Commands go over the guest's virtio console, so nothing is typed into the
  desktop being tested; screenshots come from the VM's screen.
- `distri/`: the test modules. `guest/`: helper scripts installed into the image.
- `summarize.py`: the report (checks side by side, every Settings module side by side, inventory diff).

Builds nothing and changes no package. Report-only: the job fails only if the KDE baseline cannot log in.
