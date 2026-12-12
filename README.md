# leds-sj201-dkms
<!-- agent-hint
covers: what sj201-leds does, how to install it, and where the parts are
source: driver/leds-sj201.c, systemd/, ovos_phal_plugin_sj201_leds/__init__.py
generated: no
verify: .venv/bin/python -m pytest -q test
see: driver/install.sh
-->

leds-sj201-dkms drives the 12-LED ring of the SJ201 board, the audio board of the Mycroft Mark II. It has three parts:

| Part | Path | What it does |
| :--- | :--- | :--- |
| Kernel driver | `driver/` | The module `leds-sj201`, built by DKMS for each installed kernel. It sends the WS2812 data through the PWM0 serializer of the Raspberry Pi 4 on GPIO 12. Each LED is a multicolor LED in `/sys/class/leds/sj201:rgb:N`. A pattern engine runs the animations in the kernel. |
| systemd units | `systemd/` | Show the boot progress on the ring, stage by stage, and an amber wipe at shutdown. |
| PHAL plugin (optional) | `ovos_phal_plugin_sj201_leds/` | Shows the OVOS state on the ring: listening, thinking, speaking, muted and a volume meter. The ring brightness follows the volume. |

The PHAL plugin and other user programs need no root. A udev rule lets the group `gpio` write the sysfs files.

## Install

On the Mark II, as a user in the group `gpio`:

```bash
sudo apt install dkms device-tree-compiler linux-headers-rpi-v8 linux-headers-$(uname -r)
cd driver && make
sudo ./install.sh rev10 /path/to/app_xvf3510_int_spi_boot_v4_2_0.bin
sudo sed -i 's/^dtparam=audio=on$/dtparam=audio=off/' /boot/firmware/config.txt
sudo reboot
```

Keep `dtparam=audio=off`: the analog audio of the Raspberry Pi drives the PWM hardware. The Mark II plays audio through the SJ201, so it does not use the analog audio.

Install the PHAL plugin from this repository into the venv of OVOS or of the HiveMind voice satellite:

```bash
uv pip install --prerelease=allow -e .
```

## Patterns

```bash
D=$(dirname /sys/bus/platform/drivers/leds-sj201/*/pattern)
echo 00c0c0 > $D/pattern_color
echo comet > $D/pattern
```

A cyan comet runs around the ring. `cat $D/patterns` lists all 20 patterns.

## Documentation

| Page | What you get there |
| :--- | :--- |
| [Install](docs/install.md) | The DKMS build, the overlay, the udev rule and the units |
| [Patterns](docs/patterns.md) | The sysfs files and each pattern |
| [Boot and shutdown](docs/boot.md) | The boot progress ring and the shutdown wipe |
| [PHAL plugin](docs/plugin.md) | OVOS states, the volume meter and the configuration |
| [How the driver works](docs/driver.md) | WS2812 timing, the PWM serializer and the shared PWM block |
| [Troubleshooting](docs/troubleshooting.md) | Checks for a dark ring or a failed write |

## License

Apache-2.0
