// SPDX-License-Identifier: GPL-2.0 OR MIT
/*
 * Mycroft Mark II SJ201 audio: XVF3510 boot over SPI and the TAS5806 amplifier.
 *
 * XVF3510: the chip has no flash. At probe the driver turns on its power and
 * 24.576 MHz master clock, holds BOOT_SEL high over a reset pulse so that the
 * chip boots as an SPI slave, and sends the firmware image. The chip reads
 * each byte LSB first and the BCM2835 SPI block sends MSB first, so the
 * driver reverses the bits of each byte. After the image, BOOT_SEL goes back
 * to an input. The driver then registers the I2S DAI of the chip, so the
 * sound card can bind only after the chip runs.
 *
 * TAS5806: the XVF3510 sends the playback I2S to the amplifier. The amplifier
 * probe waits until the XVF3510 is bound, then sets 32-bit input, the default
 * volume and the play state. It is an auxiliary component of the card and
 * gives the card its "Master Playback Volume" control.
 */
#include <linux/bitrev.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>
#include <sound/soc.h>
#include <sound/tlv.h>

#define XVF_MCLK_HZ		24576000
#define XVF_BLOCK		4096
#define XVF_FIRST_BLOCK_MS	100	/* the chip restarts its PLL after the first block */
#define XVF_FIRMWARE		"sj201/app_xvf3510_int_spi_boot_v4_2_0.bin"

#define TAS_RESET		0x01
#define TAS_DEVICE_CTRL2	0x03
#define TAS_SAP_CTRL1		0x33
#define TAS_SDOUT_SEL		0x30
#define TAS_DIG_VOL		0x4c
#define TAS_FAULT_CLEAR		0x78
#define TAS_BQ_WR_CTRL1		0x5c

#define TAS_DEEP_SLEEP		0x00
#define TAS_HIZ			0x02
#define TAS_PLAY		0x03

/* DIG_VOL: 0x30 is 0 dB, each step is -0.5 dB, 0xff is mute. */
#define TAS_VOL_0DB		0x30
#define TAS_VOL_MIN		0xfe	/* -103 dB */
#define TAS_VOL_STEPS		(TAS_VOL_MIN - TAS_VOL_0DB)
#define TAS_VOL_DEFAULT		0x64	/* -26 dB */

static int xvf_send(struct spi_device *spi, const struct firmware *fw)
{
	u8 *buf __free(kfree) = kmalloc(XVF_BLOCK, GFP_KERNEL);

	if (!buf)
		return -ENOMEM;
	for (size_t off = 0; off < fw->size; off += XVF_BLOCK) {
		size_t len = min_t(size_t, XVF_BLOCK, fw->size - off);
		int ret;

		for (size_t i = 0; i < len; i++)
			buf[i] = bitrev8(fw->data[off + i]);
		ret = spi_write(spi, buf, len);
		if (ret)
			return ret;
		if (!off)
			msleep(XVF_FIRST_BLOCK_MS);
		else
			usleep_range(1000, 1500);
	}
	return 0;
}

/*
 * XVF3510-INT v4.2: I2S slave, 48 kHz, 32-bit, 2 channels in both directions.
 * Capture channel 0 is the ASR output, channel 1 the communications output.
 * Playback is the AEC reference; the chip passes it on to the amplifier.
 */
#define XVF_STREAM(name) { \
	.stream_name = name, \
	.channels_min = 2, \
	.channels_max = 2, \
	.rates = SNDRV_PCM_RATE_48000, \
	.formats = SNDRV_PCM_FMTBIT_S32_LE, \
}

static const struct snd_soc_dai_driver xvf_dai = {
	.name = "xvf3510",
	.playback = XVF_STREAM("Playback"),
	.capture = XVF_STREAM("Capture"),
	.symmetric_rate = 1,
};

static const struct snd_soc_component_driver xvf_component = {
	.name = "sj201-xvf3510",
};

