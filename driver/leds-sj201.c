// SPDX-License-Identifier: GPL-2.0 OR MIT
/*
 * Mycroft Mark II 12-LED ring.
 *
 * SJ201 rev 10: WS2812 LEDs on BCM2711 PWM0 channel 1 (GPIO12, ALT0), driven
 * through the PWM serializer and FIFO (platform driver "leds-sj201").
 *
 * SJ201 rev 6 (Mark II devkit): a controller on I2C bus 1, address 0x04,
 * takes the LEDs over. One SMBus block write sets one LED (i2c driver
 * "leds-sj201-rev6"). The same controller drives the case fan, which the
 * driver registers as a thermal cooling device.
 *
 * Both backends share the pattern engine, the LED class devices and the
 * sysfs files; they differ only in the ring->push function.
 *
 * Timing: one WS2812 bit lasts 1.25 us (800 kHz). It is sent as 3 serializer
 * bits of 1/2.4 MHz = 416.7 ns each: a 1 is 110 (833 ns high), a 0 is 100
 * (417 ns high). In serializer mode the PWM block shifts out one bit per PWM
 * clock cycle, so the PWM clock is 2.4 MHz and RNG1 = 32 (32 bits per word).
 * A frame is 12 LEDs * 24 bits * 3 = 864 serializer bits = 27 FIFO words.
 * The latch needs the line low for >= 50 us (WS2812B) or 280 us (WS2812B v5
 * datasheet); the driver keeps it low for 100 us after the last bit.
 *
 * The register block is shared with pwm-bcm2835, which drives the case fan on
 * channel 2 (GPIO13). This driver only maps the block and touches the
 * channel 1 byte of CTL once, at probe and at removal.
 */
#include <linux/bits.h>
#include <linux/ctype.h>
#include <linux/math64.h>
#include <linux/string.h>
#include <linux/clk.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/ktime.h>
#include <linux/led-class-multicolor.h>
#include <linux/leds.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/mutex.h>
#include <linux/workqueue.h>
#include <linux/mod_devicetable.h>
#include <linux/platform_device.h>
#include <linux/random.h>
#include <linux/spinlock.h>
#include <linux/spi/spi.h>
#include <linux/thermal.h>

#define PWM_CTL		0x00
#define PWM_STA		0x04
#define PWM_DMAC	0x08
#define PWM_RNG1	0x10
#define PWM_DAT1	0x14
#define PWM_FIF1	0x18

#define CTL_PWEN1	BIT(0)
#define CTL_MODE1	BIT(1)	/* serializer */
#define CTL_USEF1	BIT(5)
#define CTL_CLRF1	BIT(6)
#define CTL_CH1_MASK	GENMASK(7, 0)

#define STA_FULL1	BIT(0)
#define STA_EMPT1	BIT(1)
#define STA_ERRORS	GENMASK(8, 2)	/* WERR1 RERR1 GAPO1-4 BERR, write 1 to clear */

#define NUM_LEDS	12

/* Animated patterns redraw every PATTERN_FRAME_MS. */
#define PATTERN_FRAME_MS	33
#define PERIOD_MIN_MS		300
#define PERIOD_MAX_MS		20000
#define PERIOD_DEFAULT_MS	3000
#define PULSE_MIN_LEVEL		8
#define HUE_STEPS		1536	/* 6 segments of 256 */
#define SPIN_TAIL		4	/* head plus 3 fading LEDs */
#define COMET_LEN		6	/* head plus 5 fading LEDs */
#define ARC_LEN			6
#define BOUNCE_LAST		6	/* the bouncing LED travels over 0..BOUNCE_LAST */
#define BOUNCE_STEPS		(2 * BOUNCE_LAST)
#define STROBE_FLASH_MS		70
#define CANDLE_MIN		96
#define TWINKLE_RISE		48
#define TWINKLE_FALL		24
#define TWINKLE_ODDS		40	/* an idle LED starts a twinkle with chance 1/40 per frame */

static bool boot_animation = true;
module_param(boot_animation, bool, 0444);
MODULE_PARM_DESC(boot_animation, "Breathe the ring from probe until userspace sets a pattern or an LED");
static uint boot_color = 0x0040ff;
module_param(boot_color, uint, 0444);
MODULE_PARM_DESC(boot_color, "Default pattern colour, 0xRRGGBB");

enum sj201_pattern {
	PAT_OFF, PAT_SOLID, PAT_PULSE, PAT_SPIN, PAT_RAINBOW,
	PAT_BREATHE, PAT_HEARTBEAT, PAT_STROBE, PAT_COMET, PAT_BOUNCE, PAT_CHASE,
	PAT_DUAL_SPIN, PAT_WIPE, PAT_CANDLE, PAT_TWINKLE, PAT_RAINBOW_SPIN,
	PAT_GRADIENT, PAT_ALTERNATE, PAT_LEVEL, PAT_PROGRESS,
	PAT_COUNT
};
static const u8 spin_levels[SPIN_TAIL] = { 255, 110, 45, 16 };
static const u8 comet_levels[COMET_LEN] = { 255, 128, 64, 32, 16, 8 };
/* (1 - cos) / 2 rising from 0 to 255 */
static const u8 breathe_lut[64] = {
	0, 0, 1, 1, 3, 4, 6, 8, 10, 13, 16, 19, 22, 26, 30, 34,
	38, 43, 48, 53, 58, 64, 69, 75, 81, 87, 93, 99, 105, 112, 118, 124,
	131, 137, 143, 150, 156, 162, 168, 174, 180, 186, 191, 197, 202, 207, 212, 217,
	221, 225, 229, 233, 236, 239, 242, 245, 247, 249, 251, 252, 254, 254, 255, 255,
};

