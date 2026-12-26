#!/bin/bash
# Boots the SD card image in an emulated Raspberry Pi 3 or Zero and shows how far it
# came. The emulator has no graphics chip, so HomeTiles waits for a screen.
#   image/boot-test-rpi.sh image.img.gz [seconds] [zero]
set -e
# The emulated Zero has no ASB block (0x2000a000); the kernel's power driver
# would stop there, so it stays out of this test. So does the USB driver's fast
# interrupt, with which the emulated port hangs.
if [ "$3" = zero ]; then machine="raspi0 -m 512M"; dtb=bcm2708-rpi-zero.dtb; uart=0x20201000; extra="initcall_blacklist=bcm2835_pm_driver_init dwc_otg.fiq_enable=0 dwc_otg.fiq_fsm_enable=0"
else machine="raspi3b -m 1G"; dtb=bcm2710-rpi-3-b.dtb; uart=0x3f201000; fi
gunzip -c "$1" > /tmp/card.img; qemu-img resize -q -f raw /tmp/card.img 2G
dd if=/tmp/card.img of=/tmp/boot.img bs=1M skip=1 count=101 status=none
for f in vmlinuz-rpi initramfs-rpi $dtb cmdline.txt; do mcopy -n -i /tmp/boot.img "::/$f" /tmp/; done
# The Pi's own loader unpacks a compressed kernel, the emulator does not.
gunzip -c /tmp/vmlinuz-rpi > /tmp/kernel 2>/dev/null || cp /tmp/vmlinuz-rpi /tmp/kernel
timeout "${2:-150}" qemu-system-aarch64 -M $machine -kernel /tmp/kernel -initrd /tmp/initramfs-rpi -dtb /tmp/$dtb \
  -append "$(tr -d '\n' < /tmp/cmdline.txt | sed 's/quiet loglevel=3//; s/console=tty3//') loglevel=6 earlycon=pl011,mmio32,$uart keep_bootcon console=ttyS0,115200 console=ttyAMA0,115200 $extra" \
  -drive file=/tmp/card.img,if=sd,format=raw -device usb-net,netdev=n -netdev user,id=n -display none -serial file:/tmp/serial.txt -serial file:/tmp/serial1.txt -monitor none || true
for f in serial serial1; do echo "== $f"; tr -d '\r' < /tmp/$f.txt | tail -45; done
start=$(sfdisk -d /tmp/card.img | sed -n 's/.*img2 : start= *\([0-9]*\).*/\1/p')
dd if=/tmp/card.img of=/tmp/root.img bs=1M skip=$((start / 2048)) status=none
dd if=/tmp/card.img of=/tmp/boot.img bs=1M skip=1 count=$((start / 2048 - 1)) status=none
echo "== report.txt for Windows"; mtype -i /tmp/boot.img ::/report.txt 2>/dev/null | head -60
echo "== HomeTiles' log on the card"; debugfs -R 'cat /var/log/hometiles.log' /tmp/root.img 2>/dev/null | head -20
echo "== system log"; debugfs -R 'cat /var/log/messages' /tmp/root.img 2>/dev/null | grep -iE 'hometiles|fail|error|udhcpc|eth0|chron' | tail -15
