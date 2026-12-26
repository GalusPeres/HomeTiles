#!/bin/bash
# Builds a bootable disk with Alpine and HomeTiles, without mounting anything:
# the file systems are written from folders.
#   docker run ... image/build-image.sh vm|rpi|rpi0 1280x800 [1920x1080 ...]
# Every size built before (tools/build.sh) that is named goes in; the disk
# starts the one that fits the screen (/usr/bin/hometiles-start). 1280x800 is
# the only one in use: HomeTiles' interface is not made for 1920x1080, and the
# Bridge sends no pictures over 1280 pixels (user 2026-12-17).
# vm: a UEFI disk for virtual machines (x86-64, qcow2).
# rpi: an SD card for the 64-bit Raspberry Pis (3, Zero 2 W, 4, 5; img.gz).
# rpi0: the same for the first ones (Zero, Zero W, 1: ARMv6, 32-bit).
set -eo pipefail
cd /work
kind=${1:-vm}; shift || true; sizes=${*:-1280x800}
root=/tmp/root; boot=/tmp/boot; out=build/image
rm -rf $root $boot; mkdir -p $root/etc/apk/keys $boot "$out"

common="alpine-base eudev udev-init-scripts-openrc chrony tzdata ca-certificates-bundle kmod e2fsprogs
  libstdc++ mbedtls libvncserver libjpeg-turbo libdrm libinput-libs eudev-libs"
case $kind in
  vm)
    arch=x86_64; suffix=; name=hometiles-linux-vm
    packages="$common linux-lts linux-firmware-none acpid acpid-openrc qemu-guest-agent qemu-guest-agent-openrc"
    services="acpid qemu-guest-agent chronyd" ;;
  rpi)
    arch=aarch64; suffix=-arm64; name=hometiles-linux-rpi
    packages="$common linux-rpi raspberrypi-bootloader raspberrypi-bootloader-common linux-firmware-brcm wpa_supplicant sfdisk partx dosfstools"
    services="hometiles-wifi chronyd hometiles-report" ;;
  rpi0)
    kind=rpi; arch=armhf; suffix=-armhf; name=hometiles-linux-rpi-zero
    packages="$common linux-rpi raspberrypi-bootloader raspberrypi-bootloader-common linux-firmware-brcm wpa_supplicant sfdisk partx dosfstools"
    services="hometiles-wifi chronyd hometiles-report" ;;
  *) echo "vm, rpi or rpi0"; exit 1 ;;
esac

