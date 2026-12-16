/*
 * SPDX-FileCopyrightText: Copyright (c) 2026 Process Mission
 * SPDX-License-Identifier: Apache-2.0
 *
 * Counter driver for the Rockchip RK3588 bus timers ("rk3288-style" timers,
 * register model from Linux drivers/clocksource/timer-rockchip.c).
 *
 * The hardware is a 32-bit down-counter fed by CLK_BUSTIMERx with two
 * operating modes:
 *
 *   TIMER_MODE_FREE_RUNNING       - reloads the load register when the count
 *                                   reaches zero: periodic.
 *   TIMER_MODE_USER_DEFINED_COUNT - one shot, no reload.
 *
 * The driver presents a virtual count-up view (top - remaining) to the
 * counter API:
 *
 *   counter_set_top_value() + counter_start() -> periodic top callback.
 *   counter_set_channel_alarm()               -> one-shot channel-0 alarm.
 *
 * On the RK3588 the count clock is CLK_BUSTIMER0, a 24 MHz / 100 MHz mux
 * behind a gate. With CONFIG_ROCKCHIP_RK_TIMER_CRU_INIT the driver forces the
 * 24 MHz source and un-gates the clocks through direct CRU writes, so the
 * count frequency does not depend on the bootloader clock state.
 */

#define DT_DRV_COMPAT rockchip_rk3588_timer

#include <errno.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/counter.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/device_mmio.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(rk_timer, CONFIG_COUNTER_LOG_LEVEL);

/* Register offsets. TIMER_CONTROL_REG3288 (0x10) applies to the RK3588;
 * only the RK3399 uses TIMER_CONTROL_REG3399 (0x1c).
 */
#define TIMER_LOAD_COUNT0    0x00U
#define TIMER_LOAD_COUNT1    0x04U
#define TIMER_CURRENT_VALUE0 0x08U
#define TIMER_CONTROL_REG    0x10U
#define TIMER_INT_STATUS     0x18U

/* TIMER_CONTROL_REG bits. */
#define TIMER_ENABLE                  BIT(0)
#define TIMER_MODE_FREE_RUNNING       (0U << 1)
#define TIMER_MODE_USER_DEFINED_COUNT BIT(1)
#define TIMER_INT_UNMASK              BIT(2)

/* TIMER_INT_STATUS: write 1 to bit 0 to clear the pending interrupt. */
#define TIMER_INT_STATUS_PENDING BIT(0)

enum rk_timer_mode {
	RK_TIMER_IDLE,
	RK_TIMER_PERIODIC, /* FREE_RUNNING, top callback on wrap */
	RK_TIMER_ONESHOT,  /* USER_DEFINED_COUNT, channel-0 alarm */
};

struct rk_timer_config {
	/* Must be first: the counter core reads dev->config through this. */
	struct counter_config_info info;
	DEVICE_MMIO_ROM;
	void (*irq_config)(const struct device *dev);
};

struct rk_timer_data {
	DEVICE_MMIO_RAM;
#if defined(CONFIG_ROCKCHIP_RK_TIMER_CRU_INIT)
	mm_reg_t cru_base;
#endif
	counter_top_callback_t top_callback;
	void *top_user_data;
	counter_alarm_callback_t alarm_callback;
	void *alarm_user_data;
	uint32_t alarm_abs_ticks; /* absolute tick reported to the callback */
	uint32_t top;             /* load value, count-up view */
	enum rk_timer_mode mode;
};

static inline uint32_t rk_timer_read(const struct device *dev, uint32_t offset)
{
	return sys_read32(DEVICE_MMIO_GET(dev) + offset);
}

static inline void rk_timer_write(const struct device *dev, uint32_t offset, uint32_t value)
{
	sys_write32(value, DEVICE_MMIO_GET(dev) + offset);
}