#define BITS_PER_LED	(24 * 3)
#define DATA_WORDS	(NUM_LEDS * BITS_PER_LED / 32)
/*
 * When the FIFO runs empty the serializer repeats the last word, so every
 * frame ends in zero words: 8 words at 2.4 MHz hold the line low for 107 us,
 * which latches the frame, and the repeated zero word keeps it low after.
 */
#define RESET_WORDS	8
#define FRAME_WORDS	(DATA_WORDS + RESET_WORDS)
#define PWM_CLK_HZ	2400000
#define LATCH_US	100
#define WORD_TIMEOUT_US	100	/* one word is 13.3 us */

struct sj201_ring;

struct sj201_pattern_desc {
	const char *name;
	void (*render)(struct sj201_ring *ring, u32 t, u32 period);
	bool animated;
};

struct sj201_led {
	struct led_classdev_mc mc;
	struct mc_subled sub[3];
	struct sj201_ring *ring;
};

struct sj201_ring {
	/* Sends the LED colours to the hardware. Called with lock held. */
	int (*push)(struct sj201_ring *ring);
	void __iomem *base;	/* rev 10 only */
	struct mutex lock;
	ktime_t latch_end;	/* rev 10 only */
	struct delayed_work pattern_work;
	struct delayed_work stage_work;
	struct delayed_work ready_work;
	unsigned long stage_req;	/* bit i: stage i was written and not shown yet */
	int stage_shown;	/* index in stages[], -1 before the first */
	ktime_t stage_hold_end;
	enum sj201_pattern pattern;
	u32 color;		/* 0xRRGGBB */
	u32 color2;		/* 0xRRGGBB */
	u32 brightness;		/* 0..255, scales every pattern */
	u32 value;		/* 0..100, read by level and progress */
	u32 period_ms;
	u8 aux[NUM_LEDS];	/* per-LED state of candle and twinkle */
	u16 rising;		/* twinkle LEDs that are fading in */
	ktime_t pattern_start;
	struct sj201_led leds[NUM_LEDS];
};

static void sj201_encode(const struct sj201_ring *ring, u32 *words)
{
	unsigned int pos = 0;

	memset(words, 0, FRAME_WORDS * sizeof(*words));
	for (int i = 0; i < NUM_LEDS; i++) {
		const struct mc_subled *s = ring->leds[i].sub;
		/* WS2812 wire order is G, R, B; sub[] is R, G, B */
		const u8 grb[3] = { s[1].brightness, s[0].brightness, s[2].brightness };

		for (int c = 0; c < 3; c++) {
			for (int b = 7; b >= 0; b--) {
				u32 sym = (grb[c] >> b) & 1 ? 0b110 : 0b100;

				for (int k = 2; k >= 0; k--, pos++)
					words[pos / 32] |= ((sym >> k) & 1) << (31 - pos % 32);
			}
		}
	}
}

static void sj201_reset_fifo(struct sj201_ring *ring)
{
	u32 ctl = readl(ring->base + PWM_CTL);

	writel(ctl | CTL_CLRF1, ring->base + PWM_CTL);
}

static int sj201_push_pwm(struct sj201_ring *ring)
{
	u32 words[FRAME_WORDS];
	unsigned long flags;
	s64 wait_us;
	u32 sta;
	int ret = 0;

	sj201_encode(ring, words);

	wait_us = ktime_us_delta(ring->latch_end, ktime_get());
	if (wait_us > 0)
		fsleep(wait_us);

	writel(STA_ERRORS, ring->base + PWM_STA);

	local_irq_save(flags);
	for (int i = 0; i < FRAME_WORDS; i++) {
		ret = readl_poll_timeout_atomic(ring->base + PWM_STA, sta,
						!(sta & STA_FULL1), 0, WORD_TIMEOUT_US);
		if (ret)
			break;
		writel(words[i], ring->base + PWM_FIF1);
	}
	local_irq_restore(flags);

	if (ret) {
		sj201_reset_fifo(ring);
		return ret;
	}

	/* The last word is still shifting out after EMPT1; LATCH_US covers it. */
	ret = readl_poll_timeout(ring->base + PWM_STA, sta, sta & STA_EMPT1, 20, 2000);
	ring->latch_end = ktime_add_us(ktime_get(), LATCH_US);
	if (readl(ring->base + PWM_STA) & STA_ERRORS) {
		writel(STA_ERRORS, ring->base + PWM_STA);
		ret = ret ?: -EIO;
	}
	return ret;
}

static void sj201_clear(struct sj201_ring *ring)
{
	for (int i = 0; i < NUM_LEDS; i++)
		for (int c = 0; c < 3; c++)
			ring->leds[i].sub[c].brightness = 0;
}

static void sj201_put(struct sj201_ring *ring, int led, u32 rgb, u32 level)
{
	struct mc_subled *sub = ring->leds[led].sub;
	u32 scale = level * ring->brightness;	/* at most 255 * 255 */

	sub[0].brightness = ((rgb >> 16) & 0xff) * scale / 65025;
	sub[1].brightness = ((rgb >> 8) & 0xff) * scale / 65025;
	sub[2].brightness = (rgb & 0xff) * scale / 65025;
}

static void sj201_set_led(struct sj201_ring *ring, int led, u32 level)
{
	sj201_put(ring, led, ring->color, level);
}

