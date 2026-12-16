/*
 * SPDX-FileCopyrightText: Copyright (c) 2026 Process Mission
 * SPDX-License-Identifier: Apache-2.0
 *
 * IPM driver for the Rockchip RK3588 inter-processor mailbox.
 *
 * The mailbox is a simple doorbell device with two directions:
 *  - A2B: this (master) side raises a doorbell towards the remote core by
 *    writing A2B_CMD.
 *  - B2A: the remote core raises a doorbell towards this side by writing
 *    B2A_CMD, which asserts a level interrupt when B2A_INTEN bit 0 is set.
 *    The interrupt is cleared by writing B2A_CLR.
 */

#define DT_DRV_COMPAT rockchip_rk3588_mailbox

#include <errno.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/ipm.h>
#include <zephyr/irq.h>
#include <zephyr/sys/device_mmio.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

/* Register map (all registers are 32-bit). */
#define RK3588_MBOX_A2B_CMD   0x00U /* W: assert A2B doorbell to the remote */
#define RK3588_MBOX_A2B_STAT  0x04U /* R: bit0 = A2B pending */
#define RK3588_MBOX_A2B_CLR   0x08U /* W: clear A2B pending */
#define RK3588_MBOX_B2A_CMD   0x10U /* W: remote asserts B2A doorbell (+IRQ) */
#define RK3588_MBOX_B2A_STAT  0x14U /* R: bit0 = B2A pending */
#define RK3588_MBOX_B2A_CLR   0x18U /* W: clear B2A pending + de-assert IRQ */
#define RK3588_MBOX_B2A_INTEN 0x1cU /* RW: bit0 = B2A IRQ enable */

struct rk3588_mbox_config {
	DEVICE_MMIO_ROM;
	void (*irq_config_func)(const struct device *dev);
};

struct rk3588_mbox_data {
	DEVICE_MMIO_RAM;
	ipm_callback_t callback;
	void *user_data;
};

static int rk3588_mbox_send(const struct device *dev, int wait, uint32_t id, const void *data_buf,
			    int size)
{
	ARG_UNUSED(wait);
	ARG_UNUSED(data_buf);

	if (id != 0U) {
		return -EINVAL;
	}

	/* The RPMsg service generic path notifies with a 4-byte dummy value. */
	if ((size != 0) && (size != 4)) {
		return -EMSGSIZE;
	}

	sys_write32(BIT(0), DEVICE_MMIO_GET(dev) + RK3588_MBOX_A2B_CMD);

	return 0;
}

static void rk3588_mbox_register_callback(const struct device *dev, ipm_callback_t cb,
					  void *user_data)
{
	struct rk3588_mbox_data *data = dev->data;

	data->callback = cb;
	data->user_data = user_data;
}

static int rk3588_mbox_max_data_size_get(const struct device *dev)
{
	ARG_UNUSED(dev);

	return 4;
}

static uint32_t rk3588_mbox_max_id_val_get(const struct device *dev)
{
	ARG_UNUSED(dev);

	return 0;
}

static int rk3588_mbox_set_enabled(const struct device *dev, int enable)
{
	sys_write32(enable != 0 ? BIT(0) : 0U, DEVICE_MMIO_GET(dev) + RK3588_MBOX_B2A_INTEN);

	return 0;
}

static void rk3588_mbox_isr(const struct device *dev)
{
	struct rk3588_mbox_data *data = dev->data;
	mm_reg_t base = DEVICE_MMIO_GET(dev);

	if ((sys_read32(base + RK3588_MBOX_B2A_STAT) & BIT(0)) == 0U) {
		return;
	}

	/* Clear the pending bit and de-assert the interrupt line. */
	sys_write32(BIT(0), base + RK3588_MBOX_B2A_CLR);

	if (data->callback != NULL) {
		data->callback(dev, data->user_data, 0, NULL);
	}
}

static int rk3588_mbox_init(const struct device *dev)
{
	const struct rk3588_mbox_config *cfg = dev->config;

	DEVICE_MMIO_MAP(dev, K_MEM_CACHE_NONE);

	/* Start with a clean doorbell/interrupt state. */
	sys_write32(BIT(0), DEVICE_MMIO_GET(dev) + RK3588_MBOX_B2A_CLR);
	sys_write32(0U, DEVICE_MMIO_GET(dev) + RK3588_MBOX_B2A_INTEN);

	cfg->irq_config_func(dev);

	return 0;
}

static DEVICE_API(ipm, rk3588_mbox_driver_api) = {
	.send = rk3588_mbox_send,
	.register_callback = rk3588_mbox_register_callback,
	.max_data_size_get = rk3588_mbox_max_data_size_get,
	.max_id_val_get = rk3588_mbox_max_id_val_get,
	.set_enabled = rk3588_mbox_set_enabled,
};

#define RK3588_MBOX_INIT(n)                                                                        \
	static void rk3588_mbox_irq_config_##n(const struct device *dev)                           \
	{                                                                                          \
		ARG_UNUSED(dev);                                                                   \
		IRQ_CONNECT(DT_INST_IRQN(n), DT_INST_IRQ(n, priority), rk3588_mbox_isr,            \
			    DEVICE_DT_INST_GET(n), 0);                                             \
		irq_enable(DT_INST_IRQN(n));                                                       \
	}                                                                                          \
	static struct rk3588_mbox_data rk3588_mbox_data_##n;                                       \
	static const struct rk3588_mbox_config rk3588_mbox_config_##n = {                          \
		DEVICE_MMIO_ROM_INIT(DT_DRV_INST(n)),                                              \
		.irq_config_func = rk3588_mbox_irq_config_##n,                                     \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, rk3588_mbox_init, NULL, &rk3588_mbox_data_##n,                    \
			      &rk3588_mbox_config_##n, POST_KERNEL,                                \
			      CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &rk3588_mbox_driver_api);

DT_INST_FOREACH_STATUS_OKAY(RK3588_MBOX_INIT)
