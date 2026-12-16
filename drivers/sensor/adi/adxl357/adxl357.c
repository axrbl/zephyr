/*
 * Copyright (c) 2020 Antmicro <www.antmicro.com>
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT adi_adxl357

#include <stdint.h>

#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>

#include "adxl357.h"

LOG_MODULE_REGISTER(ADXL357, CONFIG_SENSOR_LOG_LEVEL);

#if DT_ANY_INST_ON_BUS_STATUS_OKAY(i2c)
static bool adxl357_bus_is_ready_i2c(const union adxl357_bus *bus)
{
	return device_is_ready(bus->i2c.bus);
}

static int adxl357_reg_access_i2c(const struct device *dev, uint8_t cmd, uint8_t reg_addr,
				  uint8_t *data, size_t length)
{
	const struct adxl357_dev_config *cfg = dev->config;

	if (cmd != ADXL357_REG_WRITE) {
		return i2c_burst_read_dt(&cfg->bus.i2c, reg_addr, data, length);
	}

	return i2c_burst_write_dt(&cfg->bus.i2c, reg_addr, data, length);
}
#endif /* DT_ANY_INST_ON_BUS_STATUS_OKAY(i2c) */

#if DT_ANY_INST_ON_BUS_STATUS_OKAY(spi)
static bool adxl357_bus_is_ready_spi(const union adxl357_bus *bus)
{
	return spi_is_ready_dt(&bus->spi);
}

static int adxl357_reg_access_spi(const struct device *dev, uint8_t cmd, uint8_t reg_addr,
				  uint8_t *data, size_t length)
{
	const struct adxl357_dev_config *cfg = dev->config;
	uint8_t access = (cmd == ADXL357_REG_WRITE) ? ADXL357_SPI_WRITE(reg_addr)
						    : ADXL357_SPI_READ(reg_addr);
	const struct spi_buf buf[2] = {{.buf = &access, .len = 1}, {.buf = data, .len = length}};
	const struct spi_buf_set rx = {.buffers = buf, .count = ARRAY_SIZE(buf)};
	struct spi_buf_set tx = {
		.buffers = buf,
		.count = 2,
	};

	if (cmd != ADXL357_REG_WRITE) {
		tx.count = 1;
		return spi_transceive_dt(&cfg->bus.spi, &tx, &rx);
	}

	return spi_write_dt(&cfg->bus.spi, &tx);
}
#endif /* DT_ANY_INST_ON_BUS_STATUS_OKAY(spi) */

static inline int32_t adxl357_axis_data_raw20(uint8_t msb, uint8_t mid, uint8_t lsb)
{
	return (int32_t)((((msb << 16) | (mid << 8) | lsb) << 8) >> 12);
}

static int adxl357_reg_access(const struct device *dev, uint8_t cmd, uint8_t addr, uint8_t *data,
			      size_t len)
{
	const struct adxl357_dev_config *cfg = dev->config;

	return cfg->reg_access(dev, cmd, addr, data, len);
}

static int adxl357_reg_write(const struct device *dev, uint8_t addr, uint8_t *data, uint8_t len)
{
	return adxl357_reg_access(dev, ADXL357_REG_WRITE, addr, data, len);
}

static int adxl357_reg_read(const struct device *dev, uint8_t addr, uint8_t *data, uint8_t len)
{
	return adxl357_reg_access(dev, ADXL357_REG_READ, addr, data, len);
}

static int adxl357_reg_write_byte(const struct device *dev, uint8_t addr, uint8_t val)
{
	return adxl357_reg_write(dev, addr, &val, 1);
}

static int adxl357_reg_read_byte(const struct device *dev, uint8_t addr, uint8_t *buf)
{
	return adxl357_reg_read(dev, addr, buf, 1);
}