/* Weight 0 gives a, 255 gives b. */
static u32 sj201_blend(u32 a, u32 b, u32 w)
{
	u32 out = 0;

	for (int shift = 16; shift >= 0; shift -= 8) {
		u32 ca = (a >> shift) & 0xff;
		u32 cb = (b >> shift) & 0xff;

		out |= ((ca * (255 - w) + cb * w) / 255) << shift;
	}
	return out;
}

/* Full-value RGB at hue 0..HUE_STEPS-1 (S = 1). */
static u32 sj201_hue_rgb(u32 hue)
{
	u32 f = hue % 256;

	switch (hue / 256) {
	case 0: return 0xff0000 | f << 8;
	case 1: return (255 - f) << 16 | 0xff00;
	case 2: return 0xff00 | f;
	case 3: return (255 - f) << 8 | 0xff;
	case 4: return f << 16 | 0xff;
	default: return 0xff0000 | (255 - f);
	}
}

/* Eased triangle over one period, 0..255. */
static u32 sj201_ease(u32 t, u32 period)
{
	u32 half = period / 2;
	u32 p = min(t < half ? t : period - t, half);

	return div_u64((u64)p * p * 255, half * half);
}

/* Fast attack, linear decay; x and len in the same unit, 0..255. */
static u32 sj201_beat(u32 x, u32 len)
{
	u32 rise = len / 6;

	if (x >= len)
		return 0;
	return x < rise ? x * 255 / rise : (len - x) * 255 / (len - rise);
}

/* Each render function starts from a cleared ring and draws only the lit LEDs. */
static void render_off(struct sj201_ring *ring, u32 t, u32 period)
{
}

static void render_solid(struct sj201_ring *ring, u32 t, u32 period)
{
	for (int i = 0; i < NUM_LEDS; i++)
		sj201_set_led(ring, i, 255);
}

static void render_pulse(struct sj201_ring *ring, u32 t, u32 period)
{
	/* the ring never goes fully dark */
	u32 level = PULSE_MIN_LEVEL + sj201_ease(t, period) * (255 - PULSE_MIN_LEVEL) / 255;

	for (int i = 0; i < NUM_LEDS; i++)
		sj201_set_led(ring, i, level);
}

static void render_spin(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 head = t * NUM_LEDS / period;

	for (int i = 0; i < NUM_LEDS; i++) {
		u32 d = (head + NUM_LEDS - i) % NUM_LEDS;

		if (d < SPIN_TAIL)
			sj201_set_led(ring, i, spin_levels[d]);
	}
}

static void render_rainbow(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 base = t * HUE_STEPS / period;

	for (int i = 0; i < NUM_LEDS; i++)
		sj201_put(ring, i, sj201_hue_rgb((base + i * (HUE_STEPS / NUM_LEDS)) % HUE_STEPS), 255);
}

static void render_breathe(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 idx = t * 128 / period;	/* 0..127: rise, then fall */
	u32 level = breathe_lut[idx < 64 ? idx : 127 - idx];

	for (int i = 0; i < NUM_LEDS; i++)
		sj201_set_led(ring, i, level);
}

static void render_heartbeat(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 pm = t * 1000 / period;
	u32 level = sj201_beat(pm, 150);

	if (pm >= 200)
		level = max(level, sj201_beat(pm - 200, 150) * 3 / 4);
	for (int i = 0; i < NUM_LEDS; i++)
		sj201_set_led(ring, i, level);
}

static void render_strobe(struct sj201_ring *ring, u32 t, u32 period)
{
	if (t >= STROBE_FLASH_MS)
		return;
	for (int i = 0; i < NUM_LEDS; i++)
		sj201_set_led(ring, i, 255);
}

static void render_comet(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 head = t * NUM_LEDS / period;

	for (int d = 0; d < COMET_LEN; d++)
		sj201_set_led(ring, (head + NUM_LEDS - d) % NUM_LEDS, comet_levels[d]);
}

static void render_bounce(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 step = t * BOUNCE_STEPS / period;

	sj201_set_led(ring, step <= BOUNCE_LAST ? step : BOUNCE_STEPS - step, 255);
}

static void render_chase(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 offset = t * NUM_LEDS / period % 3;

	for (int i = 0; i < NUM_LEDS; i++)
		if ((i + offset) % 3 == 0)
			sj201_set_led(ring, i, 255);
}

static void render_dual_spin(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 head = t * NUM_LEDS / period;

	for (int i = 0; i < NUM_LEDS; i++) {
		u32 d = (head + NUM_LEDS - i) % (NUM_LEDS / 2);

		if (d < SPIN_TAIL)
			sj201_set_led(ring, i, spin_levels[d]);
	}
}

static void render_wipe(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 step = t * 2 * NUM_LEDS / period;	/* fill, then clear */

	for (int i = 0; i < NUM_LEDS; i++)
		if (step < NUM_LEDS ? i <= step : i >= step - NUM_LEDS + 1)
			sj201_set_led(ring, i, 255);
}

static void render_candle(struct sj201_ring *ring, u32 t, u32 period)
{
	for (int i = 0; i < NUM_LEDS; i++) {
		int target = CANDLE_MIN + get_random_u32_below(256 - CANDLE_MIN);

		/* move a quarter of the way to a random target each frame */
		ring->aux[i] += (target - (int)ring->aux[i]) / 4;
		sj201_set_led(ring, i, ring->aux[i]);
	}
}

