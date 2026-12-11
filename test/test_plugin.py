from ovos_bus_client.message import Message
from ovos_utils.fakebus import FakeBus

import ovos_phal_plugin_sj201_leds as plugin


def make(tmp_path, monkeypatch, config=None):
    dev = tmp_path / "fe20c000.sj201-leds"
    dev.mkdir(exist_ok=True)
    for attr in ("pattern", "pattern_color", "pattern_color2", "pattern_value", "pattern_period_ms",
                 "pattern_brightness"):
        (dev / attr).write_text("")
    monkeypatch.setattr(plugin, "DRIVER_GLOB", str(dev / "pattern"))
    bus = FakeBus()
    return bus, dev, plugin.SJ201LedsPlugin(bus=bus, config=config or {})


def ring(dev):
    return tuple((dev / a).read_text() for a in ("pattern", "pattern_color", "pattern_period_ms"))


def test_start_writes_ready_then_shows_idle(tmp_path, monkeypatch):
    timers = []
    monkeypatch.setattr(plugin.threading, "Timer", lambda i, fn: timers.append(FakeTimer(i, fn)) or timers[-1])
    dev = tmp_path / "fe20c000.sj201-leds"
    dev.mkdir()
    (dev / "stage").write_text("")
    _, dev, _ = make(tmp_path, monkeypatch)
    assert (dev / "stage").read_text() == "ready"
    assert ring(dev) == ("", "", "")
    assert timers[0].interval == 1.5
    timers[0].fn()
    assert ring(dev) == ("off", "000000", "3000")


def test_start_without_stage_file_shows_idle(tmp_path, monkeypatch):
    timers = []
    monkeypatch.setattr(plugin.threading, "Timer", lambda i, fn: timers.append(FakeTimer(i, fn)) or timers[-1])
    _, dev, _ = make(tmp_path, monkeypatch)
    timers[0].fn()
    assert ring(dev) == ("off", "000000", "3000")


def test_states_follow_the_listener_and_the_audio(tmp_path, monkeypatch):
    bus, dev, _ = make(tmp_path, monkeypatch)
    bus.emit(Message("ovos.listener.record.started"))
    assert ring(dev) == ("spin", "0040ff", "1000")
    bus.emit(Message("ovos.listener.record.ended"))
    assert ring(dev) == ("pulse", "8000ff", "1200")
    bus.emit(Message("ovos.audio.output.started"))
    assert ring(dev) == ("pulse", "00c0c0", "800")
    bus.emit(Message("ovos.audio.output.ended"))
    assert ring(dev) == ("off", "000000", "3000")


def test_mute_stays_visible_when_idle(tmp_path, monkeypatch):
    bus, dev, _ = make(tmp_path, monkeypatch)
    bus.emit(Message("mycroft.mic.mute"))
    bus.emit(Message("ovos.audio.output.ended"))
    assert ring(dev) == ("solid", "400000", "3000")
    bus.emit(Message("mycroft.mic.unmute"))
    assert ring(dev) == ("off", "000000", "3000")


def test_config_overrides_a_state(tmp_path, monkeypatch):
    bus, dev, _ = make(tmp_path, monkeypatch, {"states": {"listening": ["pulse", "ffffff", 500]}})
    bus.emit(Message("ovos.listener.record.started"))
    assert ring(dev) == ("pulse", "ffffff", "500")


def test_no_driver_means_no_writes(tmp_path, monkeypatch):
    monkeypatch.setattr(plugin, "DRIVER_GLOB", str(tmp_path / "missing" / "pattern"))
    gui = plugin.SJ201LedsPlugin(bus=FakeBus(), config={})
    assert gui.device_dir is None


def test_rev6_driver_dir_is_used(tmp_path, monkeypatch):
    dev = tmp_path / "1-0004"
    dev.mkdir()
    (dev / "pattern").write_text("")
    monkeypatch.setattr(plugin, "DRIVER_GLOB", str(tmp_path / "missing" / "pattern"))
    monkeypatch.setattr(plugin, "REV6_DRIVER_GLOB", str(dev / "pattern"))
    assert plugin.find_device_dir() == str(dev)


class FakeTimer:
    def __init__(self, interval, fn):
        self.interval, self.fn, self.cancelled = interval, fn, False

    daemon = False

    def start(self):
        pass

    def cancel(self):
        self.cancelled = True


def test_volume_change_shows_a_level_then_restores_the_state(tmp_path, monkeypatch):
    timers = []
    monkeypatch.setattr(plugin.threading, "Timer", lambda i, fn: timers.append(FakeTimer(i, fn)) or timers[-1])
    bus, dev, _ = make(tmp_path, monkeypatch)
    bus.emit(Message("ovos.audio.output.started"))
    bus.emit(Message("mycroft.volume.set", {"percent": 0.4}))
    bus.emit(Message("mycroft.volume.get.response", {"percent": 0.4, "muted": False}))
    assert ring(dev) == ("level", "00c0c0", "800")
    assert (dev / "pattern_value").read_text() == "40"
    assert (dev / "pattern_color2").read_text() == "101010"
    assert timers[-1].interval == 2.0
    timers[-1].fn()
    assert ring(dev) == ("pulse", "00c0c0", "800")
    assert (dev / "pattern_color2").read_text() == "000000"


def test_volume_report_without_a_request_is_ignored(tmp_path, monkeypatch):
    bus, dev, _ = make(tmp_path, monkeypatch)
    bus.emit(Message("mycroft.volume.get.response", {"percent": 0.4, "muted": False}))
    assert (dev / "pattern").read_text() != "level"


def test_brightness_follows_the_volume(tmp_path, monkeypatch):
    bus, dev, _ = make(tmp_path, monkeypatch)
    bus.emit(Message("mycroft.volume.get.response", {"percent": 0.0, "muted": False}))
    assert (dev / "pattern_brightness").read_text() == "32"
    bus.emit(Message("mycroft.volume.get.response", {"percent": 0.5, "muted": False}))
    assert (dev / "pattern_brightness").read_text() == "143"
    bus.emit(Message("ovos.listener.record.started"))
    assert (dev / "pattern_brightness").read_text() == "143"
    bus.emit(Message("mycroft.volume.get.response", {"percent": 1.0, "muted": False}))
    assert (dev / "pattern_brightness").read_text() == "255"
