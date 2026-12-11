# PHAL plugin
<!-- agent-hint
covers: how the PHAL plugin maps OVOS bus messages to patterns, the volume meter, the brightness, and the plugin configuration
source: ovos_phal_plugin_sj201_leds/__init__.py
generated: no
verify: .venv/bin/python -m pytest -q test && grep -q '"listening": ("spin", "0040ff", 1000)' ovos_phal_plugin_sj201_leds/__init__.py
see: driver.md
-->

The PHAL plugin `ovos-phal-plugin-sj201-leds` shows the state of OVOS on the ring. It selects a pattern for each state through the sysfs files of the driver, so it runs as a normal user.

## Example

Install the plugin in the venv of OVOS or of the HiveMind voice satellite, then restart the service:

```bash
uv pip install --prerelease=allow ovos-phal-plugin-sj201-leds
```

Say the wake word. The ring shows a blue `spin` while you speak, a purple `pulse` while OVOS thinks, and a cyan `pulse` while OVOS speaks. Then it goes off.

## Steps

1. The plugin finds the driver at `/sys/bus/platform/drivers/leds-sj201/*/`. When the driver is not loaded, it logs a warning and does nothing.
2. At start, it shows one green `wipe` of 1.5 s, then the idle state. This ends the boot progress bar ([Boot and shutdown](boot.md)).
3. For each bus message in the state table, it writes the pattern of that state.

The plugin works the same in `ovos-PHAL` on a full OVOS install and inside the HiveMind voice satellite, because both put the listener and audio messages on the local bus.

## States

| State | Pattern | Colour | Period ms |
| :--- | :--- | :--- | :--- |
| `idle` | `off` | `000000` | 3000 |
| `listening` | `spin` | `0040ff` | 1000 |
| `thinking` | `pulse` | `8000ff` | 1200 |
| `speaking` | `pulse` | `00c0c0` | 800 |
| `muted` | `solid` | `400000` | 3000 |

| Bus message | State |
| :--- | :--- |
| `recognizer_loop:wakeword`, `ovos.mic.listen`, `ovos.listener.record.started` | `listening` |
| `ovos.listener.record.ended` | `thinking` |
| `ovos.audio.output.started` | `speaking` |
| `ovos.audio.output.ended`, `ovos.utterance.handled`, `ovos.utterance.cancelled`, `complete_intent_failure` | `idle` |
| `mycroft.mic.mute` | `muted` |
| `mycroft.mic.unmute` | `idle` |

While the microphone is muted, the idle state shows as `muted`, so the dim red ring stays on.

## Volume

The audio service answers `mycroft.volume.set`, `mycroft.volume.increase` and `mycroft.volume.decrease` with `mycroft.volume.get.response`, which holds the new volume in `percent` (0 to 1).

- **Meter.** After one of the three requests, the ring shows `level` with color `00c0c0` on `101010` and the volume as the value: 12 LEDs at 100 %. After 2 s with no other change, the ring goes back to the current state.
- **Brightness.** Every volume report sets `pattern_brightness` to `32 + 223 × volume`. At volume 0 the ring is dim but visible; at 100 % it is at full brightness. All later states use this brightness.

A volume report with no request before it, for example the volume poll of the audio service at start, changes the brightness but does not show the meter.

## Configuration

The plugin reads its section of `mycroft.conf`. The key `states` changes a state, as a list of pattern, colour and period:

```json
{
  "PHAL": {
    "ovos-phal-plugin-sj201-leds": {
      "states": {
        "idle": ["breathe", "001020", 6000],
        "thinking": ["comet", "ff8000", 900]
      }
    }
  }
}
```

Every pattern of the driver can be used ([Patterns](patterns.md)). The states that you do not set keep their defaults.

---
[← Boot and shutdown](boot.md) · [Home](index.md) · [How the driver works →](driver.md)