static int xvf_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	const char *name = XVF_FIRMWARE;
	const struct firmware *fw;
	struct gpio_desc *power, *reset, *boot_sel;
	struct clk *mclk;
	int ret;

	of_property_read_string(dev->of_node, "firmware-name", &name);

	mclk = devm_clk_get_enabled(dev, "mclk");
	if (IS_ERR(mclk))
		return dev_err_probe(dev, PTR_ERR(mclk), "master clock\n");
	ret = clk_set_rate(mclk, XVF_MCLK_HZ);
	if (ret)
		return dev_err_probe(dev, ret, "cannot set the master clock\n");

	power = devm_gpiod_get(dev, "power", GPIOD_OUT_HIGH);
	if (IS_ERR(power))
		return dev_err_probe(dev, PTR_ERR(power), "power GPIO\n");
	reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(reset))
		return dev_err_probe(dev, PTR_ERR(reset), "reset GPIO\n");
	boot_sel = devm_gpiod_get(dev, "boot-sel", GPIOD_IN);
	if (IS_ERR(boot_sel))
		return dev_err_probe(dev, PTR_ERR(boot_sel), "boot-sel GPIO\n");

	ret = request_firmware(&fw, name, dev);
	if (ret)
		return dev_err_probe(dev, ret, "firmware %s\n", name);

	/* Reset is active low in the device tree: 1 holds the chip in reset. */
	gpiod_direction_output(boot_sel, 1);
	usleep_range(1000, 1500);
	gpiod_set_value_cansleep(reset, 0);
	usleep_range(1000, 1500);
	ret = xvf_send(spi, fw);
	gpiod_direction_input(boot_sel);
	if (ret) {
		release_firmware(fw);
		return dev_err_probe(dev, ret, "cannot send the firmware\n");
	}
	dev_info(dev, "booted %s (%zu bytes)\n", name, fw->size);
	release_firmware(fw);

	return devm_snd_soc_register_component(dev, &xvf_component,
					       (struct snd_soc_dai_driver *)&xvf_dai, 1);
}

static const struct of_device_id xvf_of_match[] = {
	{ .compatible = "tigregotico,sj201-xvf3510" },
	{ }
};
MODULE_DEVICE_TABLE(of, xvf_of_match);

static const struct spi_device_id xvf_spi_ids[] = {
	{ "sj201-xvf3510" },
	{ }
};
MODULE_DEVICE_TABLE(spi, xvf_spi_ids);

static struct spi_driver xvf_driver = {
	.probe = xvf_probe,
	.id_table = xvf_spi_ids,
	.driver = {
		.name = "sj201-xvf3510",
		.of_match_table = xvf_of_match,
	},
};

/* The amplifier gets its I2S clocks from the XVF3510, so it starts after it. */
static int tas_wait_xvf(struct device *dev)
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

struct tas {
	struct i2c_client *client;
	u8 vol;		/* DIG_VOL register value */
};

static const struct {
	u8 reg, val;
} tas_init_seq[] = {
	{ TAS_RESET, 0x11 },		/* reset the registers and the DSP */
	{ TAS_FAULT_CLEAR, 0x80 },
	{ TAS_RESET, 0x00 },
	{ TAS_FAULT_CLEAR, 0x00 },
	{ TAS_SAP_CTRL1, 0x03 },	/* 32-bit I2S */
	{ TAS_SDOUT_SEL, 0x01 },	/* SDOUT is the DSP input */
	{ TAS_DEVICE_CTRL2, TAS_DEEP_SLEEP },
	{ TAS_DEVICE_CTRL2, TAS_HIZ },
	{ TAS_BQ_WR_CTRL1, 0x01 },
};

static int tas_write(struct tas *tas, u8 reg, u8 val)
{
	int ret = i2c_smbus_write_byte_data(tas->client, reg, val);

	if (ret)
		dev_err(&tas->client->dev, "write 0x%02x to register 0x%02x: %d\n", val, reg, ret);
	return ret;
}

static int tas_vol_info(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *uinfo)
{
	uinfo->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	uinfo->count = 1;
	uinfo->value.integer.min = 0;
	uinfo->value.integer.max = TAS_VOL_STEPS;
	return 0;
}