static int adxl357_reg_write_mask(const struct device *dev, uint8_t reg_addr, uint8_t mask,
				  uint8_t data)
{
	int ret;
	uint8_t tmp;

	ret = adxl357_reg_read_byte(dev, reg_addr, &tmp);
	if (ret != 0) {
		return ret;
	}

	tmp = (tmp & ~mask) | (data & mask);

	return adxl357_reg_write_byte(dev, reg_addr, tmp);
}

static inline bool adxl357_bus_is_ready(const struct device *dev)
{
	const struct adxl357_dev_config *cfg = dev->config;

	return cfg->bus_is_ready(&cfg->bus);
}

static int adxl357_get_status(const struct device *dev, uint8_t *status, uint16_t *fifo_entries)
{
	uint8_t fifo_entries_raw;
	int ret;

	ret = adxl357_reg_read_byte(dev, ADXL357_STATUS, status);
	if (ret != 0) {
		return ret;
	}

	if (fifo_entries == NULL) {
		return 0;
	}

	ret = adxl357_reg_read_byte(dev, ADXL357_FIFO_ENTRIES, &fifo_entries_raw);
	if (ret != 0) {
		return ret;
	}

	*fifo_entries = fifo_entries_raw & 0x3F;

	return 0;
}

static int adxl357_configure_fifo(const struct device *dev, const struct adxl357_fifo_config *conf)
{
	struct adxl357_dev_data *data = dev->data;
	uint8_t fifo_trigger;
	int ret;

	if (conf->fifo_samples > SAMPLE_NUM) {
		return -EINVAL;
	}

	ret = adxl357_reg_write_byte(dev, ADXL357_FIFO_SAMPLES, conf->fifo_samples);
	if (ret != 0) {
		return ret;
	}

	fifo_trigger = conf->fifo_ovs_trigger | conf->fifo_ths_trigger;
	ret = adxl357_reg_write_mask(dev, ADXL357_INT_MAP, ADXL357_INT_MAP_FIFO_TGR_MSK,
				     fifo_trigger);
	if (ret != 0) {
		return ret;
	}

	data->fifo_config = *conf;

	return 0;
}

static int adxl357_set_odr(const struct device *dev, enum adxl357_odr odr)
{
	const struct adxl357_dev_config *cfg = dev->config;
	uint8_t filter = (cfg->hpf_corner << 4) | (uint8_t)odr;

	return adxl357_reg_write_mask(dev, ADXL357_FILTER,
				      ADXL357_ODR_LPF_MSK | ADXL357_HPF_CORNER_MSK, filter);
}

static int adxl357_attr_set_odr(const struct device *dev, enum sensor_channel chan,
				enum sensor_attribute attr, const struct sensor_value *val)
{
	enum adxl357_odr odr;
	struct adxl357_dev_data *data = dev->data;
	int ret;

	ARG_UNUSED(chan);
	ARG_UNUSED(attr);

	switch (val->val1) {
	case 4:
		odr = ADXL357_ODR_3p906HZ;
		break;
	case 8:
		odr = ADXL357_ODR_7p8125HZ;
		break;
	case 16:
		odr = ADXL357_ODR_15p625HZ;
		break;
	case 31:
		odr = ADXL357_ODR_31p25HZ;
		break;
	case 63:
		odr = ADXL357_ODR_62p5HZ;
		break;
	case 125:
		odr = ADXL357_ODR_125HZ;
		break;
	case 250:
		odr = ADXL357_ODR_250HZ;
		break;
	case 500:
		odr = ADXL357_ODR_500HZ;
		break;
	case 1000:
		odr = ADXL357_ODR_1000HZ;
		break;
	case 2000:
		odr = ADXL357_ODR_2000HZ;
		break;
	case 4000:
		odr = ADXL357_ODR_4000HZ;
		break;
	default:
		return -EINVAL;
	}

	ret = adxl357_set_odr(dev, odr);
	if (ret == 0) {
		data->odr = odr;
	}

	return ret;
}

static int adxl357_attr_set(const struct device *dev, enum sensor_channel chan,
			    enum sensor_attribute attr, const struct sensor_value *val)
{
	switch (attr) {
	case SENSOR_ATTR_SAMPLING_FREQUENCY:
		return adxl357_attr_set_odr(dev, chan, attr, val);
	default:
		return -ENOTSUP;
	}
}

