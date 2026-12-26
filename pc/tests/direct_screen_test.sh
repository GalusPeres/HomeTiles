#!/bin/bash
# Builds tests/direct_screen_test.cpp and runs it in a virtual machine with
# Alpine's kernel and its virtual screen (vkms).   tests/direct_screen_test.sh
here="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
export MSYS_NO_PATHCONV=1
mkdir -p "$here/build/test"
docker run --rm -v "$here:/work" hometiles-linux-build sh -c 'cd /work && clang++ -std=c++23 -O2 -g -Iplatform/include tests/direct_screen_test.cpp platform/src/pointer.cpp $(pkg-config --cflags --libs libdrm libinput libudev) -o build/test/direct_screen_test && rm -rf build/test/root && mkdir -p build/test/root && for f in build/test/direct_screen_test $(ldd build/test/direct_screen_test | grep -oE "/[^ ]+" | sort -u); do mkdir -p build/test/root$(dirname /${f#/}); cp -L $f build/test/root/${f#/}; done' || exit 1
docker run --rm -v "$here:/work" hometiles-linux-image bash -c '
set -e; cd /tmp; apk fetch -q linux-lts; mkdir k; tar -xzf linux-lts*.apk -C k 2>/dev/null; v=$(ls k/lib/modules); depmod -b k $v
cp -r /work/build/test/root r; mkdir -p r/bin r/proc r/sys r/dev r/m; cp /bin/busybox.static r/bin/busybox 2>/dev/null || { apk add -q --no-cache busybox-static; cp /bin/busybox.static r/bin/busybox; }
i=0; for m in $(modprobe -d k -S $v --show-depends vkms | awk "/insmod/{print \$2}"); do i=$((i+1)); n=$(printf %02d $i); case $m in *.gz) gunzip -c $m;; *.zst) zstd -dc $m;; *) cat $m;; esac > r/m/$n.ko; done
cat > r/init <<"INIT"
#!/bin/busybox sh
/bin/busybox mount -t proc proc /proc; /bin/busybox mount -t sysfs sys /sys; /bin/busybox mount -t devtmpfs dev /dev
for m in /m/*.ko; do /bin/busybox insmod $m; done; /bin/busybox sleep 1
for size in "1024 600" "800 480" "1280 800"; do echo "== picture $size"; /work/build/test/direct_screen_test $size; done
/bin/busybox poweroff -f
INIT
chmod +x r/init; mkdir -p r/work/build/test; [ -f r/work/build/test/direct_screen_test ] || cp /work/build/test/direct_screen_test r/work/build/test/
(cd r && find . | cpio -o -H newc 2>/dev/null | gzip -1) > i.gz
timeout 120 qemu-system-x86_64 $([ -w /dev/kvm ] && echo -enable-kvm) -m 1G -kernel k/boot/vmlinuz-lts -initrd i.gz -append "console=ttyS0 quiet panic=1" -nographic -no-reboot 2>&1 | tr -d "\r" | grep -vE "^(SeaBIOS|iPXE|Booting|.*Press)"'