static void rk_timer_set_load(const struct device *dev, uint32_t ticks)
{
	/* 32-bit mode: the counter is {LOAD1, LOAD0} with LOAD1 == 0. */
	rk_timer_write(dev, TIMER_LOAD_COUNT0, ticks);
	rk_timer_write(dev, TIMER_LOAD_COUNT1, 0);
}

static int rk_timer_start(const struct device *dev)
{
	struct rk_timer_data *data = dev->data;

	rk_timer_set_load(dev, data->top);
	rk_timer_write(dev, TIMER_CONTROL_REG,
		       TIMER_ENABLE | TIMER_MODE_FREE_RUNNING |
			       (data->top_callback != NULL ? TIMER_INT_UNMASK : 0));
	data->mode = RK_TIMER_PERIODIC;

	return 0;
}

static int rk_timer_stop(const struct device *dev)
{
	struct rk_timer_data *data = dev->data;

	rk_timer_write(dev, TIMER_CONTROL_REG, 0);
	data->mode = RK_TIMER_IDLE;

	return 0;
}

static int rk_timer_get_value(const struct device *dev, uint32_t *ticks)
{
	const struct rk_timer_data *data = dev->data;

	/* Count-up view: remaining = CURRENT_VALUE0, so value = top - remaining. */
	*ticks = data->top - rk_timer_read(dev, TIMER_CURRENT_VALUE0);

	return 0;
}

static int rk_timer_set_alarm(const struct device *dev, uint8_t chan_id,
			      const struct counter_alarm_cfg *alarm_cfg)
{
	struct rk_timer_data *data = dev->data;
	uint32_t now, remaining, abs;

	if (chan_id != 0U) {
		LOG_ERR("invalid channel %u (only channel 0)", chan_id);
		return -ENOTSUP;
	}

	if (alarm_cfg->ticks > data->top) {
		LOG_ERR("alarm ticks %u exceed top %u", alarm_cfg->ticks, data->top);
		return -EINVAL;
	}

	now = data->top - rk_timer_read(dev, TIMER_CURRENT_VALUE0);

	if ((alarm_cfg->flags & COUNTER_ALARM_CFG_ABSOLUTE) != 0U) {
		abs = alarm_cfg->ticks;
		if (abs > now) {
			remaining = abs - now;
		} else if (abs < now) {
			/* Target lies in the next period: wrap around. */
			remaining = (data->top - now) + abs;
		} else {
			if ((alarm_cfg->flags & COUNTER_ALARM_CFG_EXPIRE_WHEN_LATE) != 0U) {
				remaining = 1U;
			} else {
				return -ETIME;
			}
		}
	} else {
		if (alarm_cfg->ticks == 0U) {
			return -EINVAL;
		}
		remaining = alarm_cfg->ticks;
		abs = now + remaining;
		if (abs > data->top) {
			abs -= data->top;
		}
	}

	rk_timer_set_load(dev, remaining);
	rk_timer_write(dev, TIMER_CONTROL_REG,
		       TIMER_ENABLE | TIMER_MODE_USER_DEFINED_COUNT | TIMER_INT_UNMASK);

	data->alarm_callback = alarm_cfg->callback;
	data->alarm_user_data = alarm_cfg->user_data;
	data->alarm_abs_ticks = abs;
	data->mode = RK_TIMER_ONESHOT;

	return 0;
}

static int rk_timer_cancel_alarm(const struct device *dev, uint8_t chan_id)
{
	struct rk_timer_data *data = dev->data;

	if (chan_id != 0U) {
		return -ENOTSUP;
	}

	if (data->mode == RK_TIMER_ONESHOT) {
		rk_timer_write(dev, TIMER_CONTROL_REG, 0);
		data->mode = RK_TIMER_IDLE;
	}

	data->alarm_callback = NULL;

	return 0;
}

