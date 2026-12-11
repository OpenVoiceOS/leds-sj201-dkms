# Patterns
<!-- agent-hint
covers: the sysfs files of the driver, each pattern, and the attributes that change a pattern
source: driver/leds-sj201.c:patterns, driver/leds-sj201.c:DEVICE_ATTR_RW
generated: no
verify: diff <(grep -oE '^\s*\[PAT_[A-Z_]+\] = \{ "[a-z-]+"' driver/leds-sj201.c | grep -oE '"[a-z-]+"' | tr -d '"' | sort) <(grep -oE '^\| `[a-z-]+` \| (yes|no) ' docs/patterns.md | grep -oE '`[a-z-]+`' | tr -d '`' | sort)
see: boot.md
-->

This page lists the sysfs files of the driver and the 20 patterns. The kernel runs each animation, so one write starts it and no process has to stay alive.

## Example

```bash
D=$(dirname /sys/bus/platform/drivers/leds-sj201/*/pattern)
echo ff6000 > $D/pattern_color
echo 2000 > $D/pattern_period_ms
echo candle > $D/pattern
```

The ring flickers in orange like a candle until the next write to `pattern`.

A level bar at 40 %, cyan on dim grey:

```bash
echo 00c0c0 > $D/pattern_color
echo 101010 > $D/pattern_color2
echo 40 > $D/pattern_value
echo level > $D/pattern
```

The systemd helper does the same in one command: `sj201-leds-pattern PATTERN [RRGGBB [PERIOD_MS [VALUE [RRGGBB2]]]]`.

## Steps

1. Find the device directory: `D=$(dirname /sys/bus/platform/drivers/leds-sj201/*/pattern)`.
2. Write the colours, the period, the brightness or the value first.
3. Write the pattern name to `$D/pattern` last.

A write to a colour, the brightness or the value changes a running pattern at once, and the animation keeps its phase. A write to `pattern` with another name, or a write to `pattern_period_ms`, starts the animation again from its beginning.

## Pattern files

| File | Access | Values | Default | Effect |
| :--- | :--- | :--- | :--- | :--- |
| `patterns` | read | names | — | The names of all patterns, separated by spaces |
| `pattern` | read, write | a name | `off` | The running pattern |
| `pattern_color` | read, write | `RRGGBB`, also `#RRGGBB` or `0xRRGGBB` | module option `boot_color` | The main colour |
| `pattern_color2` | read, write | `RRGGBB`, also `#RRGGBB` or `0xRRGGBB` | `000000` | The second colour of the patterns that use two colours |
| `pattern_period_ms` | read, write | 300 to 20000 | 3000 | The length of one animation cycle |
| `pattern_brightness` | read, write | 0 to 255 | 255 | Scales the output of every pattern |
| `pattern_value` | read, write | 0 to 100 | 0 | The percentage that `level` and `progress` show |

The driver clamps a period out of range to 300 or 20000. A brightness above 255, a value above 100, a bad colour or an unknown pattern name gives the error `Invalid argument`, and the file keeps its value.

## LED files

Each LED is also a Linux multicolor LED, `/sys/class/leds/sj201:rgb:0` to `sj201:rgb:11`, with the channels `red green blue` in `multi_intensity`. A write to the `brightness` or the `multi_intensity` of one LED stops the pattern (`pattern` becomes `off`), so the LED files and the patterns do not fight.

```bash
echo "255 0 0" > /sys/class/leds/sj201:rgb:0/multi_intensity
echo 255 > /sys/class/leds/sj201:rgb:0/brightness
```

## Pattern reference

LED 0 is the first LED of the ring. "Period" is `pattern_period_ms`. Animated patterns draw about 27 frames each second: the driver asks for a frame every 33 ms, and the kernel tick of 4 ms rounds this up to 36 ms.

| Pattern | Animated | Colours | What it shows |
| :--- | :--- | :--- | :--- |
| `off` | no | — | All LEDs off |
| `solid` | no | color | All LEDs on |
| `pulse` | yes | color | All LEDs fade up and down, never fully off |
| `spin` | yes | color | One bright LED with a 3-LED tail goes round once each period |
| `rainbow` | yes | — | The 12 LEDs show the full colour wheel, which turns once each period |
| `breathe` | yes | color | A smooth cosine fade from off to full and back |
| `heartbeat` | yes | color | Two beats at the start of each period, the second one weaker |
| `strobe` | yes | color | All LEDs flash for 70 ms at the start of each period |
| `comet` | yes | color | One bright LED with a 5-LED fading tail |
| `bounce` | yes | color | One LED goes from LED 0 to LED 6 and back |
| `chase` | yes | color | Every third LED is on, and the group moves one LED at a time |
| `dual-spin` | yes | color | Two spins, on opposite sides of the ring |
| `wipe` | yes | color | The LEDs come on one by one, then go off one by one |
| `candle` | yes | color | Each LED flickers at random, like a flame |
| `twinkle` | yes | color, color2 | Random LEDs fade from color2 to color and back, like stars |
| `rainbow-spin` | yes | — | An arc of 6 LEDs in rainbow colours goes round the ring |
| `gradient` | yes | color, color2 | A blend from color to color2 round the ring, which turns once each period |
| `alternate` | yes | color, color2 | Even and odd LEDs swap color and color2 each half period |
| `level` | no | color, color2 | The first `pattern_value` % of the 12 LEDs in color, the rest in color2 |
| `progress` | yes | color, color2 | Like `level`, and the next LED pulses between color2 and color |

## Module options

| Option | Default | Effect |
| :--- | :--- | :--- |
| `boot_animation` | `0` | `1` starts `pulse` when the driver loads, before the first systemd unit of this package runs |
| `boot_color` | `0x0040ff` | The colour of `pattern_color` when the driver loads |

`systemd/sj201-leds.conf` sets `boot_animation=1 boot_color=0x001040`, a dim blue.

---
[← Install](install.md) · [Home](index.md) · [Boot and shutdown →](boot.md)
