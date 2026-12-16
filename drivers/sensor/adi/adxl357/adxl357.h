/*
 * Copyright (c) 2025 Loki Nano Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_DRIVERS_SENSOR_ADXL357_ADXL357_H_
#define ZEPHYR_DRIVERS_SENSOR_ADXL357_ADXL357_H_

#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/dt-bindings/sensor/adxl357.h>
#include <zephyr/sys/util.h>
#include <zephyr/types.h>

#define DT_DRV_COMPAT adi_adxl357

#if DT_ANY_INST_ON_BUS_STATUS_OKAY(i2c)
#include <zephyr/drivers/i2c.h>
#endif
#if DT_ANY_INST_ON_BUS_STATUS_OKAY(spi)
#include <zephyr/drivers/spi.h>
#endif

/* SPI/I2C access */
#define ADXL357_REG_WRITE      0x00U
#define ADXL357_REG_READ       0x01U
#define ADXL357_SPI_READ(reg)  (((reg & 0x3F) << 1) | ADXL357_REG_READ)
#define ADXL357_SPI_WRITE(reg) (((reg & 0x3F) << 1) | ADXL357_REG_WRITE)
#define ADXL357_I2C_REG(reg)   (reg & 0x3F)

/* One sample set: X/Y/Z, three bytes per axis. */
#define SAMPLE_SIZE 9
#define SAMPLE_NUM  0x60

/* Register map (ADXL357 data sheet, Table 16). */
#define ADXL357_DEVID_AD     0x00U
#define ADXL357_DEVID_MST    0x01U
#define ADXL357_PARTID       0x02U
#define ADXL357_REVID        0x03U
#define ADXL357_STATUS       0x04U
#define ADXL357_FIFO_ENTRIES 0x05U
#define ADXL357_TEMP2        0x06U
#define ADXL357_TEMP1        0x07U
#define ADXL357_XDATA3       0x08U
#define ADXL357_XDATA2       0x09U
#define ADXL357_XDATA1       0x0AU
#define ADXL357_YDATA3       0x0BU
#define ADXL357_YDATA2       0x0CU
#define ADXL357_YDATA1       0x0DU
#define ADXL357_ZDATA3       0x0EU
#define ADXL357_ZDATA2       0x0FU
#define ADXL357_ZDATA1       0x10U
#define ADXL357_FIFO_DATA    0x11U
#define ADXL357_OFFSET_X_H   0x1EU
#define ADXL357_OFFSET_X_L   0x1FU
#define ADXL357_OFFSET_Y_H   0x20U
#define ADXL357_OFFSET_Y_L   0x21U
#define ADXL357_OFFSET_Z_H   0x22U
#define ADXL357_OFFSET_Z_L   0x23U
#define ADXL357_ACT_EN       0x24U
#define ADXL357_ACT_THRESH_H 0x25U
#define ADXL357_ACT_THRESH_L 0x26U
#define ADXL357_ACT_COUNT    0x27U
#define ADXL357_FILTER       0x28U
#define ADXL357_FIFO_SAMPLES 0x29U
#define ADXL357_INT_MAP      0x2AU
#define ADXL357_SYNC         0x2BU
#define ADXL357_RANGE        0x2CU
#define ADXL357_POWER_CTL    0x2DU
#define ADXL357_SELF_TEST    0x2EU
#define ADXL357_RESET        0x2FU

/* Device ID values. */
#define ADXL357_PART_ID  0xEDU
#define ADXL357B_PART_ID 0xE9U

/* STATUS register (0x04). */
#define ADXL357_STATUS_DATA_RDY     BIT(0)
#define ADXL357_STATUS_FIFO_FULL    BIT(1)
#define ADXL357_STATUS_FIFO_OVERRUN BIT(2)
#define ADXL357_STATUS_AGC_ACT      BIT(3)
#define ADXL357_STATUS_NVM_BUSY     BIT(4)

