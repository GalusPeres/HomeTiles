#!/bin/bash
# Boots a copy of the VM image like boot-test.py and prints HomeTiles' log.
#   image/vm-log.sh image.qcow2 [monitor|qxl|virtio]
set -e
cp "$1" /tmp/copy.qcow2
sed 's/"-snapshot", //' image/boot-test.py > /tmp/boot-test.py
python3 /tmp/boot-test.py /tmp/copy.qcow2 /tmp/out "${2:-monitor}" 240 || true
# A third argument keeps the pictures and the whole log there.
if [ -n "$3" ]; then mkdir -p "$3"; cp /tmp/out/*.png "$3"/; fi
qemu-img convert -O raw /tmp/copy.qcow2 /tmp/copy.img
start=$(sfdisk -d /tmp/copy.img | sed -n 's/.*img2 : start= *\([0-9]*\).*/\1/p')
dd if=/tmp/copy.img of=/tmp/root.img bs=1M skip=$((start / 2048)) status=none
if [ -n "$3" ]; then debugfs -R 'cat /var/log/hometiles.log' /tmp/root.img > "$3"/hometiles.log 2>/dev/null; fi
echo "== HomeTiles"; debugfs -R 'cat /var/log/hometiles.log' /tmp/root.img 2>/dev/null | grep -E '^\[Linux\]|SETUP COMPLETE|ETH\]|WebAdmin\]'
echo "== system"; debugfs -R 'cat /var/log/messages' /tmp/root.img 2>/dev/null | grep -iE 'input|hid|udev' | tail -15