static void render_twinkle(struct sj201_ring *ring, u32 t, u32 period)
{
	for (int i = 0; i < NUM_LEDS; i++) {
		if (ring->rising & BIT(i)) {
			ring->aux[i] = min(ring->aux[i] + TWINKLE_RISE, 255);
			if (ring->aux[i] == 255)
				ring->rising &= ~BIT(i);
		} else if (ring->aux[i]) {
			ring->aux[i] -= min_t(u32, ring->aux[i], TWINKLE_FALL);
		} else if (!get_random_u32_below(TWINKLE_ODDS)) {
			ring->rising |= BIT(i);
		}
		sj201_put(ring, i, sj201_blend(ring->color2, ring->color, ring->aux[i]), 255);
	}
}

static void render_rainbow_spin(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 head = t * NUM_LEDS / period;

	for (int i = 0; i < NUM_LEDS; i++) {
		u32 d = (i + NUM_LEDS - head) % NUM_LEDS;

		if (d < ARC_LEN)
			sj201_put(ring, i, sj201_hue_rgb(d * (HUE_STEPS / ARC_LEN)), 255);
	}
}

static void render_gradient(struct sj201_ring *ring, u32 t, u32 period)
{
	for (int i = 0; i < NUM_LEDS; i++) {
		u32 q = (i * 256 / NUM_LEDS + t * 256 / period) % 256;
		u32 w = (q < 128 ? q : 255 - q) * 2;	/* triangle, so the ring wraps without a seam */

		sj201_put(ring, i, sj201_blend(ring->color, ring->color2, w), 255);
	}
}

static void render_alternate(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 swap = t >= period / 2;

	for (int i = 0; i < NUM_LEDS; i++)
		sj201_put(ring, i, (i & 1) == swap ? ring->color : ring->color2, 255);
}

static void render_level(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 lit = (ring->value * NUM_LEDS + 50) / 100;

	for (int i = 0; i < NUM_LEDS; i++)
		sj201_put(ring, i, i < lit ? ring->color : ring->color2, 255);
}

static void render_progress(struct sj201_ring *ring, u32 t, u32 period)
{
	u32 lit = (ring->value * NUM_LEDS + 50) / 100;

	render_level(ring, t, period);
	if (lit < NUM_LEDS)
		sj201_put(ring, lit, sj201_blend(ring->color2, ring->color, sj201_ease(t, period)), 255);
}

static const struct sj201_pattern_desc patterns[] = {
	[PAT_OFF] = { "off", render_off, false },
	[PAT_SOLID] = { "solid", render_solid, false },
	[PAT_PULSE] = { "pulse", render_pulse, true },
	[PAT_SPIN] = { "spin", render_spin, true },
	[PAT_RAINBOW] = { "rainbow", render_rainbow, true },
	[PAT_BREATHE] = { "breathe", render_breathe, true },
	[PAT_HEARTBEAT] = { "heartbeat", render_heartbeat, true },
	[PAT_STROBE] = { "strobe", render_strobe, true },
	[PAT_COMET] = { "comet", render_comet, true },
	[PAT_BOUNCE] = { "bounce", render_bounce, true },
	[PAT_CHASE] = { "chase", render_chase, true },
	[PAT_DUAL_SPIN] = { "dual-spin", render_dual_spin, true },
	[PAT_WIPE] = { "wipe", render_wipe, true },
	[PAT_CANDLE] = { "candle", render_candle, true },
	[PAT_TWINKLE] = { "twinkle", render_twinkle, true },
	[PAT_RAINBOW_SPIN] = { "rainbow-spin", render_rainbow_spin, true },
	[PAT_GRADIENT] = { "gradient", render_gradient, true },
	[PAT_ALTERNATE] = { "alternate", render_alternate, true },
	[PAT_LEVEL] = { "level", render_level, false },
	[PAT_PROGRESS] = { "progress", render_progress, true },
};
static_assert(ARRAY_SIZE(patterns) == PAT_COUNT);

static bool sj201_animated(const struct sj201_ring *ring)
{
	return patterns[ring->pattern].animated;
}

/* Draw the current frame of ring->pattern. Called with ring->lock held. */
static int sj201_render(struct sj201_ring *ring)
{
	u32 period = ring->period_ms;
	u32 t = ktime_ms_delta(ktime_get(), ring->pattern_start) % period;

	sj201_clear(ring);
	patterns[ring->pattern].render(ring, t, period);
	return ring->push(ring);
}

/* Called with ring->lock held. A running work instance rechecks the pattern under the lock. */
static int sj201_apply(struct sj201_ring *ring)
{
	if (sj201_animated(ring)) {
		mod_delayed_work(system_wq, &ring->pattern_work, 0);
		return 0;
	}
	cancel_delayed_work(&ring->pattern_work);
	return sj201_render(ring);
}

/* Redraw at once after a setting changed, keeping the phase. LED class writes own an off ring. */
static int sj201_refresh(struct sj201_ring *ring)
{
	return ring->pattern == PAT_OFF ? 0 : sj201_apply(ring);
}

static int sj201_brightness_set(struct led_classdev *cdev, enum led_brightness brightness)
{
	struct led_classdev_mc *mc = lcdev_to_mccdev(cdev);
	struct sj201_led *led = container_of(mc, struct sj201_led, mc);
	struct sj201_ring *ring = led->ring;

	guard(mutex)(&ring->lock);
	if (ring->pattern != PAT_OFF) {
		/* the first write from userspace ends the pattern and clears the ring */
		ring->pattern = PAT_OFF;
		cancel_delayed_work(&ring->pattern_work);
		sj201_clear(ring);
	}
	led_mc_calc_color_components(mc, brightness);
	return ring->push(ring);
}

