#!/bin/sh
# Run as root from the repository's driver/ directory after `make`.
set -eu
[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }
cd "$(dirname "$0")"
SYSTEMD=../systemd
[ -d "$SYSTEMD" ] || SYSTEMD=systemd
KVER=$(uname -r)
install -D -m 644 leds-sj201.ko "/lib/modules/$KVER/extra/leds-sj201.ko"
depmod "$KVER"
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