/* FILTER register (0x28). */
#define ADXL357_ODR_LPF_MSK    GENMASK(3, 0)
#define ADXL357_HPF_CORNER_MSK GENMASK(6, 4)

/* INT_MAP register (0x2A). */
#define ADXL357_INT_MAP_FIFO_OVA_MSK (BIT(6) | BIT(2))
#define ADXL357_INT_MAP_FIFO_THS_MSK (BIT(5) | BIT(1))
#define ADXL357_INT_MAP_FIFO_TGR_MSK (ADXL357_INT_MAP_FIFO_OVA_MSK | ADXL357_INT_MAP_FIFO_THS_MSK)

/* POWER_CTL register (0x2D). */
#define ADXL357_DRDY_OFF_SHIFT 2U
#define ADXL357_DRDY_OFF_MASK  0x04U
#define ADXL357_DRDY_OFF_YES   0x04U
#define ADXL357_DRDY_OFF_NO    0x00U

#define ADXL357_BUS_I2C 0
#define ADXL357_BUS_SPI 1

/* 24-bit sign-extension helper for the 20-bit accelerometer data. */
#define ADXL357_COMPLEMENT 0xff000000U

/* ODR settings (FILTER register, bits [3:0]). */
enum adxl357_odr {
	ADXL357_ODR_4000HZ = ADXL357_DT_ODR_LPF_4000HZ,
	ADXL357_ODR_2000HZ = ADXL357_DT_ODR_LPF_2000HZ,
	ADXL357_ODR_1000HZ = ADXL357_DT_ODR_LPF_1000HZ,
	ADXL357_ODR_500HZ = ADXL357_DT_ODR_LPF_500HZ,
	ADXL357_ODR_250HZ = ADXL357_DT_ODR_LPF_250HZ,
	ADXL357_ODR_125HZ = ADXL357_DT_ODR_LPF_125HZ,
	ADXL357_ODR_62p5HZ = ADXL357_DT_ODR_LPF_62p5HZ,
	ADXL357_ODR_31p25HZ = ADXL357_DT_ODR_LPF_31p25HZ,
	ADXL357_ODR_15p625HZ = ADXL357_DT_ODR_LPF_15p625HZ,
	ADXL357_ODR_7p8125HZ = ADXL357_DT_ODR_LPF_7p8125HZ,
	ADXL357_ODR_3p906HZ = ADXL357_DT_ODR_LPF_3p906HZ,
	ADXL357_ODR_INVALID_HZ
};

struct adxl357_fifo_config {
	uint8_t fifo_ovs_trigger;
	uint8_t fifo_ths_trigger;
	uint16_t fifo_samples;
};

struct adxl357_dev_data {
	struct {
		int32_t x;
		int32_t y;
		int32_t z;
	} samples;
	struct adxl357_fifo_config fifo_config;
	uint8_t selected_range;
	enum adxl357_odr odr;
};

struct adxl357_sample {
	uint8_t selected_range;
	int32_t x;
	int32_t y;
	int32_t z;
};

union adxl357_bus {
#if DT_ANY_INST_ON_BUS_STATUS_OKAY(i2c)
	struct i2c_dt_spec i2c;
#endif
#if DT_ANY_INST_ON_BUS_STATUS_OKAY(spi)
	struct spi_dt_spec spi;
#endif
};

typedef bool (*adxl357_bus_is_ready_fn)(const union adxl357_bus *bus);
typedef int (*adxl357_reg_access_fn)(const struct device *dev, uint8_t cmd, uint8_t reg_addr,
				     uint8_t *data, size_t length);

struct adxl357_dev_config {
	const union adxl357_bus bus;
	adxl357_bus_is_ready_fn bus_is_ready;
	adxl357_reg_access_fn reg_access;
	enum adxl357_odr odr;
	uint8_t hpf_corner;
	uint8_t range;
	struct adxl357_fifo_config fifo_config;
	uint8_t bus_type;
};

#endif /* ZEPHYR_DRIVERS_SENSOR_ADXL357_ADXL357_H_ */