static int adxl357_read_sample(const struct device *dev, struct adxl357_sample *sample)
{
	struct adxl357_dev_data *data = dev->data;
	uint8_t axis_data[SAMPLE_SIZE];
	uint8_t status;
	int ret;

	do {
		ret = adxl357_get_status(dev, &status, NULL);
		if (ret != 0) {
			return ret;
		}
	} while ((status & ADXL357_STATUS_DATA_RDY) == 0U);

	ret = adxl357_reg_read(dev, ADXL357_XDATA3, axis_data, SAMPLE_SIZE);
	if (ret != 0) {
		LOG_ERR("Samples read failed with rc=%d", ret);
		return ret;
	}

	sample->x = adxl357_axis_data_raw20(axis_data[0], axis_data[1], axis_data[2]);
	sample->y = adxl357_axis_data_raw20(axis_data[3], axis_data[4], axis_data[5]);
	sample->z = adxl357_axis_data_raw20(axis_data[6], axis_data[7], axis_data[8]);
	sample->selected_range = data->selected_range;

	return 0;
}

static int adxl357_accel_convert(struct sensor_value *val, int32_t sample, uint8_t range)
{
	uint32_t sensitivity;

	switch (range) {
	case ADXL357_DT_RANGE_10G:
		sensitivity = 51200U;
		break;
	case ADXL357_DT_RANGE_20G:
		sensitivity = 25600U;
		break;
	case ADXL357_DT_RANGE_40G:
		sensitivity = 12800U;
		break;
	default:
		return -EINVAL;
	}

	sensor_value_from_micro(val, ((int64_t)sample * SENSOR_G) / sensitivity);

	return 0;
}

static int adxl357_sample_fetch(const struct device *dev, enum sensor_channel chan)
{
	struct adxl357_dev_data *data = dev->data;
	struct adxl357_sample sample;
	int ret;

	ARG_UNUSED(chan);

	ret = adxl357_read_sample(dev, &sample);
	if (ret != 0) {
		LOG_ERR("Failed to fetch sample rc=%d", ret);
		return ret;
	}

	data->samples.x = sample.x;
	data->samples.y = sample.y;
	data->samples.z = sample.z;

	return 0;
}

static int adxl357_channel_get(const struct device *dev, enum sensor_channel chan,
			       struct sensor_value *val)
{
	struct adxl357_dev_data *data = dev->data;
	int ret;

	switch (chan) {
	case SENSOR_CHAN_ACCEL_X:
		return adxl357_accel_convert(val, data->samples.x, data->selected_range);
	case SENSOR_CHAN_ACCEL_Y:
		return adxl357_accel_convert(val, data->samples.y, data->selected_range);
	case SENSOR_CHAN_ACCEL_Z:
		return adxl357_accel_convert(val, data->samples.z, data->selected_range);
	case SENSOR_CHAN_ACCEL_XYZ:
		ret = adxl357_accel_convert(val, data->samples.x, data->selected_range);
		if (ret != 0) {
			return ret;
		}
		ret = adxl357_accel_convert(val + 1, data->samples.y, data->selected_range);
		if (ret != 0) {
			return ret;
		}
		return adxl357_accel_convert(val + 2, data->samples.z, data->selected_range);
	default:
		return -ENOTSUP;
	}
}

static DEVICE_API(sensor, adxl357_api_funcs) = {
	.attr_set = adxl357_attr_set,
	.sample_fetch = adxl357_sample_fetch,
	.channel_get = adxl357_channel_get,
};