static int tas_vol_get(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
{
	struct tas *tas = snd_soc_component_get_drvdata(snd_kcontrol_chip(kcontrol));

	ucontrol->value.integer.value[0] = TAS_VOL_MIN - tas->vol;
	return 0;
}

static int tas_vol_put(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
{
	struct tas *tas = snd_soc_component_get_drvdata(snd_kcontrol_chip(kcontrol));
	long v = ucontrol->value.integer.value[0];
	int ret;

	if (v < 0 || v > TAS_VOL_STEPS)
		return -EINVAL;
	if (TAS_VOL_MIN - v == tas->vol)
		return 0;
	ret = tas_write(tas, TAS_DIG_VOL, TAS_VOL_MIN - v);
	if (ret)
		return ret;
	tas->vol = TAS_VOL_MIN - v;
	return 1;
}

/* Control 0 is -103 dB and mutes; the maximum is 0 dB. */
static const DECLARE_TLV_DB_SCALE(tas_vol_tlv, -10300, 50, 1);

static const struct snd_kcontrol_new tas_controls[] = {
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Master Playback Volume",
		.access = SNDRV_CTL_ELEM_ACCESS_READWRITE | SNDRV_CTL_ELEM_ACCESS_TLV_READ,
		.tlv.p = tas_vol_tlv,
		.info = tas_vol_info,
		.get = tas_vol_get,
		.put = tas_vol_put,
	},
};

static const struct snd_soc_component_driver tas_component = {
	.name = "sj201-tas5806",
	.controls = tas_controls,
	.num_controls = ARRAY_SIZE(tas_controls),
};

static int tas_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct tas *tas;
	int ret;

	ret = tas_wait_xvf(dev);
	if (ret)
		return ret;

	tas = devm_kzalloc(dev, sizeof(*tas), GFP_KERNEL);
	if (!tas)
		return -ENOMEM;
	tas->client = client;
	tas->vol = TAS_VOL_DEFAULT;
	i2c_set_clientdata(client, tas);

	for (int i = 0; i < ARRAY_SIZE(tas_init_seq); i++) {
		ret = tas_write(tas, tas_init_seq[i].reg, tas_init_seq[i].val);
		if (ret)
			return dev_err_probe(dev, ret, "init\n");
		/* the register reset and the state changes need time to settle */
		msleep(10);
	}
	ret = tas_write(tas, TAS_DIG_VOL, tas->vol) ?: tas_write(tas, TAS_DEVICE_CTRL2, TAS_PLAY);
	if (ret)
		return dev_err_probe(dev, ret, "start\n");

	return devm_snd_soc_register_component(dev, &tas_component, NULL, 0);
}

static void tas_shutdown(struct i2c_client *client)
{
	struct tas *tas = i2c_get_clientdata(client);

	if (tas)
		tas_write(tas, TAS_DEVICE_CTRL2, TAS_DEEP_SLEEP);
}

static const struct of_device_id tas_of_match[] = {
	{ .compatible = "tigregotico,sj201-tas5806" },
	{ }
};
MODULE_DEVICE_TABLE(of, tas_of_match);

static const struct i2c_device_id tas_i2c_ids[] = {
	{ "sj201-tas5806" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, tas_i2c_ids);

static struct i2c_driver tas_driver = {
	.probe = tas_probe,
	.shutdown = tas_shutdown,
	.id_table = tas_i2c_ids,
	.driver = {
		.name = "sj201-tas5806",
		.of_match_table = tas_of_match,
	},
};

static int __init sj201_audio_init(void)
{
	int ret = spi_register_driver(&xvf_driver);

	if (ret)
		return ret;
	ret = i2c_add_driver(&tas_driver);
	if (ret)
		spi_unregister_driver(&xvf_driver);
	return ret;
}
module_init(sj201_audio_init);

static void __exit sj201_audio_exit(void)
{
	i2c_del_driver(&tas_driver);
	spi_unregister_driver(&xvf_driver);
}
module_exit(sj201_audio_exit);

MODULE_DESCRIPTION("Mycroft Mark II SJ201: XVF3510 SPI boot and TAS5806 amplifier");
MODULE_FIRMWARE(XVF_FIRMWARE);
MODULE_LICENSE("Dual MIT/GPL");
