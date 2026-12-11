# Install
<!-- agent-hint
covers: how to build and install the driver, the overlay, the udev rule and the systemd units on a Mark II
source: driver/install.sh, driver/Makefile, driver/sj201-leds-overlay.dts, driver/99-sj201-leds.rules
generated: no
verify: grep -q 'dtoverlay=sj201-leds' driver/install.sh && grep -q 'add-wants' driver/install.sh
see: patterns.md
-->

This page installs the kernel driver, the device tree overlay, the udev rule and the systemd units on a Mycroft Mark II.

## Example

```bash
sudo apt install linux-headers-$(uname -r) device-tree-compiler
cd driver && make
sudo ./install.sh
sudo reboot
```

After the reboot, the kernel log shows the driver:

```text
leds-sj201 fe20c000.sj201-leds: 12 LEDs ready, PWM clock 2400000 Hz
```

## Steps

1. Install the kernel headers for the running kernel and the device tree compiler.
2. Run `make` in `driver/`. It builds `leds-sj201.ko` and `sj201-leds.dtbo`.
3. Run `sudo ./install.sh` in `driver/`. The script does these steps:
   - It copies the module to `/lib/modules/$(uname -r)/extra/` and runs `depmod`.
   - It copies the overlay to `/boot/firmware/overlays/` and adds `dtoverlay=sj201-leds` to `/boot/firmware/config.txt`.
   - It installs the udev rule `99-sj201-leds.rules`, which gives the group `gpio` write access to the LED files and the pattern files.
   - It installs the helper `/usr/local/sbin/sj201-leds-pattern`, the module options `/etc/modprobe.d/sj201-leds.conf` and the systemd units, and enables them ([Boot and shutdown](boot.md)).
4. Make sure that `/boot/firmware/config.txt` has `dtparam=audio=off`. The analog audio of the Raspberry Pi uses the same PWM block as the ring. The Mark II plays audio through the SJ201, so it does not need the analog audio.
5. Add the user that runs OVOS to the group `gpio`: `sudo usermod -aG gpio $USER`.
6. Reboot.
7. Install the PHAL plugin in the venv of OVOS or of the HiveMind voice satellite ([PHAL plugin](plugin.md)).

## After a kernel upgrade

The module is built for one kernel. After a kernel upgrade, the ring stays dark until you run steps 1 to 3 again for the new kernel.

## Reference

| File | Installed to |
| :--- | :--- |
| `driver/leds-sj201.ko` | `/lib/modules/<kernel>/extra/leds-sj201.ko` |
| `driver/sj201-leds.dtbo` | `/boot/firmware/overlays/sj201-leds.dtbo` |
| `driver/99-sj201-leds.rules` | `/etc/udev/rules.d/99-sj201-leds.rules` |
| `systemd/sj201-leds-pattern` | `/usr/local/sbin/sj201-leds-pattern` |
| `systemd/sj201-leds.conf` | `/etc/modprobe.d/sj201-leds.conf` |
| `systemd/*.service` | `/etc/systemd/system/` |

---
[Home](index.md) · [Patterns →](patterns.md)
