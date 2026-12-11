# Install
<!-- agent-hint
covers: how to build and install the driver, the overlay, the udev rule and the systemd units on a Mark II
source: driver/install.sh, driver/dkms.conf, driver/Makefile, driver/sj201-leds-overlay.dts, driver/99-sj201-leds.rules
generated: no
verify: grep -q 'dtoverlay=sj201-leds' driver/install.sh && grep -q 'dkms install' driver/install.sh && grep -q '^PACKAGE_VERSION="1.0"' driver/dkms.conf
see: patterns.md
-->

This page installs the kernel driver, the device tree overlay, the udev rule and the systemd units on a Mycroft Mark II.

## Example

```bash
sudo apt install dkms device-tree-compiler linux-headers-rpi-v8 linux-headers-$(uname -r)
cd driver && make sj201-leds.dtbo
sudo ./install.sh
sudo reboot
```

`install.sh` ends with the DKMS build. The kernel version in this example output changes with each kernel:

```text
Building module(s)..... done.
Installing /lib/modules/6.18.65+rpt-rpi-v8/updates/dkms/leds-sj201.ko.xz
Running depmod.... done.
installed; reboot to apply the overlay
```

After the reboot, the kernel log shows the driver:

```text
leds-sj201 fe20c000.sj201-leds: 12 LEDs ready, PWM clock 2400000 Hz
```

## Steps

1. Install DKMS, the device tree compiler, the headers of the running kernel, and `linux-headers-rpi-v8`. The last package installs the headers of each later kernel, so DKMS can build the module for it.
2. Run `make sj201-leds.dtbo` in `driver/`. It builds the overlay. DKMS builds the module.
3. Run `sudo ./install.sh` in `driver/`. The script does these steps:
   - It copies the module source to `/usr/src/leds-sj201-1.0/` and runs `dkms install leds-sj201/1.0`. DKMS builds the module and installs it to `/lib/modules/$(uname -r)/updates/dkms/`. When the script runs again, it removes the registered version first.
   - It copies the overlay to `/boot/firmware/overlays/` and adds `dtoverlay=sj201-leds` to `/boot/firmware/config.txt`.
   - It installs the udev rule `99-sj201-leds.rules`, which gives the group `gpio` write access to the LED files and the pattern files.
   - It installs the helper `/usr/local/sbin/sj201-leds-pattern`, the module options `/etc/modprobe.d/sj201-leds.conf` and the systemd units, and enables them ([Boot and shutdown](boot.md)).
4. Make sure that `/boot/firmware/config.txt` has `dtparam=audio=off`. The analog audio of the Raspberry Pi drives the PWM hardware. The Mark II plays audio through the SJ201, so it does not need the analog audio.
5. Add the user that runs OVOS to the group `gpio`: `sudo usermod -aG gpio $USER`.
6. Reboot.
7. Install the PHAL plugin in the venv of OVOS or of the HiveMind voice satellite ([PHAL plugin](plugin.md)).

## SJ201 rev 6 (Mark II devkit)

This section is untested on hardware.

The default install is for SJ201 rev 10. The Mark II devkit has SJ201 rev 6. On rev 6, a controller on I2C bus 1 at address `0x04` drives the 12 LEDs, so the board needs the I2C overlay and not the PWM overlay. Run the install with the argument `rev6`:

```bash
cd driver && make
sudo ./install.sh rev6
sudo reboot
```

The script installs `sj201-rev6-leds.dtbo`, adds `dtoverlay=sj201-rev6-leds` and `dtparam=i2c_arm=on` to `/boot/firmware/config.txt`, and does not install `sj201-leds.dtbo`. It does not change `dtparam=audio`. After the reboot, the pattern files are in `/sys/bus/i2c/drivers/leds-sj201-rev6/1-0004/`. The helper `sj201-leds-pattern` and the PHAL plugin find them there.

## After a kernel upgrade

A module works only with the kernel that it was built for. DKMS builds the module again for each kernel that `apt` installs, so the ring works after a kernel upgrade with no manual step. To check:

```bash
/usr/sbin/dkms status leds-sj201
```

```text
leds-sj201/1.0, 6.18.65+rpt-rpi-v8, aarch64: installed
```

## Reference

| File | Installed to |
| :--- | :--- |
| `driver/leds-sj201.c`, `driver/Kbuild`, `driver/dkms.conf` | `/usr/src/leds-sj201-1.0/` |
| the module that DKMS builds | `/lib/modules/<kernel>/updates/dkms/leds-sj201.ko.xz` |
| `driver/sj201-leds.dtbo` | `/boot/firmware/overlays/sj201-leds.dtbo` |
| `driver/99-sj201-leds.rules` | `/etc/udev/rules.d/99-sj201-leds.rules` |
| `systemd/sj201-leds-pattern` | `/usr/local/sbin/sj201-leds-pattern` |
| `systemd/sj201-leds.conf` | `/etc/modprobe.d/sj201-leds.conf` |
| `systemd/*.service` | `/etc/systemd/system/` |

---
[Home](index.md) · [Patterns →](patterns.md)
