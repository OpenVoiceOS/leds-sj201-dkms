# How the driver works
<!-- agent-hint
covers: the WS2812 timing, the PWM serializer, the frame layout, the shared PWM block, and why the driver runs in the kernel
source: driver/leds-sj201.c, driver/sj201-leds-overlay.dts
generated: no
verify: grep -q '#define PWM_CLK_HZ	2400000' driver/leds-sj201.c && grep -q '#define RESET_WORDS	8' driver/leds-sj201.c && grep -q '#define PATTERN_FRAME_MS	33' driver/leds-sj201.c
see: troubleshooting.md
-->

This page explains how the driver sends data to the ring, and why it is a kernel driver and not a Python process.

## Example

```mermaid
flowchart TB
    subgraph user["User space, group gpio"]
        P["PHAL plugin"]
        S["systemd units and sj201-leds-pattern"]
        C["shell: echo comet > pattern"]
    end
    subgraph kernel["Kernel: leds-sj201"]
        A["sysfs pattern files"]
        L["12 multicolor LEDs<br/>/sys/class/leds/sj201:rgb:N"]
        E["pattern engine<br/>about 27 frames each second"]
        F["frame encoder and FIFO feed"]
    end
    H["BCM2711 PWM0 channel 1<br/>serializer, 2.4 MHz"] --> G["GPIO12"] --> R["SJ201 WS2812 ring"]
    P --> A
    S --> A
    C --> A
    A --> E --> F
    L --> F
    F --> H
```

## Where the driver fits

The device tree overlay `sj201-leds.dtbo` describes the hardware: GPIO12 in its PWM function, and a node `sj201-leds` with the address of the PWM block and a 2.4 MHz clock. The firmware applies the overlay at boot. The kernel matches the node to the module through the string `tigregotico,sj201-leds` and calls the probe function of the driver.

The probe function maps the registers, sets the clock, and registers 12 LEDs in the Linux LED class. It also adds the pattern files to the platform device. After that, user programs control the ring through files only. They need no root and no access to `/dev/mem`.

## Why a kernel driver

The usual alternative is the Python library `rpi_ws281x`. It writes the PWM registers through `/dev/mem`, and a DMA engine feeds the PWM block. This method has these problems on the Mark II:

- It needs root, because `/dev/mem` gives access to all of the memory.
- It takes the PWM block and its DMA channel from the kernel, so it can conflict with the fan driver and the audio.
- An animation needs a process that runs all the time. When the process stops, the ring keeps its last frame.
- Each program that wants to use the ring needs the library and root.

The kernel driver uses the normal kernel interfaces for the clock and the pins. Many programs can use the ring at the same time, and the kernel runs the animations, so no process has to stay alive.

## WS2812 timing

A WS2812 LED reads one bit each 1.25 µs (800 kHz). The length of the high pulse gives the value of the bit. The driver sets the PWM block to serializer mode: it sends the bits of each 32-bit FIFO word, one bit for each clock cycle. At 2.4 MHz, one serializer bit lasts 416.7 ns, so 3 serializer bits make one WS2812 bit:

| WS2812 bit | Serializer bits | High time |
| :--- | :--- | :--- |
| 1 | `110` | 833 ns |
| 0 | `100` | 417 ns |

One LED takes 24 bits (green, red, blue), so 72 serializer bits. The ring takes 12 × 72 = 864 bits, which is 27 FIFO words.

## Frame layout

When the FIFO is empty, the serializer sends the last word again and again. If the last word has a high bit, the line does not stay low, and the LEDs never latch the frame. For this reason each frame ends with 8 zero words. They keep the line low for 107 µs, and the repeated zero word keeps it low after that. A WS2812 latches the frame after 50 µs or more of low line. The driver also waits 100 µs after a frame before it sends the next one.

The driver writes the 35 words of a frame to the FIFO with interrupts off, because a gap in the data would break the timing. It polls the FIFO status for each word, with a timeout of 100 µs. One frame takes about 470 µs: 360 µs of LED data and 107 µs of zero words. On a timeout, the driver clears the FIFO and returns an error.

## Shared PWM block

The PWM0 block has two channels. The case fan of the SJ201 uses channel 2 on GPIO13 through the kernel driver `pwm-bcm2835`. The overlay adds a second node for the same register block. The driver does not request the memory region, and it changes only the channel 1 bits of the control register, so the fan keeps working. The driver sets the PWM clock to 2.4 MHz, the rate that the fan driver also uses, and its probe fails when the rate is more than 2 % from 2.4 MHz.

Keep `dtparam=audio=off` in `config.txt`. The analog audio of the Raspberry Pi drives the PWM hardware, and the Mark II plays audio through the SJ201.

## SJ201 rev 6 (Mark II devkit)

On SJ201 rev 6, the LEDs are not WS2812 LEDs on GPIO12. A controller on I2C bus 1 at address `0x04` drives them. The same module has a second driver, `leds-sj201-rev6`, for this board. The overlay `sj201-rev6.dtbo` adds a node `leds@4` with the string `tigregotico,sj201-rev6-leds` to `&i2c1` ([SJ201 rev 6 board](rev6-board.md)).

The pattern engine, the 12 LED class devices and the pattern files are the same as on rev 10. Only the function that sends a frame differs. For each LED that changed since the last frame, the driver sends one SMBus block write: the command byte is the LED index (0 to 11), and the data is the 3 bytes red, green, blue. This is the same as `i2cset -y 1 0x04 <led> <r> <g> <b> i`. A failed write is logged and the driver sends the next LED. The pattern files are in `/sys/bus/i2c/drivers/leds-sj201-rev6/1-0004/`. The driver turns all LEDs off at shutdown and at removal.

A reset of the XVF3510 can reset the LED controller. The node has the property `tigregotico,xvf`, so the probe waits until the XVF3510 driver booted the chip. The same controller drives the case fan ([SJ201 rev 6 board](rev6-board.md#fan)).

## Pattern engine

A pattern is a render function in the table `patterns[]` in `driver/leds-sj201.c`. A delayed work item calls the render function of an animated pattern every 33 ms, which the 250 Hz kernel tick rounds up to 36 ms. The function computes the 12 colours from the time since the pattern started, then the driver scales them with `pattern_brightness` and sends the frame. A static pattern (`off`, `solid`, `level`) renders once. A mutex protects the pattern state, the LED values and the FIFO feed.

---
[← PHAL plugin](plugin.md) · [Home](index.md) · [Troubleshooting →](troubleshooting.md)