static void sj201_pattern_frame(struct work_struct *work)
{
	struct sj201_ring *ring = container_of(to_delayed_work(work), struct sj201_ring, pattern_work);

	guard(mutex)(&ring->lock);
	if (!sj201_animated(ring))
		return;
	sj201_render(ring);
	schedule_delayed_work(&ring->pattern_work, msecs_to_jiffies(PATTERN_FRAME_MS));
}

static ssize_t pattern_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);

	guard(mutex)(&ring->lock);
	return sysfs_emit(buf, "%s\n", patterns[ring->pattern].name);
}

static ssize_t pattern_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);
	int pat;
	int ret;

	for (pat = 0; pat < PAT_COUNT; pat++)
		if (sysfs_streq(buf, patterns[pat].name))
			break;
	if (pat == PAT_COUNT)
		return -EINVAL;
	guard(mutex)(&ring->lock);
	if (pat != ring->pattern) {
		ring->pattern = pat;
		ring->pattern_start = ktime_get();
		memset(ring->aux, 0, sizeof(ring->aux));
		ring->rising = 0;
	}
	if (pat == PAT_OFF)
		sj201_clear(ring);
	ret = sj201_apply(ring);
	return ret ?: count;
}

static ssize_t patterns_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int len = 0;

	for (int i = 0; i < PAT_COUNT; i++)
		len += sysfs_emit_at(buf, len, "%s%s", i ? " " : "", patterns[i].name);
	return len + sysfs_emit_at(buf, len, "\n");
}

static int sj201_parse_rgb(const char *buf, size_t count, u32 *rgb)
{
	char tmp[16];
	char *s;

	if (count >= sizeof(tmp))
		return -EINVAL;
	memcpy(tmp, buf, count);
	tmp[count] = 0;
	s = strim(tmp);
	if (s[0] == '#')
		s++;
	else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		s += 2;
	if (strlen(s) != 6)
		return -EINVAL;
	for (int i = 0; i < 6; i++)
		if (!isxdigit(s[i]))
			return -EINVAL;
	return kstrtou32(s, 16, rgb);
}

static ssize_t pattern_color_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);

	guard(mutex)(&ring->lock);
	return sysfs_emit(buf, "%06x\n", ring->color);
}

static ssize_t pattern_color_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);
	u32 color;
	int ret;

	ret = sj201_parse_rgb(buf, count, &color);
	if (ret)
		return ret;
	guard(mutex)(&ring->lock);
	ring->color = color;
	ret = sj201_refresh(ring);
	return ret ?: count;
}

static ssize_t pattern_color2_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);

	guard(mutex)(&ring->lock);
	return sysfs_emit(buf, "%06x\n", ring->color2);
}

static ssize_t pattern_color2_store(struct device *dev, struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);
	u32 color;
	int ret;

	ret = sj201_parse_rgb(buf, count, &color);
	if (ret)
		return ret;
	guard(mutex)(&ring->lock);
	ring->color2 = color;
	ret = sj201_refresh(ring);
	return ret ?: count;
}

static ssize_t pattern_brightness_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);

	guard(mutex)(&ring->lock);
	return sysfs_emit(buf, "%u\n", ring->brightness);
}

static ssize_t pattern_brightness_store(struct device *dev, struct device_attribute *attr,
					const char *buf, size_t count)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);
	u32 brightness;
	int ret;

	ret = kstrtou32(buf, 10, &brightness);
	if (ret)
		return ret;
	if (brightness > 255)
		return -EINVAL;
	guard(mutex)(&ring->lock);
	ring->brightness = brightness;
	ret = sj201_refresh(ring);
	return ret ?: count;
}

static ssize_t pattern_value_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);

	guard(mutex)(&ring->lock);
	return sysfs_emit(buf, "%u\n", ring->value);
}

static ssize_t pattern_value_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);
	u32 value;
	int ret;

	ret = kstrtou32(buf, 10, &value);
	if (ret)
		return ret;
	if (value > 100)
		return -EINVAL;
	guard(mutex)(&ring->lock);
	ring->value = value;
	ret = sj201_refresh(ring);
	return ret ?: count;
}

static ssize_t pattern_period_ms_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);

	guard(mutex)(&ring->lock);
	return sysfs_emit(buf, "%u\n", ring->period_ms);
}

static ssize_t pattern_period_ms_store(struct device *dev, struct device_attribute *attr,
				       const char *buf, size_t count)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);
	u32 period;
	int ret;

	ret = kstrtou32(buf, 10, &period);
	if (ret)
		return ret;

	guard(mutex)(&ring->lock);
	ring->period_ms = clamp(period, PERIOD_MIN_MS, PERIOD_MAX_MS);
	ring->pattern_start = ktime_get();
	return count;
}

/*
 * Boot and shutdown stages. The units sj201-stage@.service write the boot
 * stages, the PHAL plugin writes ready. The ring shows each stage for at
 * least STAGE_HOLD_MS and only moves forward. A boot stage changes the ring
 * only while it still shows the boot pattern or a stage, so a late stage does
 * not hide a state that userspace set. The driver shows ready by itself
 * READY_AFTER_MS after multi-user.
 */
#define STAGE_HOLD_MS	1500
#define READY_AFTER_MS	60000

enum { STAGE_MULTI_USER = 4, STAGE_READY, STAGE_SHUTDOWN };

