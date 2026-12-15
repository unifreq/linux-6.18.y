/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Copyright (c) 2025 Collabora Ltd.
 * Copyright (c) 2026 Rockchip Electronics Co., Ltd.
 *
 * Definitions shared by the core driver and the function drivers of
 * Rockchip's PWMv4 hardware block.
 *
 * Authors:
 *     Nicolas Frattaroli <nicolas.frattaroli@collabora.com>
 *     Damon Ding <damon.ding@rock-chips.com>
 */

#ifndef __LINUX_MFD_ROCKCHIP_PWM_V4_H__
#define __LINUX_MFD_ROCKCHIP_PWM_V4_H__

#include <linux/bits.h>
#include <linux/clk.h>
#include <linux/device.h>
#include <linux/hw_bitfield.h>
#include <linux/regmap.h>
#include <linux/types.h>

#define PWMV4_REG_BLOCK_SIZE		0x1000

#define PWMV4_REG_VERSION		0x000
#define PWMV4_REG_ENABLE		0x004
#define PWMV4_REG_CLK_CTRL		0x008
#define PWMV4_REG_CTRL			0x00c
#define PWMV4_REG_PERIOD		0x010
#define PWMV4_REG_DUTY			0x014
#define PWMV4_REG_OFFSET		0x018
#define PWMV4_REG_RPT			0x01c
#define PWMV4_REG_FILTER_CTRL		0x020
#define PWMV4_REG_CNT			0x024
#define PWMV4_REG_ENABLE_DELAY		0x028
#define PWMV4_REG_HPC			0x02c
#define PWMV4_REG_LPC			0x030
#define PWMV4_REG_BIPHASIC_CNT_CTRL0	0x040
#define PWMV4_REG_BIPHASIC_CNT_CTRL1	0x044
#define PWMV4_REG_BIPHASIC_CNT_TIMER	0x048
#define PWMV4_REG_BIPHASIC_CNT_RES	0x04c
#define PWMV4_REG_BIPHASIC_CNT_RES_S	0x050
#define PWMV4_REG_INTSTS		0x070
#define PWMV4_REG_INT_EN		0x074
#define PWMV4_REG_INT_MASK		0x078

/* ENABLE */
#define PWMV4_CHN_CNT_RD_EN(v)		FIELD_PREP_WM16(BIT(5), (v))
#define PWMV4_GLOBAL_CTRL_EN(v)		FIELD_PREP_WM16(BIT(4), (v))
#define PWMV4_FORCE_CLK_EN(v)		FIELD_PREP_WM16(BIT(3), (v))
#define PWMV4_CTRL_UPDATE_EN		FIELD_PREP_WM16(BIT(2), 1)
#define PWMV4_EN_MASK			BIT(1)
#define PWMV4_EN(v)			FIELD_PREP_WM16(PWMV4_EN_MASK, (v))
#define PWMV4_CLK_EN_MASK		BIT(0)
#define PWMV4_CLK_EN(v)			FIELD_PREP_WM16(PWMV4_CLK_EN_MASK, (v))
#define PWMV4_EN_BOTH_MASK		(PWMV4_EN_MASK | PWMV4_CLK_EN_MASK)

/* CLK_CTRL */
#define PWMV4_CLK_GLOBAL(v)		FIELD_PREP_WM16(BIT(15), (v))
#define PWMV4_CLK_SRC_PLL		0x0U
#define PWMV4_CLK_SRC_CRYSTAL		0x1U
#define PWMV4_CLK_SRC_RC		0x2U
#define PWMV4_CLK_SRC(v)		FIELD_PREP_WM16(GENMASK(14, 13), (v))
#define PWMV4_CLK_SCALE_F(v)		FIELD_PREP_WM16(GENMASK(12, 4), (v))
#define PWMV4_CLK_PRESCALE_F(v)		FIELD_PREP_WM16(GENMASK(2, 0), (v))

