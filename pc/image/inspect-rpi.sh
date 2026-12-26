#!/bin/bash
# What a Raspberry Pi 3 sees of a USB mouse: boots the card in the emulator
# with a small script added that writes down devices, drivers and rights.
#   image/inspect-rpi.sh image.img.gz [seconds]
set -e
gunzip -c "$1" > /tmp/card.img; qemu-img resize -q -f raw /tmp/card.img 4G
dd if=/tmp/card.img of=/tmp/boot.img bs=1M skip=1 count=101 status=none
for f in vmlinuz-rpi initramfs-rpi bcm2710-rpi-3-b.dtb cmdline.txt; do mcopy -n -i /tmp/boot.img "::/$f" /tmp/; done
gunzip -c /tmp/vmlinuz-rpi > /tmp/kernel 2>/dev/null || cp /tmp/vmlinuz-rpi /tmp/kernel
start=$(sfdisk -d /tmp/card.img | sed -n 's/.*img2 : start= *\([0-9]*\).*/\1/p')
dd if=/tmp/card.img of=/tmp/root.img bs=1M skip=$((start / 2048)) count=1536 status=none
cat > /tmp/zz-look <<'X'
#!/sbin/openrc-run
start() {
	( sleep 20
	  { echo "== /dev/input"; ls -l /dev/input /dev/dri 2>&1
	    echo "== modules"; lsmod | grep -iE 'hid|evdev|mouse|input|usb' 
	    echo "== usb"; for d in /sys/bus/usb/devices/*/product; do echo "$d $(cat $d)"; done
	    echo "== input devices"; cat /proc/bus/input/devices
	    echo "== udev"; for e in /dev/input/event*; do echo "$e"; udevadm info --query=property --name=$e | grep -iE 'ID_INPUT|SEAT|DEVNAME'; done
	    echo "== user"; id hometiles; ps | grep -E 'udevd|hometiles' | grep -v grep
	    echo "== kernel"; dmesg | grep -iE 'input|hid|usb [0-9]' | tail -20; } > /var/log/look.txt 2>&1; sync ) &
	return 0
}
X
chmod 755 /tmp/zz-look
printf 'cd /etc/init.d\nwrite /tmp/zz-look zz-look\nset_inode_field zz-look mode 0100755\ncd /etc/runlevels/default\nsymlink zz-look /etc/init.d/zz-look\n' | debugfs -w -f /dev/stdin /tmp/root.img > /dev/null 2>&1
dd if=/tmp/root.img of=/tmp/card.img bs=1M seek=$((start / 2048)) conv=notrunc status=none
timeout "${2:-150}" qemu-system-aarch64 -M raspi3b -m 1G -kernel /tmp/kernel -initrd /tmp/initramfs-rpi -dtb /tmp/bcm2710-rpi-3-b.dtb \
  -append "$(tr -d '\n' < /tmp/cmdline.txt) console=ttyAMA0,115200" -drive file=/tmp/card.img,if=sd,format=raw \
  -device usb-mouse -display none -serial null -monitor none 2>/dev/null || true
dd if=/tmp/card.img of=/tmp/root.img bs=1M skip=$((start / 2048)) count=1536 status=none
debugfs -R 'cat /var/log/look.txt' /tmp/root.img 2>/dev/null
