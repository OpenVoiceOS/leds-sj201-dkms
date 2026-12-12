# AGENTS.md

leds-sj201-dkms drives the 12-LED WS2812 ring of the SJ201 board (Mycroft Mark II, Raspberry Pi 4). It has a kernel driver built with DKMS, systemd units for the boot and shutdown patterns, and a PHAL plugin for the OVOS states.

## Map

| Path | Content |
| :--- | :--- |
| `driver/leds-sj201.c` | The kernel module: PWM0 serializer feed, 12 multicolor LEDs, pattern engine, table `patterns[]` |
| `driver/snd-soc-sj201.c` | Rev 6 audio: XVF3510 SPI boot with `request_firmware()`, TAS5806 amplifier and the `Master Playback Volume` control |
| `driver/sj201-rev6-overlay.dts` | Rev 6 whole-board overlay: XVF3510, card, TAS5806, LED and fan controller, cpu-thermal trips, buttons |
| `driver/sj201-leds-overlay.dts` | Device tree overlay: GPIO12 in ALT0 and the node `tigregotico,sj201-leds` |
| `driver/dkms.conf`, `driver/Kbuild` | DKMS package `leds-sj201/1.0`, modules `leds-sj201` and `snd-soc-sj201` |
| `driver/install.sh` | Root install: DKMS, overlay, `config.txt`, udev rule, helper, units |
| `driver/99-sj201-leds.rules` | Write access for the group `gpio` |
| `systemd/` | Unit template `sj201-stage@.service` and unit `sj201-stage-ready.service`: write the boot stage to the driver file `stage` |
| `ovos_phal_plugin_sj201_leds/` | PHAL plugin: state table, volume meter, brightness |
| `test/` | Plugin tests against a fake sysfs directory |
| `docs/` | User docs, start at `docs/index.md` |

## Setup and tests

```bash
uv venv && uv pip install --python .venv/bin/python --prerelease=allow -e '.[test]'
.venv/bin/python -m pytest -q test
```

The driver builds only on the device, with the kernel headers: `make -C driver`. CI runs the plugin tests only.

## Rules

- A new pattern goes in `enum sj201_pattern` and `patterns[]`. The `static_assert` fails when the two do not match. Add a row to the table in `docs/patterns.md`; its agent-hint `verify` compares the names.
- The driver changes only the channel 1 bits of the PWM control register. The fan driver `pwm-bcm2835` owns channel 2 of the same block.
- Each frame ends in zero words, because the serializer repeats the last word when the FIFO is empty.
- The plugin writes only sysfs files and never needs root.
- `version.py` is written by CI. Do not edit it.
