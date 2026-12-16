/*
 * Copyright (c) 2025 Loki Nano Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief ADXL357 Device Tree Bindings
 *
 * This file defines constants for use in Devicetree source files (.dts) and
 * driver code for the Analog Devices ADXL356/ADXL357/ADXL357B accelerometers.
 *
 * Register definitions and bit fields are based on:
 * @ref ADXL356/ADXL357/ADXL357B Data Sheet Rev. D
 */

#ifndef ZEPHYR_INCLUDE_DT_BINDINGS_ADI_ADX357_H_
#define ZEPHYR_INCLUDE_DT_BINDINGS_ADI_ADX357_H_

/* clang-format off */
/**
 * @brief ADXL357 DT Options
 * @defgroup adxl357_dts_options ADXL357 DTS Options
 * @ingroup sensor_interfaces
 * @ref adxl356-357-357b data sheet Rev. D - page 41
 *      - Table 16. ADXL357/ADXL357B Register Map
 * @{
 */

/**
 * @name ADXL357 Output Data Rate (ODR) and Low-Pass Filter Settings
 *
 * ODR_LPF - Output Data Rate and Low-Pass Filter Settings
 * Register: FILTER (@0x28), bits [3:0] = FILTER_SETTINGS[3:0]
 * LPF Corner = ODR / 4
 * @ref Table 46. ODR and LPF Corner Frequency Settings (p48)
 */
/** @{ */
#define ADXL357_DT_ODR_LPF_4000HZ		0x00 /**< 4000.000 Hz ODR, 1000.000 Hz LPF */
#define ADXL357_DT_ODR_LPF_2000HZ		0x01 /**< 2000.000 Hz ODR,  500.000 Hz LPF */
#define ADXL357_DT_ODR_LPF_1000HZ		0x02 /**< 1000.000 Hz ODR,  250.000 Hz LPF */
#define ADXL357_DT_ODR_LPF_500HZ		0x03 /**<  500.000 Hz ODR,  125.000 Hz LPF */
#define ADXL357_DT_ODR_LPF_250HZ		0x04 /**<  250.000 Hz ODR,   62.500 Hz LPF */
#define ADXL357_DT_ODR_LPF_125HZ		0x05 /**<  125.000 Hz ODR,   31.250 Hz LPF */
#define ADXL357_DT_ODR_LPF_62p5HZ		0x06 /**<   62.500 Hz ODR,   15.625 Hz LPF */
#define ADXL357_DT_ODR_LPF_31p25HZ		0x07 /**<   31.250 Hz ODR,    7.813 Hz LPF */
#define ADXL357_DT_ODR_LPF_15p625HZ		0x08 /**<   15.625 Hz ODR,    3.906 Hz LPF */
#define ADXL357_DT_ODR_LPF_7p8125HZ		0x09 /**<    7.813 Hz ODR,    1.953 Hz LPF */
#define ADXL357_DT_ODR_LPF_3p906HZ		0x0A /**<    3.906 Hz ODR,    0.977 Hz LPF */
/** @} */
#define ADXL357_DT_ODR_HZ(num)			(ADXL357_DT_ODR_LPF_##num##HZ)

/**
 * @name ADXL357 High-Pass Filter Corner Coefficient Settings
 *
 * HPF_CORNER - −3 dB filter corner for the first-order high-pass filter
 * Register: FILTER (@0x28), bits [6:4] = FILTER[6:4]
 * Corner Frequency = Coefficient × ODR / 1024
 * @ref Table 47. High-Pass Filter Corner Frequency Settings (p48)
 */
/** @{ */
#define ADXL357_DT_HPF_CORNER_NOT_APPLICABLE	0x00 /**< No high-pass filter enabled */
#define ADXL357_DT_HPF_CORNER_247000_X_ODR	0x01 /**< 24.7000 × 10⁻⁴ × ODR */
#define ADXL357_DT_HPF_CORNER_62084_X_ODR	0x02 /**<  6.2084 × 10⁻⁴ × ODR */
#define ADXL357_DT_HPF_CORNER_15545_X_ODR	0x03 /**<  1.5545 × 10⁻⁴ × ODR */
#define ADXL357_DT_HPF_CORNER_3862_X_ODR	0x04 /**<  0.3862 × 10⁻⁴ × ODR */
#define ADXL357_DT_HPF_CORNER_954_X_ODR		0x05 /**<  0.0954 × 10⁻⁴ × ODR */
#define ADXL357_DT_HPF_CORNER_238_X_ODR		0x06 /**<  0.0238 × 10⁻⁴ × ODR */
/** @} */
#define ADXL357_DT_HPF_CORNER(corner)		(ADXL357_DT_HPF_CORNER_##corner)