/* CTRL */
#define PWMV4_CTRL_IN_SEL(v)		FIELD_PREP_WM16(GENMASK(8, 6), (v))
#define PWMV4_CTRL_UNALIGNED(v)		FIELD_PREP_WM16(BIT(5), (v))
#define PWMV4_LEFT_ALIGNED		0x0U
#define PWMV4_CENTRE_ALIGNED		0x1U
#define PWMV4_CTRL_OUT_MODE(v)		FIELD_PREP_WM16(BIT(4), (v))
#define PWMV4_POLARITY_N		0x0U
#define PWMV4_POLARITY_P		0x1U
#define PWMV4_INACTIVE_POL(v)		FIELD_PREP_WM16(BIT(3), (v))
#define PWMV4_DUTY_POL(v)		FIELD_PREP_WM16(BIT(2), (v))
#define PWMV4_MODE_ONESHOT		0x0U
#define PWMV4_MODE_CONT			0x1U
#define PWMV4_MODE_CAPTURE		0x2U
#define PWMV4_MODE_MASK			GENMASK(1, 0)
#define PWMV4_MODE(v)			FIELD_PREP_WM16(PWMV4_MODE_MASK, (v))
#define PWMV4_CTRL_COM_FLAGS		(PWMV4_INACTIVE_POL(PWMV4_POLARITY_N) |	\
					 PWMV4_DUTY_POL(PWMV4_POLARITY_P) |	\
					 PWMV4_CTRL_OUT_MODE(PWMV4_LEFT_ALIGNED) | \
					 PWMV4_CTRL_UNALIGNED(true))
#define PWMV4_CTRL_CONT_FLAGS		(PWMV4_MODE(PWMV4_MODE_CONT) | PWMV4_CTRL_COM_FLAGS)
#define PWMV4_CTRL_CAP_FLAGS		(PWMV4_MODE(PWMV4_MODE_CAPTURE) | PWMV4_CTRL_COM_FLAGS)
#define PWMV4_CTRL_COM_MASK		GENMASK(5, 0)
#define PWMV4_CTRL_CONT_CONF		(PWMV4_CTRL_CONT_FLAGS & PWMV4_CTRL_COM_MASK)
#define PWMV4_CTRL_CAP_CONF		(PWMV4_CTRL_CAP_FLAGS & PWMV4_CTRL_COM_MASK)

/* INTSTS / INT_EN */
#define PWMV4_INT_LPC			BIT(0)
#define PWMV4_INT_HPC			BIT(1)
#define PWMV4_INT_LPC_W(v)		FIELD_PREP_WM16(PWMV4_INT_LPC, ((v) ? 1 : 0))
#define PWMV4_INT_HPC_W(v)		FIELD_PREP_WM16(PWMV4_INT_HPC, ((v) ? 1 : 0))
#define PWMV4_CAPTURE_INT_MASK		(PWMV4_INT_LPC | PWMV4_INT_HPC)

/**
 * struct rockchip_pwm_v4 - shared state of a single PWMv4 channel
 * @dev: the core platform device
 * @base: pointer to the MMIO registers
 * @map: regmap for the function drivers to access the registers
 * @pwm_clk: the PLL-derived clock a PWM signal may be derived from
 * @osc_clk: the crystal oscillator clock a PWM signal may be derived from
 * @rc_clk: the RC oscillator clock a PWM signal may be derived from
 * @pclk: the APB bus clock needed for MMIO register access
 * @core: the working clock selected from @pwm_clk, @osc_clk and @rc_clk
 * @clk_ctrl: the CLK_CTRL value written at probe, restored after suspend
 * @irq: the shared interrupt of this channel
 */
struct rockchip_pwm_v4 {
	struct device *dev;
	void __iomem *base;
	struct regmap *map;
	struct clk *pwm_clk;
	struct clk *osc_clk;
	struct clk *rc_clk;
	struct clk *pclk;
	struct clk *core;
	u32 clk_ctrl;
	int irq;
};

#endif /* __LINUX_MFD_ROCKCHIP_PWM_V4_H__ */
