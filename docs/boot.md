# Boot and shutdown
<!-- agent-hint
covers: how the ring shows the boot progress stage by stage, and the shutdown pattern
source: driver/leds-sj201.c, systemd/sj201-stage@.service, systemd/sj201-stage-ready.service, driver/install.sh
generated: no
verify: for s in local-fs sysinit basic network-online multi-user ready shutdown; do grep -q "{ \"$s\"," driver/leds-sj201.c || exit 1; done
see: plugin.md
-->

During boot the ring is a progress bar: it fills as each systemd stage finishes. When the boot stops at one stage, the ring stops at that stage too, so you can see where the boot hangs. The driver renders each stage. Userspace only writes the name of the stage to the file `stage`.

## Example

```bash
echo network-online > /sys/class/leds/sj201:rgb:0/device/stage
```

The ring shows a cyan `progress` at 75 %.

```mermaid
flowchart LR
    K["driver loads<br/>blue breathe"] --> L["local-fs<br/>20 %"] --> S["sysinit<br/>40 %"] --> BA["basic<br/>55 %"]
    BA --> N["network-online<br/>75 %, cyan"] --> M["multi-user<br/>90 %, cyan"]
    M --> R["ready<br/>100 %, green"] --> P["optional PHAL plugin<br/>its own states"]
```

## Steps

The boot runs these steps:

1. The firmware and the first seconds of the kernel. The ring is dark.
2. The driver loads and starts a blue `breathe` with a period of 3 s. The module option `boot_animation=0` turns this off.
3. After each boot target, the unit `sj201-stage@<target>.service` writes the name of the target to `stage`.
4. After `multi-user.target` is reached, the unit `sj201-stage-ready.service` writes `ready` to `stage`. It needs no OVOS and no plugin. The optional PHAL plugin can change the pattern afterwards ([PHAL plugin](plugin.md)).

The driver keeps each stage on the ring for 1.5 s or more, and shows the stages that arrive in that time one after the other. The ring only moves forward: a stage that is before the stage on the ring has no effect.

On SJ201 rev 6, the LED driver starts only after the XVF3510 driver has booted the XVF3510. A stage that finishes before then has no `stage` file to write to, so its unit does not run and the ring does not show it.

A boot stage changes the ring only while the ring shows `pulse`, `breathe` or `progress`. Thus a stage that finishes late, for example `network-online` on a slow network, does not hide a state that a program set.

At shutdown, systemd stops the stage units. Each unit writes `shutdown` when it stops, and the ring shows an amber `wipe`. The stage `shutdown` always changes the ring. At the last step of the shutdown, the driver turns all LEDs off.

The file `/sys/class/leds/sj201:rgb:0/device/stage` has the same path on SJ201 rev 6 and rev 10. It accepts only writes, from root and from the group `gpio`. A name that is not in the table below gives the error `EINVAL`.

## Reference

| Stage | Pattern | Colour | Background | Value | Period |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `local-fs` | `progress` | `0040ff` | `000010` | 20 | 1500 ms |
| `sysinit` | `progress` | `0040ff` | `000010` | 40 | 1500 ms |
| `basic` | `progress` | `0040ff` | `000010` | 55 | 1500 ms |
| `network-online` | `progress` | `00c0c0` | `000010` | 75 | 1500 ms |
| `multi-user` | `progress` | `00c0c0` | `000010` | 90 | 1500 ms |
| `ready` | `progress` | `00c000` | `000010` | 100 | 1500 ms |
| `shutdown` | `wipe` | `ffa000` | - | - | 2000 ms |

To change a stage, edit the table `stages[]` in `driver/leds-sj201.c`.

To see which stage units ran in the current boot:

```bash
systemctl list-units --all --plain --no-legend 'sj201-stage*'
```

## Integration

The unit `sj201-stage-ready.service` depends only on the OS. A systemd drop-in `sj201-stage-ready.service.d/*.conf` can delay `ready`, for example until a voice assistant is up. Without a drop-in, the signal of the OS applies.

```ini
# /etc/systemd/system/sj201-stage-ready.service.d/wait.conf
[Service]
ExecStartPre=/usr/local/bin/wait-for-assistant
```

---
[← Patterns](patterns.md) · [Home](index.md) · [PHAL plugin →](plugin.md)
