#!/bin/bash
# run-desktop.sh DESKTOP IMAGE_DIR OUT_DIR [VAR=VALUE...]
# Run the openQA tests (os-autoinst's isotovideo, the engine openQA runs on its workers) for one desktop
# against IMAGE_DIR/disk.qcow2. The image is not changed: the backend boots a copy-on-write overlay.
set -uo pipefail
desktop=$1
images=$(cd "$2" && pwd)
out=$3
shift 3
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
out=$(cd "$out" && pwd)
image=${ISOTOVIDEO_IMAGE:-registry.opensuse.org/devel/openqa/containers/isotovideo:qemu-kvm}
docker run --rm --device /dev/kvm -v "$here/distri:/tests:ro" -v "$images:/images:ro" -v "$out:/work" -w /work \
  "$image" --exit-status-from-test-results \
  casedir=/tests productdir=/tests needles_dir=/tests/needles distri=rainbow \
  DESKTOP="$desktop" BACKEND=qemu HDD_1=/images/disk.qcow2 QEMUCPUS="$(nproc)" QEMURAM=8192 QEMUVGA=virtio \
  VIRTIO_CONSOLE=1 NOVIDEO=1 PASSWORD=openqa "$@"
rc=$?
echo "isotovideo for $desktop exited with $rc"
exit $rc
