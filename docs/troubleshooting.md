# Troubleshooting
<!-- agent-hint
covers: what to check when the ring stays dark, a write fails, or the ring stops after a kernel upgrade
source: driver/leds-sj201.c:sj201_probe, driver/99-sj201-leds.rules, driver/install.sh
generated: no
verify: grep -q '"%d LEDs ready, PWM clock %lu Hz' driver/leds-sj201.c && grep -q 'ACTION=="bind"' driver/99-sj201-leds.rules
see: index.md
-->

This page lists the checks for a ring that stays dark or does not change. Do the checks in order: each one needs the one before it.

## Example

A good install gives this output. The kernel version changes with each kernel:

```bash
dmesg | grep leds-sj201
ls /sys/bus/platform/drivers/leds-sj201/
/usr/sbin/dkms status leds-sj201
```

```text
leds-sj201 fe20c000.sj201-leds: 12 LEDs ready, PWM clock 2400000 Hz
bind  fe20c000.sj201-leds  module  uevent  unbind
leds-sj201/1.0, 6.18.65+rpt-rpi-v8, aarch64: installed
```

## Steps

1. **The module is built for this kernel.** Run `/usr/sbin/dkms status leds-sj201`. When the running kernel is not in the list, install its headers (`sudo apt install linux-headers-$(uname -r)`) and run `sudo dkms autoinstall`.
2. **The overlay is applied.** `/boot/firmware/config.txt` must have `dtoverlay=sj201-leds`, and `/boot/firmware/overlays/sj201-leds.dtbo` must exist. Without the overlay, the kernel does not load the module, and `/sys/bus/platform/drivers/leds-sj201/` does not exist.
3. **The analog audio is off.** `config.txt` must have `dtparam=audio=off`, because the analog audio drives the PWM hardware.
4. **The driver probed.** `dmesg | grep leds-sj201` shows the line `12 LEDs ready`. A line `cannot set PWM clock` or `PWM clock is … Hz, need 2400000` means that the clock rate is wrong: check that no other overlay changes the PWM clock.
5. **Your user can write.** `ls -l $D/pattern` must show the group `gpio` with write access, and `id` must list `gpio`. When a write gives `Permission denied`, check that `/etc/udev/rules.d/99-sj201-leds.rules` exists, then reload the driver or reboot. The rule for the pattern files runs on the `bind` event, so it does not change files that existed before the rule.
6. **The plugin found the driver.** The log of `ovos-PHAL` or of the HiveMind voice satellite shows `PHAL plugin loaded: ovos-phal-plugin-sj201-leds`. The warning `leds-sj201 driver not loaded` means that the plugin started before the driver, or that step 2 failed.

## Known failures

| Symptom | Cause | Fix |
| :--- | :--- | :--- |
| Ring dark after a kernel upgrade | No headers for the new kernel, so DKMS did not build the module | Install `linux-headers-rpi-v8`, then `sudo dkms autoinstall` |
| `Invalid argument` on a write | A brightness above 255, a value above 100, a bad colour or an unknown pattern name | See the ranges in [Patterns](patterns.md) and the names in `$D/patterns` |
| One LED changes, the pattern stops | A write to an LED file sets `pattern` to `off` | Write the pattern again |
| Ring shows the boot progress during OVOS | A boot stage finished late, while OVOS showed `pulse` | The next state change corrects it |

---
[← How the driver works](driver.md) · [Home](index.md)
