# Install
<!-- agent-hint
covers: how to build and install the modules, the overlays, the udev rule and the systemd units on a Mark II (SJ201 rev 10 and rev 6)
source: driver/install.sh, driver/dkms.conf, driver/Makefile, driver/sj201-leds-overlay.dts, driver/sj201-rev10-overlay.dts, driver/sj201-rev6-overlay.dts, driver/99-sj201-leds.rules
generated: no
verify: grep -q 'rev10) OVERLAYS="sj201-leds sj201-rev10"' driver/install.sh && grep -q 'rev6) OVERLAYS=sj201-rev6' driver/install.sh && grep -q 'dkms install' driver/install.sh && grep -q '^PACKAGE_VERSION="1.0"' driver/dkms.conf
see: patterns.md
-->

This page installs the kernel modules, the device tree overlays, the udev rule and the systemd units on a Mycroft Mark II. The package drives the whole SJ201 board: the LED ring, the XVF3510 microphone processor, the TAS5806 amplifier and the buttons.

## Example

```bash
sudo apt install dkms device-tree-compiler linux-headers-rpi-v8 linux-headers-$(uname -r)
cd driver && make
sudo ./install.sh rev10 /path/to/app_xvf3510_int_spi_boot_v4_2_0.bin
sudo reboot
```

The package does not contain the XMOS image `app_xvf3510_int_spi_boot_v4_2_0.bin`. Give its path as the second argument, or copy it to `/lib/firmware/sj201/` first. Without the image, the script stops with `missing /lib/firmware/sj201/app_xvf3510_int_spi_boot_v4_2_0.bin`.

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

`aplay -l` shows the card `sj201`.

## Steps

1. Install DKMS, the device tree compiler, the headers of the running kernel, and `linux-headers-rpi-v8`. The last package installs the headers of each later kernel, so DKMS can build the module for it.
2. Run `make` in `driver/`. It builds the overlays. DKMS builds the modules.
3. Run `sudo ./install.sh rev10 <path of the XMOS image>` in `driver/`. The script does these steps:
   - It copies the image to `/lib/firmware/sj201/`.
   - It copies the module source to `/usr/src/leds-sj201-1.0/` and runs `dkms install leds-sj201/1.0`. DKMS builds the modules `leds-sj201` and `snd-soc-sj201` and installs them to `/lib/modules/$(uname -r)/updates/dkms/`. When the script runs again, it removes the registered version first.
   - It copies `sj201-leds.dtbo` and `sj201-rev10.dtbo` to `/boot/firmware/overlays/`. It adds `dtoverlay=sj201-leds`, `dtoverlay=sj201-rev10`, `dtparam=i2c_arm=on` and `dtparam=spi=on` to `/boot/firmware/config.txt`. The `sj201-rev10` overlay boots the XVF3510, adds the sound card `sj201` with the TAS5806 and adds the buttons. The fan stays on the `pwm-fan` overlay of the image.
   - It installs the udev rule `99-sj201-leds.rules`, which gives the group `gpio` write access to the LED files and the pattern files.
   - It installs the unit template `sj201-stage@.service` and adds one instance to each boot target ([Boot and shutdown](boot.md)). It installs and enables `sj201-stage-ready.service`, and removes the `ready` instance of earlier versions. It removes the units and the helper of older versions of the package.
4. Make sure that `/boot/firmware/config.txt` has `dtparam=audio=off`. The analog audio of the Raspberry Pi drives the PWM hardware. The Mark II plays audio through the SJ201, so it does not need the analog audio.
5. Add the user that runs OVOS to the group `gpio`: `sudo usermod -aG gpio $USER`.
6. Reboot.
7. Install the PHAL plugin in the venv of OVOS or of the HiveMind voice satellite ([PHAL plugin](plugin.md)).

## Other drivers for the board

Remove other drivers for the SJ201 before you install this package. Do not load the overlays of VocalFusionDriver (`sj201`, `sj201-buttons-overlay`), and do not run a userspace init service for the board (for example `sj201.service` of an OVOS image). Two drivers that boot the XVF3510 or add a second sound card for the board make the audio fail.

`install.sh` only adds lines to `/boot/firmware/config.txt`. Before you install for the other board revision, remove the `dtoverlay=sj201-leds`, `dtoverlay=sj201-rev10` or `dtoverlay=sj201-rev6` lines of the earlier install.

## SJ201 rev 6 (Mark II devkit)

The default install is for SJ201 rev 10. The Mark II devkit has SJ201 rev 6. On rev 6, a controller on I2C drives the LEDs and the fan, and one overlay describes the whole board. Give `rev6` and the path of the XMOS image:

```bash
cd driver && make
sudo ./install.sh rev6 /path/to/app_xvf3510_int_spi_boot_v4_2_0.bin
sudo reboot
```

The script does these steps:

- It copies the image to `/lib/firmware/sj201/`.
- It installs the modules `leds-sj201` and `snd-soc-sj201` with DKMS.
- It installs `sj201-rev6.dtbo` and adds `dtoverlay=sj201-rev6`, `dtparam=i2c_arm=on` and `dtparam=spi=on` to `/boot/firmware/config.txt`.

After the reboot, the pattern files are in `/sys/bus/i2c/drivers/leds-sj201-rev6/1-0004/` ([SJ201 rev 6 board](rev6-board.md)).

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
| `driver/leds-sj201.c`, `driver/snd-soc-sj201.c`, `driver/Kbuild`, `driver/dkms.conf` | `/usr/src/leds-sj201-1.0/` |
| the modules that DKMS builds | `/lib/modules/<kernel>/updates/dkms/leds-sj201.ko.xz`, `snd-soc-sj201.ko.xz` |
| the XMOS image (not in the package) | `/lib/firmware/sj201/app_xvf3510_int_spi_boot_v4_2_0.bin` |
| `driver/sj201-leds.dtbo` (rev 10) | `/boot/firmware/overlays/sj201-leds.dtbo` |
| `driver/sj201-rev10.dtbo` (rev 10) | `/boot/firmware/overlays/sj201-rev10.dtbo` |
| `driver/sj201-rev6.dtbo` (rev 6) | `/boot/firmware/overlays/sj201-rev6.dtbo` |
| `driver/99-sj201-leds.rules` | `/etc/udev/rules.d/99-sj201-leds.rules` |
| `systemd/sj201-stage@.service`, `systemd/sj201-stage-ready.service` | `/etc/systemd/system/` |

---
[Home](index.md) · [Patterns →](patterns.md)
