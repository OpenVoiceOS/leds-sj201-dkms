#!/bin/sh
# Usage: install.sh [rev10|rev6 [XVF3510_FIRMWARE]]
# Run as root from the repository's driver/ directory after `make`.
# rev10 (default, retail Mark II): overlays sj201-leds (LED ring on PWM) and
# sj201-rev10 (XVF3510 boot, TAS5806, buttons); the fan stays on pwm-fan.
# rev6 (Mark II devkit): overlay sj201-rev6, the whole board with LEDs and fan.
# Both need the XMOS image app_xvf3510_int_spi_boot_v4_2_0.bin: give its path,
# or put it in /lib/firmware/sj201/ first.
# Needs the packages dkms, device-tree-compiler and the headers of the running kernel.
set -eu
[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }
cd "$(dirname "$0")"
CFG=/boot/firmware/config.txt
FW=/lib/firmware/sj201/app_xvf3510_int_spi_boot_v4_2_0.bin
case ${1:-rev10} in
	rev10) OVERLAYS="sj201-leds sj201-rev10" ;;
	rev6) OVERLAYS=sj201-rev6 ;;
	*) echo "usage: install.sh [rev10|rev6 [XVF3510_FIRMWARE]]" >&2; exit 1 ;;
esac
SYSTEMD=../systemd
[ -d "$SYSTEMD" ] || SYSTEMD=systemd
[ -z "${2:-}" ] || install -D -m 644 "$2" "$FW"
[ -f "$FW" ] || { echo "missing $FW" >&2; exit 1; }
# DKMS rebuilds the modules for each kernel that apt installs.
VER=$(sed -n 's/^PACKAGE_VERSION="\(.*\)"$/\1/p' dkms.conf)
dkms status leds-sj201/"$VER" | grep -q . && dkms remove leds-sj201/"$VER" --all
rm -rf "/usr/src/leds-sj201-$VER"
install -d "/usr/src/leds-sj201-$VER"
install -m 644 leds-sj201.c snd-soc-sj201.c Kbuild dkms.conf "/usr/src/leds-sj201-$VER/"
rm -f "/lib/modules/$(uname -r)/extra/leds-sj201.ko" "/lib/modules/$(uname -r)/extra/snd-soc-sj201.ko"
dkms install leds-sj201/"$VER"
for o in $OVERLAYS; do
	install -m 644 "$o.dtbo" "/boot/firmware/overlays/$o.dtbo"
	grep -qx "dtoverlay=$o" "$CFG" || echo "dtoverlay=$o" >> "$CFG"
done
for l in dtparam=i2c_arm=on dtparam=spi=on; do
	grep -qx "$l" "$CFG" || echo "$l" >> "$CFG"
done
install -m 644 99-sj201-leds.rules /etc/udev/rules.d/99-sj201-leds.rules
udevadm control --reload
# Units of older versions of this package.
for u in sj201-leds-boot.service sj201-leds-shutdown.service; do
	systemctl disable "$u" 2>/dev/null || true
	rm -f "/etc/systemd/system/$u"
done
for target in local-fs sysinit basic network-online multi-user; do
	rm -f "/etc/systemd/system/$target.target.wants/sj201-leds-stage@$target.service"
done
rm -f /etc/systemd/system/sj201-leds-stage@.service /usr/local/sbin/sj201-leds-pattern /etc/modprobe.d/sj201-leds.conf
install -m 644 "$SYSTEMD/sj201-stage@.service" /etc/systemd/system/
install -m 644 "$SYSTEMD/sj201-stage-ready.service" /etc/systemd/system/
# Units of earlier versions of this package: the ready instance of the template.
rm -rf /etc/systemd/system/sj201-stage@ready.service.d
rm -f /etc/systemd/system/multi-user.target.wants/sj201-stage@ready.service
systemctl daemon-reload
for target in local-fs sysinit basic network-online multi-user; do
	systemctl add-wants "$target.target" "sj201-stage@$target.service"
done
systemctl enable sj201-stage-ready.service
echo "installed; reboot to apply the overlay"