cp /etc/apk/keys/* $root/etc/apk/keys/
cp /usr/share/apk/keys/$arch/* $root/etc/apk/keys/
cp /etc/apk/repositories $root/etc/apk/repositories
apk --root $root --initdb --arch $arch --no-cache add $packages > /tmp/apk.log 2>&1 || { tail -20 /tmp/apk.log; exit 1; }
cp -r image/rootfs/. $root/
chmod 0755 $root/etc/init.d/hometiles*
# The serial login is for virtual machines; a Pi has no ttyS0 and would try
# again every second.
if [ $kind = rpi ]; then sed -i '/^ttyS0:/d' $root/etc/inittab; fi
chmod 0755 $root/usr/bin/hometiles-start; mkdir -p $root/usr/lib/hometiles
for size in $sizes; do
  install -m 0755 "build/$size$suffix/hometiles" "$root/usr/lib/hometiles/$size"
  llvm-strip "$root/usr/lib/hometiles/$size"
done
# Made with: node ../tools/generate-icon-files.mjs --files-only --out build/icons
mkdir -p $root/usr/share/hometiles; cp build/icons/hometiles-icons-*.bin $root/usr/share/hometiles/
echo hometiles > $root/etc/hostname
printf 'LABEL=HTROOT / ext4 rw,relatime 0 1\ntmpfs /tmp tmpfs nosuid,nodev 0 0\n' > $root/etc/fstab
[ $kind = rpi ] && echo 'LABEL=HTBOOT /boot vfat ro,umask=077 0 0' >> $root/etc/fstab
chroot $root /bin/sh -c "
  addgroup -S hometiles; adduser -S -D -H -h /var/lib/hometiles -s /sbin/nologin -G hometiles hometiles
  addgroup hometiles video; addgroup hometiles input
  passwd -d root >/dev/null
  for s in devfs dmesg udev udev-trigger udev-settle; do rc-update add \$s sysinit; done
  for s in modules sysctl hostname bootmisc syslog hwclock hometiles networking; do rc-update add \$s boot; done
  for s in $services; do rc-update add \$s default; done
  for s in mount-ro killprocs savecache; do rc-update add \$s shutdown; done" > /tmp/rc.log 2>&1 || { cat /tmp/rc.log; exit 1; }
# A Pi has no clock of its own: the last known time until chrony has the real one.
if [ $kind = rpi ]; then chroot $root /bin/sh -c 'rc-update del hwclock boot; rc-update add swclock boot' > /dev/null 2>&1; fi
# The picture partition on the rest of the card, before HomeTiles starts.
if [ $kind = rpi ]; then chroot $root rc-update add hometiles-sd boot > /dev/null 2>&1; fi
mkdir -p $root/var/lib/hometiles
missing=$(chroot $root /usr/bin/ldd /usr/lib/hometiles/${sizes%% *} 2>&1 | grep -E 'not found|Error loading|Error relocating' || true)
[ -z "$missing" ] || { echo "$missing"; exit 1; }

version=$(ls $root/lib/modules)
modules="root=LABEL=HTROOT rootfstype=ext4"
quiet="quiet loglevel=3 vt.global_cursor_default=0"
if [ $kind = vm ]; then
  # One EFI file with kernel, first stage and command line: nothing to configure.
  echo 'features="base ext4 virtio scsi ata nvme usb kms"' > /tmp/mkinitfs.conf
  mkinitfs -c /tmp/mkinitfs.conf -b $root -o /tmp/initramfs "$version"
  echo "$modules modules=ext4,virtio_blk,virtio_scsi,virtio_pci,ahci,sd_mod $quiet console=ttyS0,115200 console=tty0" > /tmp/cmdline
  mkdir -p $boot/EFI/BOOT
  efi-mkuki -c /tmp/cmdline -o $boot/EFI/BOOT/BOOTX64.EFI $root/boot/vmlinuz-lts /tmp/initramfs
else
  echo 'features="base ext4 mmc usb"' > /tmp/mkinitfs.conf
  mkinitfs -c /tmp/mkinitfs.conf -b $root -o $root/boot/initramfs-rpi "$version"
  # boot/boot is a link to boot itself.
  rm -f $root/boot/System.map* $root/boot/config-* $root/boot/boot
  cp -rL $root/boot/. $boot/
  cp image/rpi/config.txt image/rpi/wifi.txt $boot/; mkdir -p $boot/update
  [ $arch = aarch64 ] || sed -i 's/^# Raspberry Pi 3.*/# Raspberry Pi Zero, Zero W and 1 (32-bit)./; /^arm_64bit/d' $boot/config.txt
  echo "$modules modules=ext4,mmc_block,sd_mod,usb-storage rootwait $quiet console=tty3" > $boot/cmdline.txt
fi
rm -rf $root/boot/* $root/var/cache/apk/*

boot_mb=$(( $(du -sm $boot | cut -f1) + 64 )); root_mb=$(( $(du -sm $root | cut -f1) + 256 ))
truncate -s ${boot_mb}M /tmp/boot.img; mkfs.vfat -F 32 -n HTBOOT /tmp/boot.img > /dev/null
mcopy -s -i /tmp/boot.img $boot/* ::/
truncate -s ${root_mb}M /tmp/root.img
mke2fs -q -t ext4 -L HTROOT -d $root /tmp/root.img
truncate -s $((boot_mb + root_mb + 4))M /tmp/disk.img
if [ $kind = vm ]; then label=gpt; boot_type=U; root_type=L; else label=dos; boot_type=c; root_type=83; fi
{ echo "label: $label"
  echo "start=2048, size=${boot_mb}M, type=$boot_type$([ $kind = rpi ] && echo ', bootable')"
  echo "start=$((2048 + boot_mb * 2048)), size=${root_mb}M, type=$root_type"; } | sfdisk -q /tmp/disk.img
dd if=/tmp/boot.img of=/tmp/disk.img bs=1M seek=1 conv=notrunc,sparse status=none
dd if=/tmp/root.img of=/tmp/disk.img bs=1M seek=$((1 + boot_mb)) conv=notrunc,sparse status=none
# Moved into place: a card being written from the old file stays whole.
if [ $kind = vm ]; then file="$out/$name.qcow2"; qemu-img convert -c -O qcow2 /tmp/disk.img "$file.new"
else file="$out/$name.img.gz"; gzip -6 -c /tmp/disk.img > "$file.new"; fi
mv -f "$file.new" "$file"
echo "kernel $version, system $(du -sm $root | cut -f1) MB, boot partition $(du -sm $boot | cut -f1) MB"
ls -la "$file"; sha256sum "$file"
