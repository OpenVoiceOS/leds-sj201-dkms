# sj201-leds documentation
<!-- agent-hint
covers: the reading order of the docs and one line for each page
source: docs/
generated: no
verify: diff <(ls docs/*.md | grep -v index.md | xargs -n1 basename | sort) <(grep -o '([a-z0-9-]*\.md)' docs/index.md | tr -d '()' | sort -u)
see: ../README.md
-->

sj201-leds drives the 12-LED ring of the SJ201 board in the kernel, so any user in the group `gpio` can show an animation with one write to a file.

## Quickstart

On a Mycroft Mark II with the driver installed ([Install](install.md)):

```bash
D=$(dirname /sys/bus/platform/drivers/leds-sj201/*/pattern)
cat $D/patterns
echo 00c0c0 > $D/pattern_color
echo comet > $D/pattern
```

```text
off solid pulse spin rainbow breathe heartbeat strobe comet bounce chase dual-spin wipe candle twinkle rainbow-spin gradient alternate level progress
```

A cyan comet runs around the ring until the next write.

## Pages

| Page | What you get there |
| :--- | :--- |
| [Install](install.md) | Build the driver, install it with the overlay, the udev rule and the units, and check that it loaded |
| [Patterns](patterns.md) | The sysfs files, each of the 20 patterns, and the attributes that change them |
| [Boot and shutdown](boot.md) | The ring as a boot progress bar, stage by stage, and the shutdown wipe |
| [PHAL plugin](plugin.md) | The OVOS states on the ring, the volume meter, and the plugin configuration |
| [SJ201 rev 6 board](rev6-board.md) | The whole Mark II devkit board in the kernel: XVF3510 boot, amplifier, mixer, fan and buttons |
| [How the driver works](driver.md) | WS2812 timing, the PWM serializer, the frame layout, and why the driver is in the kernel |
| [Troubleshooting](troubleshooting.md) | What to check when the ring stays dark or a write fails |
