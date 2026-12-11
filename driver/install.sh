#!/bin/sh
# Run as root from the repository's driver/ directory after `make sj201-leds.dtbo`.
# Needs the packages dkms, device-tree-compiler and the headers of the running kernel.
set -eu
[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }
cd "$(dirname "$0")"
SYSTEMD=../systemd
[ -d "$SYSTEMD" ] || SYSTEMD=systemd
# DKMS rebuilds the module for each kernel that apt installs.
VER=$(sed -n 's/^PACKAGE_VERSION="\(.*\)"$/\1/p' dkms.conf)
dkms status leds-sj201/"$VER" | grep -q . && dkms remove leds-sj201/"$VER" --all
install -d "/usr/src/leds-sj201-$VER"
install -m 644 leds-sj201.c Kbuild dkms.conf "/usr/src/leds-sj201-$VER/"
rm -f "/lib/modules/$(uname -r)/extra/leds-sj201.ko"
dkms install leds-sj201/"$VER"
install -m 644 sj201-leds.dtbo /boot/firmware/overlays/sj201-leds.dtbo
grep -qx 'dtoverlay=sj201-leds' /boot/firmware/config.txt ||
	echo 'dtoverlay=sj201-leds' >> /boot/firmware/config.txt
install -m 644 99-sj201-leds.rules /etc/udev/rules.d/99-sj201-leds.rules
udevadm control --reload
install -m 755 "$SYSTEMD/sj201-leds-pattern" /usr/local/sbin/sj201-leds-pattern
install -m 644 "$SYSTEMD/sj201-leds-boot.service" "$SYSTEMD/sj201-leds-shutdown.service" \
	"$SYSTEMD/sj201-leds-stage@.service" /etc/systemd/system/
install -m 644 "$SYSTEMD/sj201-leds.conf" /etc/modprobe.d/sj201-leds.conf
systemctl daemon-reload
systemctl enable sj201-leds-boot.service sj201-leds-shutdown.service
for target in local-fs sysinit basic network-online multi-user; do
	systemctl add-wants "$target.target" "sj201-leds-stage@$target.service"
done
echo "installed; reboot to apply the overlay"
