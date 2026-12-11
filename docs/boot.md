# Boot and shutdown
<!-- agent-hint
covers: how the ring shows the boot progress stage by stage, and the shutdown pattern
source: systemd/sj201-leds-pattern, systemd/sj201-leds-stage@.service, systemd/sj201-leds-boot.service, systemd/sj201-leds-shutdown.service, systemd/sj201-leds.conf
generated: no
verify: for s in local-fs sysinit basic network-online multi-user; do grep -q "^		$s) set -- progress" systemd/sj201-leds-pattern || exit 1; done
see: plugin.md
-->

During boot the ring is a progress bar: it fills as each systemd stage finishes. When the boot stops at one stage, the ring stops at that stage too, so you can see where the boot hangs.

## Example

```mermaid
flowchart LR
    K["driver loads<br/>dim blue pulse"] --> B["sj201-leds-boot<br/>blue breathe"]
    B --> L["local-fs<br/>20 %"] --> S["sysinit<br/>40 %"] --> BA["basic<br/>55 %"]
    BA --> N["network-online<br/>75 %, cyan"] --> M["multi-user<br/>90 %, cyan"]
    M --> P["PHAL plugin starts<br/>green wipe, then idle"]
```

## Steps

The boot runs these steps:

1. The firmware and the first seconds of the kernel. The ring is dark.
2. The driver loads. The module option `boot_animation=1` starts a dim blue `pulse`.
3. `sj201-leds-boot.service` runs before `local-fs.target` and starts a blue `breathe`.
4. After each boot target, `sj201-leds-stage@<target>.service` runs `sj201-leds-pattern stage <target>`. It shows `progress` with the value of the stage.
5. The PHAL plugin starts with OVOS or with the HiveMind voice satellite. It shows one green `wipe` of 1.5 s, then the idle state ([PHAL plugin](plugin.md)).

A stage can finish after the plugin started, for example `network-online` on a slow network. The helper writes the stage only while the ring shows `pulse`, `breathe` or `progress`, so a late stage does not hide a state of the plugin, except for the states that also use `pulse`.

At shutdown, reboot, halt or power-off, `sj201-leds-shutdown.service` shows an amber `wipe` with a period of 2 s.

## Reference

| Stage | Pattern | Colour | Value |
| :--- | :--- | :--- | :--- |
| `local-fs` | `progress` | `0040ff` | 20 |
| `sysinit` | `progress` | `0040ff` | 40 |
| `basic` | `progress` | `0040ff` | 55 |
| `network-online` | `progress` | `00c0c0` | 75 |
| `multi-user` | `progress` | `00c0c0` | 90 |

Each stage uses a period of 1500 ms and the background colour `000010`. To change a stage, edit the `case` block in `/usr/local/sbin/sj201-leds-pattern`.

| Unit | Runs | Pattern |
| :--- | :--- | :--- |
| `sj201-leds-boot.service` | before `local-fs.target` | `breathe 0040ff 3000` |
| `sj201-leds-stage@.service` | after the target in its name | `stage <target>` |
| `sj201-leds-shutdown.service` | before `shutdown.target`, `reboot.target`, `halt.target`, `poweroff.target` | `wipe ffa000 2000` |

To see which stage units ran in the current boot:

```bash
systemctl list-units --all --plain --no-legend 'sj201-leds*'
```

---
[← Patterns](patterns.md) · [Home](index.md) · [PHAL plugin →](plugin.md)
