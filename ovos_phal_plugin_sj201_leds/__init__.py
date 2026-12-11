"""Shows the state of OVOS on the LED ring of the SJ201 board.

The leds-sj201 kernel driver runs the animations. This plugin only selects a
pattern for each state through sysfs, so it needs no root.
"""
import glob
import os
import threading

from ovos_plugin_manager.templates.phal import PHALPlugin
from ovos_utils.log import LOG

READY_SHOW_MS = 1500
# the ring brightness at volume 0, so the ring stays visible
MIN_BRIGHTNESS = 32
DRIVER_GLOB = "/sys/bus/platform/drivers/leds-sj201/*/pattern"
REV6_DRIVER_GLOB = "/sys/bus/i2c/drivers/leds-sj201-rev6/*/pattern"

# state: (pattern, color RRGGBB, period ms)
DEFAULT_STATES = {
    "idle": ("off", "000000", 3000),
    "listening": ("spin", "0040ff", 1000),
    "thinking": ("pulse", "8000ff", 1200),
    "speaking": ("pulse", "00c0c0", 800),
    "muted": ("solid", "400000", 3000),
}

VOLUME_COLOR = "00c0c0"
VOLUME_BACKGROUND = "101010"
VOLUME_SHOW_S = 2.0

EVENTS = {
    "recognizer_loop:wakeword": "listening",
    "ovos.mic.listen": "listening",
    "ovos.listener.record.started": "listening",
    "ovos.listener.record.ended": "thinking",
    "ovos.audio.output.started": "speaking",
    "ovos.audio.output.ended": "idle",
    "ovos.utterance.handled": "idle",
    "ovos.utterance.cancelled": "idle",
    "complete_intent_failure": "idle",
}


# The alsa plugin answers each of these with mycroft.volume.get.response
# {"percent": 0..1, "muted": bool}, which carries the new value.
VOLUME_REQUESTS = ("mycroft.volume.set", "mycroft.volume.increase", "mycroft.volume.decrease")


def find_device_dir():
    found = glob.glob(DRIVER_GLOB) or glob.glob(REV6_DRIVER_GLOB)
    return os.path.dirname(found[0]) if found else None


class SJ201LedsPlugin(PHALPlugin):
    def __init__(self, bus=None, config=None):
        super().__init__(bus=bus, name="ovos-phal-plugin-sj201-leds", config=config)
        self.device_dir = find_device_dir()
        if not self.device_dir:
            LOG.warning("leds-sj201 driver not loaded, the LED ring stays dark")
            return
        self.states = {**DEFAULT_STATES, **{k: tuple(v) for k, v in self.config.get("states", {}).items()}}
        self.muted = False
        self.volume_requested = False
        self.state = "idle"
        self.volume_timer = None
        self.brightness = 255
        for msg_type, state in EVENTS.items():
            self.bus.on(msg_type, lambda _, s=state: self.show(s))
        self.bus.on("mycroft.mic.mute", self.handle_mute)
        self.bus.on("mycroft.mic.unmute", self.handle_unmute)
        for msg_type in VOLUME_REQUESTS:
            self.bus.on(msg_type, self.handle_volume_request)
        self.bus.on("mycroft.volume.get.response", self.handle_volume_report)
        # ends the boot progress: the driver shows the ready stage, then the idle state shows
        self.state = "idle"
        try:
            self._write("stage", "ready")
        except OSError as e:
            LOG.debug(f"no boot stage file: {e}")
        self.volume_timer = threading.Timer(READY_SHOW_MS / 1000, self.restore)
        self.volume_timer.daemon = True
        self.volume_timer.start()

    def handle_mute(self, _):
        self.muted = True
        self.show("muted")

    def handle_unmute(self, _):
        self.muted = False
        self.show("idle")

    def handle_volume_request(self, _):
        self.volume_requested = True

    def handle_volume_report(self, message):
        """Scale the ring with the volume, and after a change show it as a level bar."""
        value = max(0, min(100, round(message.data["percent"] * 100)))
        self.brightness = MIN_BRIGHTNESS + (255 - MIN_BRIGHTNESS) * value // 100
        try:
            self._write("pattern_brightness", str(self.brightness))
        except OSError as e:
            LOG.error(f"cannot set the LED ring brightness: {e}")
        if not self.volume_requested:
            return
        self.volume_requested = False
        try:
            self._write("pattern_color", VOLUME_COLOR)
            self._write("pattern_color2", VOLUME_BACKGROUND)
            self._write("pattern_value", str(value))
            self._write("pattern", "level")
        except OSError as e:
            LOG.error(f"cannot show the volume on the LED ring: {e}")
            return
        if self.volume_timer:
            self.volume_timer.cancel()
        self.volume_timer = threading.Timer(VOLUME_SHOW_S, self.restore)
        self.volume_timer.daemon = True
        self.volume_timer.start()

    def overlay(self, pattern: str, color: str, duration_ms: int):
        """Show a pattern for one period of duration_ms, then the current state again."""
        try:
            self._write("pattern_color2", "000000")
            self._write("pattern_color", color)
            self._write("pattern_period_ms", str(duration_ms))
            self._write("pattern", pattern)
        except OSError as e:
            LOG.error(f"cannot show {pattern} on the LED ring: {e}")
            return
        if self.volume_timer:
            self.volume_timer.cancel()
        self.volume_timer = threading.Timer(duration_ms / 1000, self.restore)
        self.volume_timer.daemon = True
        self.volume_timer.start()

    def restore(self):
        self.volume_timer = None
        self.show(self.state)

    def show(self, state: str):
        if self.muted and state == "idle":
            state = "muted"
        self.state = state
        pattern, color, period = self.states[state]
        try:
            self._write("pattern_brightness", str(self.brightness))
            self._write("pattern_color2", "000000")
            self._write("pattern_color", color)
            self._write("pattern_period_ms", str(period))
            self._write("pattern", pattern)
        except OSError as e:
            LOG.error(f"cannot set the LED ring to {state}: {e}")

    def _write(self, attr: str, value: str):
        with open(os.path.join(self.device_dir, attr), "w") as f:
            f.write(value)

    def shutdown(self):
        if self.device_dir:
            if self.volume_timer:
                self.volume_timer.cancel()
            self.show("idle")
        super().shutdown()
