# SJ201 rev 6 board
<!-- agent-hint
covers: the kernel drivers and the overlay for the whole SJ201 rev 6 board: XVF3510 boot, TAS5806, mixer, fan and buttons
source: driver/snd-soc-sj201.c, driver/leds-sj201.c, driver/sj201-rev6-overlay.dts
generated: no
verify: grep -q '"Master Playback Volume"' driver/snd-soc-sj201.c && grep -q 'fan_levels\[\] = { 0, 80, 130, 190, 255 }' driver/leds-sj201.c && grep -q 'temperature = <50000>' driver/sj201-rev6-overlay.dts
see: install.md
-->

On the Mark II devkit (SJ201 rev 6), the kernel does all the hardware setup of the board. The overlay `sj201-rev6.dtbo` describes the board, and two modules drive it. No userspace script or service is necessary.

## Example

After the install and a reboot ([Install](install.md#sj201-rev-6-mark-ii-devkit)):

```bash
journalctl -k -b | grep -E 'sj201|xvf3510'
amixer -c sj201 scontrols
speaker-test -D plughw:sj201 -c 2 -t sine -f 440 -l 1
```

```text
sj201-xvf3510 spi0.0: booted sj201/app_xvf3510_int_spi_boot_v4_2_0.bin (196608 bytes)
leds-sj201-rev6 1-0004: 12 LEDs ready on I2C address 0x04
Simple mixer control 'Master',0
```

## Boot order

1. The SPI driver `sj201-xvf3510` (module `snd-soc-sj201`) sets the master clock GPCLK0 (GPIO4) to 24.576 MHz and sets the power pin GPIO16 high.
2. It holds BOOT_SEL (GPIO26) high and pulses the reset (GPIO27, active low), so the XVF3510 boots as an SPI slave.
3. It reads the image with `request_firmware()` from `/lib/firmware/sj201/` and sends it on SPI0 CE0 at 5 MHz in blocks of 4096 bytes. It reverses the bits of each byte, because the chip reads LSB first. Then it sets BOOT_SEL back to an input.
4. It registers the I2S DAI of the XVF3510. The sound card `sj201` binds only after this step.
5. The I2C driver `sj201-tas5806` (address `0x2f`) and the LED driver `leds-sj201-rev6` (address `0x04`) wait until the XVF3510 driver is bound. Then the amplifier goes to the play state and the ring starts the boot pattern.

The firmware name comes from the overlay property `firmware-name`. When the file is missing, the probe fails and the kernel log names the file.

## Mixer

The card has one control, `Master Playback Volume`. It sets the digital volume of the TAS5806 from -103 dB (mute) to 0 dB in steps of 0.5 dB. The driver sets -26 dB at boot.

The card has no capture control. The XVF3510 has no capture gain register; its gain is a parameter of its control protocol on I2C address `0x2c`.

## Fan

The LED controller at `0x04` also drives the case fan. The driver registers the fan as the thermal cooling device `sj201-fan` with 5 states. The overlay connects it to `cpu-thermal`, so the kernel sets the fan speed from the CPU temperature.

| CPU temperature | State | Fan PWM value |
| :--- | :--- | :--- |
| below 50 °C | 0 | 0 |
| 50 °C | 1 | 80 |
| 60 °C | 2 | 130 |
| 70 °C | 3 | 190 |
| 78 °C | 4 | 255 |

Each trip has a hysteresis of 3 °C. To change a trip temperature, use the overlay parameters `fan_temp0` to `fan_temp3` in millidegrees, for example `dtoverlay=sj201-rev6,fan_temp0=45000`. To read the fan state:

```bash
grep -l sj201-fan /sys/class/thermal/cooling_device*/type | xargs -n1 dirname | xargs -I{} cat {}/cur_state
```

## Buttons

The overlay adds the buttons as `gpio-keys`:

| GPIO | Key |
| :--- | :--- |
| 22 | `KEY_VOLUMEUP` |
| 23 | `KEY_VOLUMEDOWN` |
| 24 | `KEY_VOICECOMMAND` |
| 25 | `KEY_MICMUTE` (switch) |

---
[← Boot and shutdown](boot.md) · [Home](index.md) · [PHAL plugin →](plugin.md)