static const struct {
	const char *name;
	enum sj201_pattern pattern;
	u32 color, color2, value, period_ms;
} stages[] = {
	{ "local-fs", PAT_PROGRESS, 0x0040ff, 0x000010, 20, 1500 },
	{ "sysinit", PAT_PROGRESS, 0x0040ff, 0x000010, 40, 1500 },
	{ "basic", PAT_PROGRESS, 0x0040ff, 0x000010, 55, 1500 },
	{ "network-online", PAT_PROGRESS, 0x00c0c0, 0x000010, 75, 1500 },
	[STAGE_MULTI_USER] = { "multi-user", PAT_PROGRESS, 0x00c0c0, 0x000010, 90, 1500 },
	[STAGE_READY] = { "ready", PAT_PROGRESS, 0x00c000, 0x000010, 100, 1500 },
	[STAGE_SHUTDOWN] = { "shutdown", PAT_WIPE, 0xffa000, 0x000000, 0, 2000 },
};

static bool sj201_shows_boot(const struct sj201_ring *ring)
{
	return ring->pattern == PAT_PULSE || ring->pattern == PAT_BREATHE ||
	       ring->pattern == PAT_PROGRESS;
}

/* Called with ring->lock held. */
static void sj201_stage_request(struct sj201_ring *ring, int i)
{
	s64 wait_ms;

	if (i <= ring->stage_shown)
		return;
	ring->stage_req |= BIT(i);
	wait_ms = i == STAGE_SHUTDOWN ? 0 : ktime_ms_delta(ring->stage_hold_end, ktime_get());
	mod_delayed_work(system_wq, &ring->stage_work, msecs_to_jiffies(max_t(s64, wait_ms, 0)));
}

static void sj201_stage_frame(struct work_struct *work)
{
	struct sj201_ring *ring = container_of(to_delayed_work(work), struct sj201_ring, stage_work);
	int i;

	guard(mutex)(&ring->lock);
	if (!ring->stage_req)
		return;
	/* shutdown skips the queue, the boot stages show in order */
	i = ring->stage_req & BIT(STAGE_SHUTDOWN) ? STAGE_SHUTDOWN : __ffs(ring->stage_req);
	ring->stage_req &= ~GENMASK(i, 0);
	ring->stage_shown = i;
	if (i == STAGE_MULTI_USER)
		mod_delayed_work(system_wq, &ring->ready_work, msecs_to_jiffies(READY_AFTER_MS));
	if (i != STAGE_SHUTDOWN && !sj201_shows_boot(ring)) {
		/* userspace owns the ring: drop the boot stages */
		ring->stage_req = 0;
		return;
	}
	if (ring->pattern != stages[i].pattern) {
		ring->pattern = stages[i].pattern;
		ring->pattern_start = ktime_get();
	}
	ring->color = stages[i].color;
	ring->color2 = stages[i].color2;
	ring->value = stages[i].value;
	ring->period_ms = stages[i].period_ms;
	sj201_apply(ring);
	ring->stage_hold_end = ktime_add_ms(ktime_get(), STAGE_HOLD_MS);
	if (ring->stage_req)
		schedule_delayed_work(&ring->stage_work, msecs_to_jiffies(STAGE_HOLD_MS));
}

static void sj201_ready_timeout(struct work_struct *work)
{
	struct sj201_ring *ring = container_of(to_delayed_work(work), struct sj201_ring, ready_work);

	guard(mutex)(&ring->lock);
	sj201_stage_request(ring, STAGE_READY);
}

static ssize_t stage_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct sj201_ring *ring = dev_get_drvdata(dev);

	for (int i = 0; i < ARRAY_SIZE(stages); i++) {
		if (sysfs_streq(buf, stages[i].name)) {
			guard(mutex)(&ring->lock);
			sj201_stage_request(ring, i);
			return count;
		}
	}
	return -EINVAL;
}

static DEVICE_ATTR_RW(pattern);
static DEVICE_ATTR_WO(stage);
static DEVICE_ATTR_RO(patterns);
static DEVICE_ATTR_RW(pattern_color);
static DEVICE_ATTR_RW(pattern_color2);
static DEVICE_ATTR_RW(pattern_brightness);
static DEVICE_ATTR_RW(pattern_value);
static DEVICE_ATTR_RW(pattern_period_ms);

static struct attribute *sj201_attrs[] = {
	&dev_attr_pattern.attr,
	&dev_attr_patterns.attr,
	&dev_attr_pattern_color.attr,
	&dev_attr_pattern_color2.attr,
	&dev_attr_pattern_brightness.attr,
	&dev_attr_pattern_value.attr,
	&dev_attr_pattern_period_ms.attr,
	&dev_attr_stage.attr,
	NULL
};
ATTRIBUTE_GROUPS(sj201);

/* Stop the pattern and turn all LEDs off. */
static void sj201_blank(void *data)
{
	struct sj201_ring *ring = data;

	scoped_guard(mutex, &ring->lock) {
		ring->pattern = PAT_OFF;
		ring->stage_req = 0;
		ring->stage_shown = ARRAY_SIZE(stages);	/* ignore later stages */
	}
	cancel_delayed_work_sync(&ring->stage_work);
	cancel_delayed_work_sync(&ring->ready_work);
	cancel_delayed_work_sync(&ring->pattern_work);
	guard(mutex)(&ring->lock);
	sj201_clear(ring);
	ring->push(ring);
}

static void sj201_ring_init(struct sj201_ring *ring, int (*push)(struct sj201_ring *))
{
	ring->push = push;
	mutex_init(&ring->lock);
	INIT_DELAYED_WORK(&ring->pattern_work, sj201_pattern_frame);
	INIT_DELAYED_WORK(&ring->stage_work, sj201_stage_frame);
	INIT_DELAYED_WORK(&ring->ready_work, sj201_ready_timeout);
	ring->stage_shown = -1;
	ring->color = boot_color & 0xffffff;
	ring->brightness = 255;
	ring->period_ms = PERIOD_DEFAULT_MS;
}

