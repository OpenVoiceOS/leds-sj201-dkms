#!/bin/sh
# Usage: install.sh [rev6]
# Run as root from the repository's driver/ directory after `make`.
# The default overlay is for SJ201 rev 10; "rev6" installs the I2C overlay of rev 6 instead.
# Needs the packages dkms, device-tree-compiler and the headers of the running kernel.
set -eu
[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }
cd "$(dirname "$0")"
case ${1:-rev10} in
	rev10) OVERLAY=sj201-leds ;;
	rev6) OVERLAY=sj201-rev6-leds ;;
	*) echo "usage: install.sh [rev6]" >&2; exit 1 ;;
esac
SYSTEMD=../systemd
[ -d "$SYSTEMD" ] || SYSTEMD=systemd
# DKMS rebuilds the module for each kernel that apt installs.
VER=$(sed -n 's/^PACKAGE_VERSION="\(.*\)"$/\1/p' dkms.conf)
dkms status leds-sj201/"$VER" | grep -q . && dkms remove leds-sj201/"$VER" --all
install -d "/usr/src/leds-sj201-$VER"
install -m 644 leds-sj201.c Kbuild dkms.conf "/usr/src/leds-sj201-$VER/"
rm -f "/lib/modules/$(uname -r)/extra/leds-sj201.ko"
dkms install leds-sj201/"$VER"
install -m 644 "$OVERLAY.dtbo" "/boot/firmware/overlays/$OVERLAY.dtbo"
grep -qx "dtoverlay=$OVERLAY" /boot/firmware/config.txt ||
	echo "dtoverlay=$OVERLAY" >> /boot/firmware/config.txt
if [ "$OVERLAY" = sj201-rev6-leds ]; then
	grep -Eqx 'dtparam=i2c_arm=on' /boot/firmware/config.txt ||
		echo 'dtparam=i2c_arm=on' >> /boot/firmware/config.txt
fi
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