/**
 * @name ADXL357 Full-Scale Range Settings
 *
 * RANGE - Full-scale range selection
 * Register: RANGE (@0x2C), bits [1:0]
 * @ref Table 49. Range Settings (p48)
 */
/** @{ */
#define ADXL357_DT_RANGE_10G			0x01 /**< ±10 g range */
#define ADXL357_DT_RANGE_20G			0x02 /**< ±20 g range */
#define ADXL357_DT_RANGE_40G			0x03 /**< ±40 g range (ADXL357/357B only) */
/** @} */
#define ADXL357_DT_RANGE(range)			(ADXL357_DT_RANGE_##range)

/**
 * @name ADXL357 temperature output Setting
 *
 * TEMP_OFF - Interrupt pin polarity and drive mode
 * Register: @0x2D, bits[1]
 * @ref Table 50. I2C SPEED, INTERRUPT POLARITY, AND RANGE REGISTER (p49)
 */
/** @{ */
#define ADXL357_DT_TEMP_OFF_NO			0x00 /**< not off temp. output (default) */
#define ADXL357_DT_TEMP_OFF_YES			0x01 /**< off temp output */
/** @} */
#define ADXL357_DT_TEMP_OFF(n_y)		(ADXL357_DT_TEMP_OFF_##n_y)

/**
 * @name ADXL357 DRDY (Data ReaDY) output Setting
 *
 * DRDY_OFF - force data ready output signal to off status
 * Register: @0x2D, bits[2]
 * @ref Table 50. I2C SPEED, INTERRUPT POLARITY, AND RANGE REGISTER (p49)
 */
/** @{ */
#define ADXL357_DT_DRDY_OFF_NO			0x00 /**< DRDY output 1 while data is ready */
#define ADXL357_DT_DRDY_OFF_YES			0x01 /**< force DRDY output to 0 */
/** @} */
#define ADXL357_DT_DRDY_OFF(n_y)		(ADXL357_DT_DRDY_OFF_##n_y)

/**
 * @name ADXL357 Interrupt Pin polarity Settings
 *
 * INT_POL - Interrupt pin polarity and drive mode
 * Register: @0x2C, bits[6]
 * @ref Table 49. I2C SPEED, INTERRUPT POLARITY, AND RANGE REGISTER (p48)
 */
/** @{ */
#define ADXL357_DT_INT_PIN_ACTIVE_LOW	0x00 /**< INT pin active low (default) */
#define ADXL357_DT_INT_PIN_ACTIVE_HIGH	0x01 /**< INT pin active high */
/** @} */
#define ADXL357_DT_INT_PIN_ACTIVE(polarity)	(ADXL357_DT_INT_PIN_ACTIVE_##polarity)

/**
 * @name ADXL357 Interrupt Mapping Settings
 *
 * INT_MAP - Map interrupt sources to INT1 or INT2 pins
 * Register: INT_MAP (@0x2A), bits [7:0]
 * @ref Table 47. Interrupt Map Register (p48)
 *
 * Note: these are bitmask values, not enum. Driver should OR them together.
 * Usage: ADXL357_DT_INT_MAP(event, int)
 */
/** @{ */
#define ADXL357_DT_INT_MAP_DRDY			0
#define ADXL357_DT_INT_MAP_FIFO_THS		1
#define ADXL357_DT_INT_MAP_FIFO_OVR		2
#define ADXL357_DT_INT_MAP_ACTIVITY		3

#define ADXL357_DT_INT_MAP_TO_NONE		0x00 /**< Interrupt output → X (default) */
#define ADXL357_DT_INT_MAP_TO_INT1		0x01 /**< Interrupt output → INT1 */
#define ADXL357_DT_INT_MAP_TO_INT2		0x10 /**< Interrupt output → INT2 */
#define ADXL357_DT_INT_MAP_TO_INT12		0x11 /**< Interrupt output → INT1&2 */
/** @} */
#define ADXL357_DT_INT_MAP(evt, int) \
	(ADXL357_DT_INT_MAP_TO_##int << ADXL357_DT_INT_MAP_##evt)

/**
 * @}
 */

/* clang-format on */

#endif /* ZEPHYR_INCLUDE_DT_BINDINGS_ADI_ADX357_H_ */