/* Register the LED class devices, blank the ring first, and start the boot animation. */
static int sj201_ring_start(struct device *dev, struct sj201_ring *ring)
{
	int ret;

	for (int i = 0; i < NUM_LEDS; i++) {
		struct sj201_led *led = &ring->leds[i];
		struct led_classdev *cdev = &led->mc.led_cdev;

		led->ring = ring;
		led->sub[0] = (struct mc_subled){ .color_index = LED_COLOR_ID_RED, .channel = 0, .intensity = 255 };
		led->sub[1] = (struct mc_subled){ .color_index = LED_COLOR_ID_GREEN, .channel = 1, .intensity = 255 };
		led->sub[2] = (struct mc_subled){ .color_index = LED_COLOR_ID_BLUE, .channel = 2, .intensity = 255 };
		led->mc.subled_info = led->sub;
		led->mc.num_colors = 3;
		cdev->name = devm_kasprintf(dev, GFP_KERNEL, "sj201:rgb:%d", i);
		if (!cdev->name)
			return -ENOMEM;
		cdev->max_brightness = 255;
		cdev->brightness_set_blocking = sj201_brightness_set;
	}

	/* All LEDs off before userspace sees them. */
	scoped_guard(mutex, &ring->lock) {
		ret = ring->push(ring);
	}
	if (ret)
		return dev_err_probe(dev, ret, "cannot send the first frame\n");

	for (int i = 0; i < NUM_LEDS; i++) {
		ret = devm_led_classdev_multicolor_register_ext(dev, &ring->leds[i].mc, NULL);
		if (ret)
			return ret;
	}

	if (boot_animation) {
		scoped_guard(mutex, &ring->lock) {
			ring->pattern = PAT_BREATHE;
			ring->pattern_start = ktime_get();
			sj201_apply(ring);
		}
	}
	return 0;
}

static void sj201_pwm_shutdown(void *data)
{
	struct sj201_ring *ring = data;

	sj201_blank(ring);
	/* Idle low (SBIT1 = 0), serializer off; leave the fan's channel 2 bits alone. */
	guard(mutex)(&ring->lock);
	writel(readl(ring->base + PWM_CTL) & ~CTL_CH1_MASK, ring->base + PWM_CTL);
}

static int sj201_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct sj201_ring *ring;
	struct resource *res;
	struct clk *clk;
	unsigned long rate;
	int ret;

	ring = devm_kzalloc(dev, sizeof(*ring), GFP_KERNEL);
	if (!ring)
		return -ENOMEM;
	sj201_ring_init(ring, sj201_push_pwm);
	platform_set_drvdata(pdev, ring);

	/* No region request: pwm-bcm2835 may own the same block for the fan. */
	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;
	ring->base = devm_ioremap(dev, res->start, resource_size(res));
	if (!ring->base)
		return -ENOMEM;

	clk = devm_clk_get_enabled(dev, NULL);
	if (IS_ERR(clk))
		return dev_err_probe(dev, PTR_ERR(clk), "PWM clock\n");
	ret = clk_set_rate(clk, PWM_CLK_HZ);
	if (ret)
		return dev_err_probe(dev, ret, "cannot set PWM clock to %u Hz\n", PWM_CLK_HZ);
	rate = clk_get_rate(clk);
	if (abs((long)rate - PWM_CLK_HZ) > PWM_CLK_HZ / 50)
		return dev_err_probe(dev, -EINVAL, "PWM clock is %lu Hz, need %u\n",
				     rate, PWM_CLK_HZ);

	writel(0, ring->base + PWM_DMAC);
	writel(32, ring->base + PWM_RNG1);
	writel(STA_ERRORS, ring->base + PWM_STA);
	writel((readl(ring->base + PWM_CTL) & ~CTL_CH1_MASK) |
	       CTL_USEF1 | CTL_MODE1 | CTL_CLRF1 | CTL_PWEN1, ring->base + PWM_CTL);

	/* Runs after the LEDs are unregistered and before the clock is disabled. */
	ret = devm_add_action_or_reset(dev, sj201_pwm_shutdown, ring);
	if (ret)
		return ret;

	ret = sj201_ring_start(dev, ring);
	if (ret)
		return ret;
	dev_info(dev, "%d LEDs ready, PWM clock %lu Hz\n", NUM_LEDS, rate);
	return 0;
}

static const struct of_device_id sj201_of_match[] = {
	{ .compatible = "tigregotico,sj201-leds" },
	{ }
};
MODULE_DEVICE_TABLE(of, sj201_of_match);

static struct platform_driver sj201_driver = {
	.probe = sj201_probe,
	.driver = {
		.name = "leds-sj201",
		.of_match_table = sj201_of_match,
		.dev_groups = sj201_groups,
	},
};

/*
 * Rev 6: the controller at I2C address 0x04 takes one SMBus block write per
 * LED: command = LED index, data = R, G, B. Writes sleep, so push runs in
 * process context under ring->lock.
 */
#define FAN_CMD		101
/* Fan PWM per cooling state; the fan starts at about 30. */
static const u8 fan_levels[] = { 0, 80, 130, 190, 255 };

struct sj201_rev6 {
	struct sj201_ring ring;
	struct i2c_client *client;
	u32 sent[NUM_LEDS];	/* 0xRRGGBB last written, ~0 when unknown */
	unsigned long fan_state;
};