static int adxl357_init(const struct device *dev)
{
	const struct adxl357_dev_config *cfg = dev->config;
	struct adxl357_dev_data *data = dev->data;
	uint8_t part_id;
	int rc;

	if (!adxl357_bus_is_ready(dev)) {
		LOG_ERR("bus not ready");
		return -ENODEV;
	}

	rc = adxl357_reg_read_byte(dev, ADXL357_PARTID, &part_id);
	if ((rc != 0) || ((part_id != ADXL357_PART_ID) && (part_id != ADXL357B_PART_ID))) {
		LOG_ERR("Read PART ID<0x%x> failed: %d", part_id, rc);
		return -ENODEV;
	}

	rc = adxl357_reg_write_mask(dev, ADXL357_RANGE, GENMASK(1, 0), cfg->range);
	if (rc != 0) {
		return rc;
	}
	data->selected_range = cfg->range;

	rc = adxl357_configure_fifo(dev, &cfg->fifo_config);
	if (rc != 0) {
		return rc;
	}

	rc = adxl357_set_odr(dev, cfg->odr);
	if (rc != 0) {
		LOG_ERR("Enable measure bit failed: %d", rc);
		return rc;
	}

	rc = adxl357_reg_write_byte(dev, ADXL357_POWER_CTL, 0);
	if (rc != 0) {
		LOG_ERR("Enable measure bit failed: %d", rc);
	}

	return rc;
}

#define ADXL357_CONFIG(inst)                                                                       \
	.odr = DT_INST_PROP(inst, odr), .hpf_corner = DT_INST_PROP(inst, hpf_corner),              \
	.range = DT_INST_PROP(inst, range),                                                        \
	.fifo_config = {                                                                           \
		.fifo_samples = DT_INST_PROP_OR(inst, fifo_watermark, 36),                         \
		.fifo_ths_trigger = DT_INST_PROP_OR(inst, int_map_fifo_ths,                        \
						    ADXL357_DT_INT_MAP(FIFO_THS, INT1)),           \
		.fifo_ovs_trigger = DT_INST_PROP_OR(inst, int_map_fifo_ovr, 0),                    \
	},

#define ADXL357_CONFIG_SPI(inst)                                                                   \
	{.bus = {.spi = SPI_DT_SPEC_INST_GET(inst, SPI_WORD_SET(8) | SPI_TRANSFER_MSB)},           \
	 .bus_is_ready = adxl357_bus_is_ready_spi,                                                 \
	 .reg_access = adxl357_reg_access_spi,                                                     \
	 .bus_type = ADXL357_BUS_SPI,                                                              \
	 ADXL357_CONFIG(inst)}

#define ADXL357_CONFIG_I2C(inst)                                                                   \
	{.bus = {.i2c = I2C_DT_SPEC_INST_GET(inst)},                                               \
	 .bus_is_ready = adxl357_bus_is_ready_i2c,                                                 \
	 .reg_access = adxl357_reg_access_i2c,                                                     \
	 .bus_type = ADXL357_BUS_I2C,                                                              \
	 ADXL357_CONFIG(inst)}

/* clang-format off */
#define ADXL357_DEFINE(inst)                                                                       \
	BUILD_ASSERT(COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, fifo_watermark),                      \
				 ((DT_INST_PROP(inst, fifo_watermark) > 0) &&                      \
				  (DT_INST_PROP(inst, fifo_watermark) <= SAMPLE_NUM)),             \
				 (true)),           \
			       "fifo-watermark must be between 1 and 96");                         \
	static struct adxl357_dev_data adxl357_data_##inst;                                        \
	static const struct adxl357_dev_config adxl357_config_##inst =                             \
		COND_CODE_1(DT_INST_ON_BUS(inst, spi), (ADXL357_CONFIG_SPI(inst)),                 \
			    (ADXL357_CONFIG_I2C(inst)));                                           \
	SENSOR_DEVICE_DT_INST_DEFINE(inst, adxl357_init, NULL, &adxl357_data_##inst,               \
				     &adxl357_config_##inst, POST_KERNEL,                          \
				     CONFIG_SENSOR_INIT_PRIORITY, &adxl357_api_funcs);

DT_INST_FOREACH_STATUS_OKAY(ADXL357_DEFINE)
/* clang-format on */