static int rk_timer_set_top_value(const struct device *dev, const struct counter_top_cfg *top_cfg)
{
	struct rk_timer_data *data = dev->data;

	if (top_cfg->ticks == 0U) {
		return -EINVAL;
	}

	data->top = top_cfg->ticks;
	data->top_callback = top_cfg->callback;
	data->top_user_data = top_cfg->user_data;

	/*
	 * Writing the load register never disturbs a running count: it only
	 * takes effect on the next reload (DONT_RESET) or on a (re)start.
	 */
	rk_timer_set_load(dev, top_cfg->ticks);

	if (((top_cfg->flags & COUNTER_TOP_CFG_DONT_RESET) == 0U) &&
	    (data->mode == RK_TIMER_PERIODIC)) {
		return rk_timer_start(dev);
	}

	return 0;
}

static uint32_t rk_timer_get_pending_int(const struct device *dev)
{
	return rk_timer_read(dev, TIMER_INT_STATUS) & TIMER_INT_STATUS_PENDING;
}

static uint32_t rk_timer_get_top_value(const struct device *dev)
{
	const struct rk_timer_data *data = dev->data;

	return data->top;
}

static uint32_t rk_timer_get_freq(const struct device *dev)
{
	const struct rk_timer_config *cfg = dev->config;

	return cfg->info.freq;
}

static void rk_timer_isr(const struct device *dev)
{
	struct rk_timer_data *data = dev->data;

	/* Level-triggered SPI: clear the pending bit before serving. */
	rk_timer_write(dev, TIMER_INT_STATUS, TIMER_INT_STATUS_PENDING);

	switch (data->mode) {
	case RK_TIMER_PERIODIC:
		if (data->top_callback != NULL) {
			data->top_callback(dev, data->top_user_data);
		}
		break;

	case RK_TIMER_ONESHOT: {
		counter_alarm_callback_t cb = data->alarm_callback;
		void *user_data = data->alarm_user_data;
		uint32_t abs_ticks = data->alarm_abs_ticks;

		/* One shot: the timer stops at zero, keep it disabled. */
		rk_timer_write(dev, TIMER_CONTROL_REG, 0);
		data->mode = RK_TIMER_IDLE;
		data->alarm_callback = NULL;

		if (cb != NULL) {
			cb(dev, 0, abs_ticks, user_data);
		}
		break;
	}

	case RK_TIMER_IDLE:
		break;
	}
}

#if defined(CONFIG_ROCKCHIP_RK_TIMER_CRU_INIT)

/*
 * RK3588 CRU programming for the bus timer clock chain
 * (offsets per Linux drivers/clk/rockchip/clk-rk3588.c):
 *
 *   CLK_BUS_TIMER_ROOT: 24 MHz / 100 MHz mux,  CLKSEL_CON(60) bit 2
 *                       (0 = xin24m, reset default).
 *   PCLK_BUSTIMER0:     gate,                 CLKGATE_CON(15) bit 12
 *   CLK_BUS_TIMER_ROOT: gate,                 CLKGATE_CON(15) bit 14
 *   CLK_BUSTIMER0:      gate,                 CLKGATE_CON(15) bit 15
 *
 * Rockchip CRU mux/gate registers use a hiword write mask: bit n + 16
 * enables writing bit n.
 */
#define RK3588_CRU_BASE        0xfd7c0000U
#define RK3588_CRU_SIZE        0x1000U
#define RK3588_CLKSEL_CON(id)  (0x300U + (id) * 4U)
#define RK3588_CLKGATE_CON(id) (0x800U + (id) * 4U)

#define RK3588_CLK_BUS_TIMER_ROOT_SEL  BIT(2)
#define RK3588_PCLK_BUSTIMER0_GATE     BIT(12)
#define RK3588_CLK_BUS_TIMER_ROOT_GATE BIT(14)
#define RK3588_CLK_BUSTIMER0_GATE      BIT(15)