static int sj201_push_i2c(struct sj201_ring *ring)
{
	struct sj201_rev6 *rev6 = container_of(ring, struct sj201_rev6, ring);
	int ret = 0;

	for (int i = 0; i < NUM_LEDS; i++) {
		const struct mc_subled *s = ring->leds[i].sub;
		u8 rgb[3] = { s[0].brightness, s[1].brightness, s[2].brightness };
		u32 packed = rgb[0] << 16 | rgb[1] << 8 | rgb[2];
		int err;

		if (packed == rev6->sent[i])
			continue;
		err = i2c_smbus_write_i2c_block_data(rev6->client, i, sizeof(rgb), rgb);
		if (err) {
			dev_err_ratelimited(&rev6->client->dev, "LED %d write failed: %d\n", i, err);
			ret = ret ?: err;
			continue;
		}
		rev6->sent[i] = packed;
	}
	return ret;
}

static int sj201_fan_get_max_state(struct thermal_cooling_device *cdev, unsigned long *state)
{
	*state = ARRAY_SIZE(fan_levels) - 1;
	return 0;
}

static int sj201_fan_get_cur_state(struct thermal_cooling_device *cdev, unsigned long *state)
{
	struct sj201_rev6 *rev6 = cdev->devdata;

	guard(mutex)(&rev6->ring.lock);
	*state = rev6->fan_state;
	return 0;
}

static int sj201_fan_set_cur_state(struct thermal_cooling_device *cdev, unsigned long state)
{
	struct sj201_rev6 *rev6 = cdev->devdata;
	u8 level;
	int ret;

	if (state >= ARRAY_SIZE(fan_levels))
		return -EINVAL;
	level = fan_levels[state];
	guard(mutex)(&rev6->ring.lock);
	ret = i2c_smbus_write_i2c_block_data(rev6->client, FAN_CMD, 1, &level);
	if (ret)
		return ret;
	rev6->fan_state = state;
	/* Do not trust that the controller kept the LEDs: send the whole frame again. */
	memset(rev6->sent, 0xff, sizeof(rev6->sent));
	return rev6->ring.push(&rev6->ring);
}

static const struct thermal_cooling_device_ops sj201_fan_ops = {
	.get_max_state = sj201_fan_get_max_state,
	.get_cur_state = sj201_fan_get_cur_state,
	.set_cur_state = sj201_fan_set_cur_state,
};

/*
 * A reset of the XVF3510 can reset the LED controller too, so the ring
 * starts only after the XVF3510 driver booted the chip.
 */
static int sj201_wait_xvf(struct device *dev)
{
	struct device_node *np = of_parse_phandle(dev->of_node, "tigregotico,xvf", 0);
	struct device *xvf;
	bool ready;

	if (!np)
		return 0;
	xvf = bus_find_device_by_of_node(&spi_bus_type, np);
	of_node_put(np);
	ready = xvf && device_is_bound(xvf);
	put_device(xvf);
	return ready ? 0 : dev_err_probe(dev, -EPROBE_DEFER, "waiting for the XVF3510\n");
}

static void sj201_rev6_shutdown(struct i2c_client *client)
{
	sj201_blank(i2c_get_clientdata(client));
}

static int sj201_rev6_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct sj201_rev6 *rev6;
	struct thermal_cooling_device *fan;
	int ret;

	ret = sj201_wait_xvf(dev);
	if (ret)
		return ret;

	rev6 = devm_kzalloc(dev, sizeof(*rev6), GFP_KERNEL);
	if (!rev6)
		return -ENOMEM;
	rev6->client = client;
	memset(rev6->sent, 0xff, sizeof(rev6->sent));
	sj201_ring_init(&rev6->ring, sj201_push_i2c);
	i2c_set_clientdata(client, &rev6->ring);

	/* Runs after the LEDs are unregistered. */
	ret = devm_add_action_or_reset(dev, sj201_blank, &rev6->ring);
	if (ret)
		return ret;

	ret = sj201_ring_start(dev, &rev6->ring);
	if (ret)
		return ret;

	if (of_property_present(dev->of_node, "#cooling-cells")) {
		fan = devm_thermal_of_cooling_device_register(dev, dev->of_node, "sj201-fan",
							      rev6, &sj201_fan_ops);
		if (IS_ERR(fan))
			return dev_err_probe(dev, PTR_ERR(fan), "fan cooling device\n");
	}
	dev_info(dev, "%d LEDs ready on I2C address 0x%02x\n", NUM_LEDS, client->addr);
	return 0;
}

static const struct of_device_id sj201_rev6_of_match[] = {
	{ .compatible = "tigregotico,sj201-rev6-leds" },
	{ }
};
MODULE_DEVICE_TABLE(of, sj201_rev6_of_match);

static struct i2c_driver sj201_rev6_driver = {
	.probe = sj201_rev6_probe,
	.shutdown = sj201_rev6_shutdown,
	.driver = {
		.name = "leds-sj201-rev6",
		.of_match_table = sj201_rev6_of_match,
		.dev_groups = sj201_groups,
	},
};

static int __init sj201_init(void)
{
	int ret;

	ret = platform_driver_register(&sj201_driver);
	if (ret)
		return ret;
	ret = i2c_add_driver(&sj201_rev6_driver);
	if (ret)
		platform_driver_unregister(&sj201_driver);
	return ret;
}
module_init(sj201_init);

static void __exit sj201_exit(void)
{
	i2c_del_driver(&sj201_rev6_driver);
	platform_driver_unregister(&sj201_driver);
}
module_exit(sj201_exit);

MODULE_DESCRIPTION("Mycroft Mark II SJ201 LED ring: rev 10 WS2812 on BCM2711 PWM0, rev 6 over I2C");
MODULE_LICENSE("Dual MIT/GPL");
