// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2025 Collabora Ltd.
 * Copyright (c) 2026 Rockchip Electronics Co., Ltd.
 *
 * Core driver for Rockchip's PWMv4 hardware block.
 *
 * This hardware exposes several functions (PWM output, capture, ...) that
 * share the same register range, clocks and interrupt. The core driver owns
 * these shared resources and registers the function device selected by the
 * device tree.
 *
 * Only one function can be active on a channel at a time; the function is
 * selected statically through the "rockchip,pwm-mode" property, which
 * defaults to PWM output.
 *
 * Authors:
 *     Nicolas Frattaroli <nicolas.frattaroli@collabora.com>
 *     Damon Ding <damon.ding@rock-chips.com>
 */

#include <linux/array_size.h>
#include <linux/clk.h>
#include <linux/mfd/core.h>
#include <linux/mfd/rockchip-pwm-v4.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/string.h>

static const struct regmap_config rockchip_pwm_v4_regmap_config = {
	.reg_bits = 32,
	.val_bits = 32,
	.reg_stride = 4,
	.max_register = PWMV4_REG_BLOCK_SIZE - 4,
};

static const struct mfd_cell rockchip_pwm_v4_output_cell =
	MFD_CELL_NAME("rockchip-pwm-v4-output");

static const struct mfd_cell rockchip_pwm_v4_capture_cell =
	MFD_CELL_NAME("rockchip-pwm-v4-capture");

static const struct {
	const char *mode;
	const struct mfd_cell *cell;
} rockchip_pwm_v4_functions[] = {
	{ "pwm", &rockchip_pwm_v4_output_cell },
	{ "capture", &rockchip_pwm_v4_capture_cell },
	{ "freq-meter", NULL },
	{ "ab-counter", NULL },
	{ "ir-tx", NULL },
	{ "ir-rx", NULL },
};

static int rockchip_pwm_v4_set_clk_src(struct rockchip_pwm_v4 *ddata)
{
	struct device *dev = ddata->dev;
	const char *src;

	if (device_property_read_string(dev, "rockchip,clk-src", &src))
		src = "pwm";

	if (!strcmp(src, "pwm")) {
		ddata->core = ddata->pwm_clk;
		ddata->clk_ctrl = PWMV4_CLK_SRC(PWMV4_CLK_SRC_PLL);
	} else if (!strcmp(src, "osc")) {
		ddata->core = ddata->osc_clk;
		ddata->clk_ctrl = PWMV4_CLK_SRC(PWMV4_CLK_SRC_CRYSTAL);
	} else if (!strcmp(src, "rc")) {
		ddata->core = ddata->rc_clk;
		ddata->clk_ctrl = PWMV4_CLK_SRC(PWMV4_CLK_SRC_RC);
	} else {
		return dev_err_probe(dev, -EINVAL, "invalid 'rockchip,clk-src' value '%s'\n", src);
	}

	regmap_write(ddata->map, PWMV4_REG_CLK_CTRL, ddata->clk_ctrl);

	return 0;
}

static int rockchip_pwm_v4_resume(struct device *dev)
{
	struct rockchip_pwm_v4 *ddata = dev_get_drvdata(dev);

	regmap_write(ddata->map, PWMV4_REG_CLK_CTRL, ddata->clk_ctrl);

	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(rockchip_pwm_v4_pm_ops, NULL, rockchip_pwm_v4_resume);

static int rockchip_pwm_v4_probe(struct platform_device *pdev)
{
	static const char * const clk_names[] = { "pclk", "pwm", "osc", "rc" };
	struct device *dev = &pdev->dev;
	struct rockchip_pwm_v4 *ddata;
	struct clk **clks[ARRAY_SIZE(clk_names)];
	const struct mfd_cell *cell = NULL;
	const char *mode;
	int i;
	int ret;

	ddata = devm_kzalloc(dev, sizeof(*ddata), GFP_KERNEL);
	if (!ddata)
		return -ENOMEM;

	ddata->dev = dev;

	if (device_property_read_string(dev, "rockchip,pwm-mode", &mode))
		mode = "pwm";

	for (i = 0; i < ARRAY_SIZE(rockchip_pwm_v4_functions); i++) {
		if (!strcmp(mode, rockchip_pwm_v4_functions[i].mode)) {
			cell = rockchip_pwm_v4_functions[i].cell;
			break;
		}
	}

	if (i == ARRAY_SIZE(rockchip_pwm_v4_functions))
		return dev_err_probe(dev, -EINVAL,
				     "invalid 'rockchip,pwm-mode' value '%s'\n", mode);

	if (!cell)
		return dev_err_probe(dev, -EOPNOTSUPP,
				     "function '%s' is not supported yet\n", mode);

	ddata->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(ddata->base))
		return PTR_ERR(ddata->base);

	ddata->map = devm_regmap_init_mmio_clk(dev, "pclk", ddata->base,
					       &rockchip_pwm_v4_regmap_config);
	if (IS_ERR(ddata->map))
		return dev_err_probe(dev, PTR_ERR(ddata->map), "failed to init regmap\n");

	clks[0] = &ddata->pclk;
	clks[1] = &ddata->pwm_clk;
	clks[2] = &ddata->osc_clk;
	clks[3] = &ddata->rc_clk;
	for (i = 0; i < ARRAY_SIZE(clk_names); i++) {
		*clks[i] = devm_clk_get_prepared(dev, clk_names[i]);
		if (IS_ERR(*clks[i]))
			return dev_err_probe(dev, PTR_ERR(*clks[i]),
					     "couldn't get and prepare '%s' clock\n", clk_names[i]);
	}

	ddata->irq = platform_get_irq(pdev, 0);
	if (ddata->irq < 0)
		return ddata->irq;

	ret = rockchip_pwm_v4_set_clk_src(ddata);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, ddata);

	return devm_mfd_add_devices(dev, PLATFORM_DEVID_AUTO, cell, 1, NULL, 0, NULL);
}

static const struct of_device_id rockchip_pwm_v4_of_match[] = {
	{ .compatible = "rockchip,rk3576-pwm" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rockchip_pwm_v4_of_match);

static struct platform_driver rockchip_pwm_v4_driver = {
	.probe = rockchip_pwm_v4_probe,
	.driver = {
		.name = "rockchip-pwm-v4",
		.of_match_table = rockchip_pwm_v4_of_match,
		.pm = pm_sleep_ptr(&rockchip_pwm_v4_pm_ops),
	},
};
module_platform_driver(rockchip_pwm_v4_driver);

MODULE_AUTHOR("Nicolas Frattaroli <nicolas.frattaroli@collabora.com>");
MODULE_AUTHOR("Damon Ding <damon.ding@rock-chips.com>");
MODULE_DESCRIPTION("Rockchip PWMv4 Core Driver");
MODULE_LICENSE("GPL");