static void rk_timer_cru_init(mm_reg_t cru_base)
{
	uint32_t gates;

	/* Select the 24 MHz source for CLK_BUS_TIMER_ROOT. */
	sys_write32(RK3588_CLK_BUS_TIMER_ROOT_SEL << 16, cru_base + RK3588_CLKSEL_CON(60));

	/* Un-gate PCLK_BUSTIMER0, CLK_BUS_TIMER_ROOT and CLK_BUSTIMER0. */
	gates = RK3588_PCLK_BUSTIMER0_GATE | RK3588_CLK_BUS_TIMER_ROOT_GATE |
		RK3588_CLK_BUSTIMER0_GATE;
	sys_write32((gates << 16) | gates, cru_base + RK3588_CLKGATE_CON(15));
}

#endif /* CONFIG_ROCKCHIP_RK_TIMER_CRU_INIT */

static int rk_timer_init(const struct device *dev)
{
	const struct rk_timer_config *cfg = dev->config;
	struct rk_timer_data *data = dev->data;

	DEVICE_MMIO_MAP(dev, K_MEM_CACHE_NONE);

#if defined(CONFIG_ROCKCHIP_RK_TIMER_CRU_INIT)
	device_map(&data->cru_base, RK3588_CRU_BASE, RK3588_CRU_SIZE, K_MEM_CACHE_NONE);
	rk_timer_cru_init(data->cru_base);
#endif

	/* Start from a clean state: no pending interrupt, timer disabled. */
	rk_timer_write(dev, TIMER_INT_STATUS, TIMER_INT_STATUS_PENDING);
	rk_timer_write(dev, TIMER_CONTROL_REG, 0);

	cfg->irq_config(dev);

	return 0;
}

static DEVICE_API(counter, rk_timer_api) = {
	.start = rk_timer_start,
	.stop = rk_timer_stop,
	.get_value = rk_timer_get_value,
	.set_alarm = rk_timer_set_alarm,
	.cancel_alarm = rk_timer_cancel_alarm,
	.set_top_value = rk_timer_set_top_value,
	.get_pending_int = rk_timer_get_pending_int,
	.get_top_value = rk_timer_get_top_value,
	.get_freq = rk_timer_get_freq,
};

#define RK_TIMER_INIT(n)                                                                           \
	BUILD_ASSERT(DT_INST_REG_SIZE(n) >= (TIMER_INT_STATUS + sizeof(uint32_t)),                 \
		     "RK3588 bus timer register window is too small");                             \
	static void rk_timer_irq_config_##n(const struct device *dev)                              \
	{                                                                                          \
		ARG_UNUSED(dev);                                                                   \
		IRQ_CONNECT(DT_INST_IRQN(n), DT_INST_IRQ(n, priority), rk_timer_isr,               \
			    DEVICE_DT_INST_GET(n), 0);                                             \
		irq_enable(DT_INST_IRQN(n));                                                       \
	}                                                                                          \
	static struct rk_timer_data rk_timer_data_##n = {                                          \
		.top = UINT32_MAX,                                                                 \
		.mode = RK_TIMER_IDLE,                                                             \
	};                                                                                         \
	static const struct rk_timer_config rk_timer_cfg_##n = {                                   \
		.info =                                                                            \
			{                                                                          \
				.max_top_value = UINT32_MAX,                                       \
				.freq = DT_INST_PROP(n, clock_frequency),                          \
				.flags = COUNTER_CONFIG_INFO_COUNT_UP,                             \
				.channels = 1,                                                     \
			},                                                                         \
		DEVICE_MMIO_ROM_INIT(DT_DRV_INST(n)),                                              \
		.irq_config = rk_timer_irq_config_##n,                                             \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, rk_timer_init, NULL, &rk_timer_data_##n, &rk_timer_cfg_##n,       \
			      POST_KERNEL, CONFIG_COUNTER_INIT_PRIORITY, &rk_timer_api);

DT_INST_FOREACH_STATUS_OKAY(RK_TIMER_INIT)
