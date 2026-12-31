#!/bin/bash
# prepare-image.sh WORKDIR REPO_FILE [TEST_REPO_DIR]
# Build the openQA test image on a GitHub-hosted runner with KVM: Fedora Cloud Base Generic 45, then in the
# guest (cloud-init, first boot) the whole stock KDE Plasma environment group, onii-lavender-desktop from the
# Onii Rainbow unstable repository and Plasma Login, so KDE and Lavender share one install like on the X13.
# With TEST_REPO_DIR (the Fedora 45 repository of a Fedora Unstable packages run, e.g. a develop test build),
# that repository is served to the guest and preferred over the public one, so a build is tested before it is
# promoted. Leaves WORKDIR/disk.qcow2 and WORKDIR/prep-serial.log. Fails if the guest did not report success.
set -euo pipefail
work=$1
repo_file=$(realpath "$2")
test_repo=${3:+$(realpath "$3")}
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$work"
cd "$work"

base=https://download.fedoraproject.org/pub/fedora/linux/releases/45/Cloud/x86_64/images
listing=$(curl -fsSL --retry 5 "$base/")
image=$(grep -oE 'Fedora-Cloud-Base-Generic-45-[0-9.]+\.x86_64\.qcow2' <<<"$listing" | sort -u | tail -1)
checksum=$(grep -oE 'Fedora-Cloud-45-[0-9.]+-x86_64-CHECKSUM' <<<"$listing" | sort -u | tail -1)
test -n "$image" && test -n "$checksum" || { echo "No Fedora 45 Cloud image found at $base" >&2; exit 1; }
echo "Fedora image: $image"
curl -fsSL --retry 5 -o "$image" "$base/$image"
curl -fsSL --retry 5 -o CHECKSUM "$base/$checksum"
grep -E "^SHA256 \($image\)" CHECKSUM | sed -E 's/^SHA256 \((.*)\) = ([0-9a-f]+)$/\2  \1/' | sha256sum -c -
mv "$image" disk.qcow2
qemu-img resize disk.qcow2 40G

b64() { base64 -w0 "$1"; }
http_pid=
if [ -n "$test_repo" ]; then
  test -f "$test_repo/repodata/repomd.xml" || { echo "No repository metadata in $test_repo" >&2; exit 1; }
  python3 -m http.server 8080 --bind 127.0.0.1 --directory "$test_repo" >/dev/null 2>&1 &
  http_pid=$!
  trap '[ -n "$http_pid" ] && kill "$http_pid" 2>/dev/null' EXIT
  test_repo_def=$(printf '%s\n' '[onii-rainbow-test]' 'name=Onii Rainbow build under test' \
    'baseurl=http://10.0.2.2:8080/' 'enabled=1' 'gpgcheck=0' 'repo_gpgcheck=0' 'priority=1')
  echo "Testing the repository in $test_repo"
fi
repo_enabled=$(sed 's/^enabled=0$/enabled=1/' "$repo_file")
cat > user-data <<YAML
#cloud-config
hostname: rainbow-openqa
users:
  - name: tester
    lock_passwd: false
    plain_text_passwd: openqa
    shell: /bin/bash
chpasswd:
  expire: false
  users:
    - {name: root, password: openqa, type: text}
growpart: {mode: auto, devices: ['/']}
resize_rootfs: true
write_files:
  - path: /etc/yum.repos.d/onii-rainbow-unstable.repo
    encoding: b64
    content: $(printf '%s\n' "$repo_enabled" | base64 -w0)
$( [ -n "$test_repo" ] && printf '  - path: /etc/yum.repos.d/onii-rainbow-test.repo\n    encoding: b64\n    content: %s\n' "$(printf '%s\n' "$test_repo_def" | base64 -w0)" )
  - path: /usr/local/bin/oqa-user-run
    permissions: '0755'
    encoding: b64
    content: $(b64 "$here/guest/oqa-user-run")
  - path: /usr/local/bin/oqa-inventory
    permissions: '0755'
    encoding: b64
    content: $(b64 "$here/guest/oqa-inventory")
  - path: /usr/local/bin/oqa-session-logs
    permissions: '0755'
    encoding: b64
    content: $(b64 "$here/guest/oqa-session-logs")
  - path: /usr/local/bin/oqa-input
    permissions: '0755'
    encoding: b64
    content: $(b64 "$here/guest/oqa-input")
  - path: /usr/local/share/oqa/oqa-slider.qml
    encoding: b64
    content: $(b64 "$here/guest/oqa-slider.qml")
  - path: /usr/local/sbin/oqa-prep
    permissions: '0755'
    encoding: b64
    content: $(b64 "$here/guest/oqa-prep")
  - path: /etc/systemd/system/oqa-prep.service
    encoding: b64
    content: $(printf '%s\n' '[Unit]' 'Description=openQA image preparation' 'After=network-online.target cloud-final.service' 'Wants=network-online.target' '[Service]' 'Type=oneshot' 'ExecStart=/usr/local/sbin/oqa-prep' 'ExecStopPost=/usr/bin/systemctl --no-block poweroff' 'StandardOutput=journal' 'TimeoutStartSec=75min' | base64 -w0)
runcmd:
  - [systemctl, start, --no-block, oqa-prep.service]
YAML
printf 'instance-id: rainbow-openqa\nlocal-hostname: rainbow-openqa\n' > meta-data
cloud-localds seed.iso user-data meta-data

set +e
timeout 80m qemu-system-x86_64 -machine q35,accel=kvm -cpu host -smp "$(nproc)" -m 8192 \
  -drive file=disk.qcow2,if=virtio,format=qcow2 \
  -drive file=seed.iso,if=virtio,format=raw,readonly=on \
  -nic user,model=virtio-net-pci -display none -serial file:prep-serial.log -no-reboot
rc=$?
set -e
echo "qemu exited with $rc"
sed 's/\x1b\[[0-9;]*m//g' prep-serial.log | grep -a -E 'OQA_PREP|OQA_LOG' | head -80 || true
grep -aq 'OQA_PREP: RESULT=ok' prep-serial.log || { echo "Image preparation failed; last serial lines:" >&2; tail -n 80 prep-serial.log >&2; exit 1; }
rm -f seed.iso CHECKSUM
qemu-img info disk.qcow2
