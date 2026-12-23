// SPDX-License-Identifier: GPL-2.0-only
/*
 * PWM driver for Rockchip SoCs
 *
 * Copyright (C) 2014 Beniamino Galvani <b.galvani@gmail.com>
 * Copyright (C) 2014 ROCKCHIP, Inc.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/limits.h>
#include <linux/math64.h>
#include <linux/mfd/rockchip-pwm-v4.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/pwm.h>
#include <linux/regmap.h>
#include <linux/time.h>

#define PWM_CTRL_TIMER_EN	(1 << 0)
#define PWM_CTRL_OUTPUT_EN	(1 << 3)

#define PWM_ENABLE		(1 << 0)
#define PWM_CONTINUOUS		(1 << 1)
#define PWM_DUTY_POSITIVE	(1 << 3)
#define PWM_DUTY_NEGATIVE	(0 << 3)
#define PWM_INACTIVE_NEGATIVE	(0 << 4)
#define PWM_INACTIVE_POSITIVE	(1 << 4)
#define PWM_POLARITY_MASK	(PWM_DUTY_POSITIVE | PWM_INACTIVE_POSITIVE)
#define PWM_OUTPUT_LEFT		(0 << 5)
#define PWM_LOCK_EN		(1 << 6)
#define PWM_LP_DISABLE		(0 << 8)

struct rockchip_pwm_chip {
	struct clk *clk;
	struct clk *pclk;
	const struct rockchip_pwm_data *data;
	void __iomem *base;
	/* Only used on PWMv4 and later */
	struct rockchip_pwm_v4 *v4;
	bool rate_exclusive;
};

struct rockchip_pwm_regs {
	unsigned long duty;
	unsigned long period;
	unsigned long cntr;
	unsigned long ctrl;
};

struct rockchip_pwm_data {
	struct rockchip_pwm_regs regs;
	unsigned int prescaler;
	bool supports_polarity;
	bool supports_lock;
	u32 enable_conf;
	const struct pwm_ops *ops;
};

struct __packed rockchip_pwm_v4_wf {
	u32 period;
	u32 duty;
	u32 offset;
	unsigned long rate;
};

static inline struct rockchip_pwm_chip *to_rockchip_pwm_chip(struct pwm_chip *chip)
{
	return pwmchip_get_drvdata(chip);
}

static int rockchip_pwm_get_state(struct pwm_chip *chip,
				  struct pwm_device *pwm,
				  struct pwm_state *state)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	u64 prescaled_ns = (u64)pc->data->prescaler * NSEC_PER_SEC;
	u32 enable_conf = pc->data->enable_conf;
	unsigned long clk_rate;
	u64 tmp;
	u32 val;
	int ret;

	ret = clk_enable(pc->pclk);
	if (ret)
		return ret;

	ret = clk_enable(pc->clk);
	if (ret)
		return ret;

	clk_rate = clk_get_rate(pc->clk);

	tmp = readl_relaxed(pc->base + pc->data->regs.period);
	tmp *= prescaled_ns;
	state->period = DIV_U64_ROUND_UP(tmp, clk_rate);

	tmp = readl_relaxed(pc->base + pc->data->regs.duty);
	tmp *= prescaled_ns;
	state->duty_cycle =  DIV_U64_ROUND_UP(tmp, clk_rate);

	val = readl_relaxed(pc->base + pc->data->regs.ctrl);
	state->enabled = (val & enable_conf) == enable_conf;

	if (pc->data->supports_polarity && !(val & PWM_DUTY_POSITIVE))
		state->polarity = PWM_POLARITY_INVERSED;
	else
		state->polarity = PWM_POLARITY_NORMAL;

	clk_disable(pc->clk);
	clk_disable(pc->pclk);

	return 0;
}

static void rockchip_pwm_config(struct pwm_chip *chip, struct pwm_device *pwm,
			       const struct pwm_state *state)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	u64 prescaled_ns = (u64)pc->data->prescaler * NSEC_PER_SEC;
	u64 clk_rate, tmp;
	u32 period_ticks, duty_ticks;
	u32 ctrl;

	clk_rate = clk_get_rate(pc->clk);

	/*
	 * Since period and duty cycle registers have a width of 32
	 * bits, every possible input period can be obtained using the
	 * default prescaler value for all practical clock rate values.
	 */
	tmp = mul_u64_u64_div_u64(clk_rate, state->period, prescaled_ns);
	if (tmp > U32_MAX)
		tmp = U32_MAX;
	period_ticks = tmp;

	tmp = mul_u64_u64_div_u64(clk_rate, state->duty_cycle, prescaled_ns);
	if (tmp > U32_MAX)
		tmp = U32_MAX;
	duty_ticks = tmp;

	/*
	 * Lock the period and duty of previous configuration, then
	 * change the duty and period, that would not be effective.
	 */
	ctrl = readl_relaxed(pc->base + pc->data->regs.ctrl);
	if (pc->data->supports_lock) {
		ctrl |= PWM_LOCK_EN;
		writel_relaxed(ctrl, pc->base + pc->data->regs.ctrl);
	}

	writel(period_ticks, pc->base + pc->data->regs.period);
	writel(duty_ticks, pc->base + pc->data->regs.duty);

	if (pc->data->supports_polarity) {
		ctrl &= ~PWM_POLARITY_MASK;
		if (state->polarity == PWM_POLARITY_INVERSED)
			ctrl |= PWM_DUTY_NEGATIVE | PWM_INACTIVE_POSITIVE;
		else
			ctrl |= PWM_DUTY_POSITIVE | PWM_INACTIVE_NEGATIVE;
	}

	/*
	 * Unlock and set polarity at the same time,
	 * the configuration of duty, period and polarity
	 * would be effective together at next period.
	 */
	if (pc->data->supports_lock)
		ctrl &= ~PWM_LOCK_EN;

	writel(ctrl, pc->base + pc->data->regs.ctrl);
}

static int rockchip_pwm_enable(struct pwm_chip *chip,
			       struct pwm_device *pwm,
			       bool enable)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	u32 enable_conf = pc->data->enable_conf;
	int ret;
	u32 val;

	if (enable) {
		ret = clk_enable(pc->clk);
		if (ret)
			return ret;
	}

	val = readl_relaxed(pc->base + pc->data->regs.ctrl);

	if (enable)
		val |= enable_conf;
	else
		val &= ~enable_conf;

	writel_relaxed(val, pc->base + pc->data->regs.ctrl);

	if (!enable)
		clk_disable(pc->clk);

	return 0;
}

static int rockchip_pwm_apply(struct pwm_chip *chip, struct pwm_device *pwm,
			      const struct pwm_state *state)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	struct pwm_state curstate;
	bool enabled;
	int ret = 0;

	ret = clk_enable(pc->pclk);
	if (ret)
		return ret;

	ret = clk_enable(pc->clk);
	if (ret)
		return ret;

	pwm_get_state(pwm, &curstate);
	enabled = curstate.enabled;

	if (state->polarity != curstate.polarity && enabled &&
	    !pc->data->supports_lock) {
		ret = rockchip_pwm_enable(chip, pwm, false);
		if (ret)
			goto out;
		enabled = false;
	}

	rockchip_pwm_config(chip, pwm, state);
	if (state->enabled != enabled) {
		ret = rockchip_pwm_enable(chip, pwm, state->enabled);
		if (ret)
			goto out;
	}

out:
	clk_disable(pc->clk);
	clk_disable(pc->pclk);

	return ret;
}

static const struct pwm_ops rockchip_pwm_ops = {
	.get_state = rockchip_pwm_get_state,
	.apply = rockchip_pwm_apply,
};

/**
 * rockchip_pwm_v4_ns_to_ticks - convert nanoseconds to hardware ticks
 * @rate: clock rate of the PWM clock, as per clk_get_rate
 *        Assumed to be <= 1GHz for overflow considerations
 * @in_val: parameter in nanoseconds to convert
 *
 * Returns the rounded value, saturating at U32_MAX if too large
 */
static u32 rockchip_pwm_v4_ns_to_ticks(unsigned long rate, u64 in_val)
{
	u64 tmp;

	tmp = mul_u64_u64_div_u64(rate, in_val, NSEC_PER_SEC);
	if (tmp > U32_MAX)
		tmp = U32_MAX;

	return tmp;
}

/**
 * rockchip_pwm_v4_round_params - convert PWM parameters to hardware
 * @rate: PWM clock rate to do the calculations at
 * @wf: pointer to the generic &struct pwm_waveform input parameters
 * @wfhw: pointer to the hardware-specific &struct rockchip_pwm_v4_wf output
 *        parameters that the results will be stored in
 *
 * Convert nanosecond-based duty/period/offset parameters to the PWM hardware's
 * native rounded representation in number of cycles at clock rate @rate.
 * Should any of the input parameters be out of range for the hardware, the
 * corresponding output parameter is the maximum permissible value for said
 * parameter with considerations to the others.
 */
static void rockchip_pwm_v4_round_params(unsigned long rate, const struct pwm_waveform *wf,
					 struct rockchip_pwm_v4_wf *wfhw)
{
	wfhw->period = rockchip_pwm_v4_ns_to_ticks(rate, wf->period_length_ns);

	wfhw->duty = rockchip_pwm_v4_ns_to_ticks(rate, wf->duty_length_ns);
	if (wfhw->duty > wfhw->period)
		wfhw->duty = wfhw->period;

	wfhw->offset = rockchip_pwm_v4_ns_to_ticks(rate, wf->duty_offset_ns);
	if (!wfhw->duty)
		wfhw->offset = 0;
	else if (wfhw->offset > wfhw->period - wfhw->duty)
		wfhw->offset = wfhw->period - wfhw->duty;
}

static int rockchip_pwm_v4_round_wf_tohw(struct pwm_chip *chip, struct pwm_device *pwm,
					 const struct pwm_waveform *wf, void *_wfhw)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	struct rockchip_pwm_v4 *v4 = pc->v4;
	struct rockchip_pwm_v4_wf *wfhw = _wfhw;
	unsigned long rate;
	int ret = 0;

	if (wf->period_length_ns > 0) {
		rate = clk_get_rate(v4->core);

		/*
		 * It's unlikely this code path is ever taken, as current
		 * hardware does not expose a clock that comes anywhere close
		 * to 1GHz. However, in order to avoid even a theoretical
		 * overflow in parameter rounding, error out if this ever
		 * happens to be the case.
		 */
		if (!rate || rate > NSEC_PER_SEC)
			return -EINVAL;

		rockchip_pwm_v4_round_params(rate, wf, wfhw);

		wfhw->rate = rate;

		/*
		 * Periods shorter than a single clock cycle are rounded up to
		 * the smallest representable period; report the rounding to
		 * the PWM core.
		 */
		if (!wfhw->period) {
			wfhw->period = 1;
			wfhw->duty = 0;
			wfhw->offset = 0;
			ret = 1;
		}
	} else {
		wfhw->period = 0;
		wfhw->duty = 0;
		wfhw->offset = 0;
		wfhw->rate = 0;
	}

	return ret;
}

static int rockchip_pwm_v4_round_wf_fromhw(struct pwm_chip *chip, struct pwm_device *pwm,
					   const void *_wfhw, struct pwm_waveform *wf)
{
	const struct rockchip_pwm_v4_wf *wfhw = _wfhw;
	unsigned long rate = wfhw->rate;

	if (rate) {
		wf->period_length_ns = DIV64_U64_ROUND_UP((u64)wfhw->period * NSEC_PER_SEC, rate);
		wf->duty_length_ns = DIV64_U64_ROUND_UP((u64)wfhw->duty * NSEC_PER_SEC, rate);
		wf->duty_offset_ns = DIV64_U64_ROUND_UP((u64)wfhw->offset * NSEC_PER_SEC, rate);
	} else {
		wf->period_length_ns = 0;
		wf->duty_length_ns = 0;
		wf->duty_offset_ns = 0;
	}

	return 0;
}

static int rockchip_pwm_v4_is_enabled(struct rockchip_pwm_chip *pc, bool *enabled)
{
	struct rockchip_pwm_v4 *v4 = pc->v4;
	u32 val;
	u32 ctrl;
	int ret;

	ret = regmap_read(v4->map, PWMV4_REG_ENABLE, &val);
	if (ret)
		return ret;

	ret = regmap_read(v4->map, PWMV4_REG_CTRL, &ctrl);
	if (ret)
		return ret;

	*enabled = (val & PWMV4_EN_BOTH_MASK) == PWMV4_EN_BOTH_MASK &&
		   (ctrl & PWMV4_CTRL_COM_MASK) == PWMV4_CTRL_CONT_CONF;

	return 0;
}

static int rockchip_pwm_v4_read_wf(struct pwm_chip *chip, struct pwm_device *pwm,
				   void *_wfhw)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	struct rockchip_pwm_v4 *v4 = pc->v4;
	struct rockchip_pwm_v4_wf *wfhw = _wfhw;
	bool enabled;
	u32 val;
	int ret;

	ret = regmap_read(v4->map, PWMV4_REG_PERIOD, &val);
	if (ret)
		return ret;
	wfhw->period = val;

	ret = regmap_read(v4->map, PWMV4_REG_DUTY, &val);
	if (ret)
		return ret;
	wfhw->duty = val;

	ret = regmap_read(v4->map, PWMV4_REG_OFFSET, &val);
	if (ret)
		return ret;
	wfhw->offset = val;

	ret = rockchip_pwm_v4_is_enabled(pc, &enabled);
	if (ret)
		return ret;

	if (enabled) {
		if (wfhw->duty > wfhw->period)
			wfhw->duty = wfhw->period;
		if (!wfhw->duty)
			wfhw->offset = 0;
		else if (wfhw->offset > wfhw->period - wfhw->duty)
			wfhw->offset = wfhw->period - wfhw->duty;

		wfhw->rate = clk_get_rate(v4->core);
	} else {
		wfhw->rate = 0;
	}

	return 0;
}

static int rockchip_pwm_v4_write_wf(struct pwm_chip *chip, struct pwm_device *pwm,
				    const void *_wfhw)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	struct rockchip_pwm_v4 *v4 = pc->v4;
	const struct rockchip_pwm_v4_wf *wfhw = _wfhw;
	u64 delay_us = 0;
	unsigned long rate;
	bool was_enabled;
	u32 period;
	u32 enable;
	int ret;

	ret = rockchip_pwm_v4_is_enabled(pc, &was_enabled);
	if (ret)
		return ret;

	if (!wfhw->rate && was_enabled) {
		ret = regmap_read(v4->map, PWMV4_REG_PERIOD, &period);
		if (ret)
			return ret;

		rate = clk_get_rate(v4->core);
		if (period && rate)
			delay_us = DIV64_U64_ROUND_UP((u64)period * USEC_PER_SEC, rate);
	}

	if (wfhw->rate && !pc->rate_exclusive) {
		ret = clk_rate_exclusive_get(v4->core);
		if (ret)
			return ret;

		if (clk_get_rate(v4->core) != wfhw->rate) {
			clk_rate_exclusive_put(v4->core);
			return -EAGAIN;
		}

		ret = clk_enable(v4->core);
		if (ret) {
			clk_rate_exclusive_put(v4->core);
			return ret;
		}

		pc->rate_exclusive = true;
	}

	if (wfhw->rate)
		enable = FIELD_PREP_WM16(PWMV4_EN_BOTH_MASK, PWMV4_EN_BOTH_MASK);
	else
		enable = FIELD_PREP_WM16(PWMV4_EN_BOTH_MASK, 0);

	if (wfhw->rate) {
		regmap_write(v4->map, PWMV4_REG_PERIOD, wfhw->period);
		regmap_write(v4->map, PWMV4_REG_DUTY, wfhw->duty);
		regmap_write(v4->map, PWMV4_REG_OFFSET, wfhw->offset);
	}
	regmap_write(v4->map, PWMV4_REG_CTRL, PWMV4_CTRL_CONT_FLAGS);
	regmap_write(v4->map, PWMV4_REG_ENABLE, PWMV4_CTRL_UPDATE_EN);
	regmap_write(v4->map, PWMV4_REG_ENABLE, enable);

	if (!wfhw->rate && was_enabled) {
		/*
		 * In continuous mode, disabling only takes effect at the end
		 * of the current period. Wait for it before gating the clock,
		 * so the output settles at the configured inactive polarity.
		 * Cap the wait so a very low frequency cannot stall the PWM
		 * subsystem for minutes.
		 */
		delay_us = min(delay_us, 100000ULL);
		if (delay_us)
			fsleep(delay_us);
	}

	if (!wfhw->rate && pc->rate_exclusive) {
		clk_rate_exclusive_put(v4->core);
		clk_disable(v4->core);
		pc->rate_exclusive = false;
	}

	return 0;
}

static const struct pwm_ops rockchip_pwm_v4_ops = {
	.sizeof_wfhw = sizeof(struct rockchip_pwm_v4_wf),
	.round_waveform_tohw = rockchip_pwm_v4_round_wf_tohw,
	.round_waveform_fromhw = rockchip_pwm_v4_round_wf_fromhw,
	.read_waveform = rockchip_pwm_v4_read_wf,
	.write_waveform = rockchip_pwm_v4_write_wf,
};

static const struct rockchip_pwm_data pwm_data_v1 = {
	.regs = {
		.duty = 0x04,
		.period = 0x08,
		.cntr = 0x00,
		.ctrl = 0x0c,
	},
	.prescaler = 2,
	.supports_polarity = false,
	.supports_lock = false,
	.enable_conf = PWM_CTRL_OUTPUT_EN | PWM_CTRL_TIMER_EN,
	.ops = &rockchip_pwm_ops,
};

static const struct rockchip_pwm_data pwm_data_v2 = {
	.regs = {
		.duty = 0x08,
		.period = 0x04,
		.cntr = 0x00,
		.ctrl = 0x0c,
	},
	.prescaler = 1,
	.supports_polarity = true,
	.supports_lock = false,
	.enable_conf = PWM_OUTPUT_LEFT | PWM_LP_DISABLE | PWM_ENABLE |
		       PWM_CONTINUOUS,
	.ops = &rockchip_pwm_ops,
};

static const struct rockchip_pwm_data pwm_data_vop = {
	.regs = {
		.duty = 0x08,
		.period = 0x04,
		.cntr = 0x0c,
		.ctrl = 0x00,
	},
	.prescaler = 1,
	.supports_polarity = true,
	.supports_lock = false,
	.enable_conf = PWM_OUTPUT_LEFT | PWM_LP_DISABLE | PWM_ENABLE |
		       PWM_CONTINUOUS,
	.ops = &rockchip_pwm_ops,
};

static const struct rockchip_pwm_data pwm_data_v3 = {
	.regs = {
		.duty = 0x08,
		.period = 0x04,
		.cntr = 0x00,
		.ctrl = 0x0c,
	},
	.prescaler = 1,
	.supports_polarity = true,
	.supports_lock = true,
	.enable_conf = PWM_OUTPUT_LEFT | PWM_LP_DISABLE | PWM_ENABLE |
		       PWM_CONTINUOUS,
	.ops = &rockchip_pwm_ops,
};

static const struct rockchip_pwm_data pwm_data_v4 = {
	.ops = &rockchip_pwm_v4_ops,
};

static const struct of_device_id rockchip_pwm_dt_ids[] = {
	{ .compatible = "rockchip,rk2928-pwm", .data = &pwm_data_v1},
	{ .compatible = "rockchip,rk3288-pwm", .data = &pwm_data_v2},
	{ .compatible = "rockchip,vop-pwm", .data = &pwm_data_vop},
	{ .compatible = "rockchip,rk3328-pwm", .data = &pwm_data_v3},
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rockchip_pwm_dt_ids);

static const struct platform_device_id rockchip_pwm_driver_ids[] = {
	{ .name = "rockchip-pwm-v4-output", .driver_data = (kernel_ulong_t)&pwm_data_v4 },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(platform, rockchip_pwm_driver_ids);

static int rockchip_pwm_probe_v4(struct platform_device *pdev,
				 struct pwm_chip *chip)
{
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);
	struct rockchip_pwm_v4 *v4 = dev_get_drvdata(pdev->dev.parent);
	struct device *dev = &pdev->dev;
	bool enabled;
	int ret;

	if (!v4)
		return dev_err_probe(dev, -ENODEV, "missing parent PWMv4 core data\n");

	pc->v4 = v4;

	ret = rockchip_pwm_v4_is_enabled(pc, &enabled);
	if (ret)
		return ret;

	if (enabled) {
		ret = clk_enable(v4->core);
		if (ret)
			return ret;

		ret = clk_rate_exclusive_get(v4->core);
		if (ret) {
			clk_disable(v4->core);
			return ret;
		}

		pc->rate_exclusive = true;
	}

	platform_set_drvdata(pdev, chip);

	platform_device_set_of_node_from_dev(pdev, dev->parent);

	ret = pwmchip_add(chip);
	if (ret < 0) {
		dev_err_probe(dev, ret, "pwmchip_add() failed\n");
		if (pc->rate_exclusive) {
			clk_rate_exclusive_put(v4->core);
			clk_disable(v4->core);
			pc->rate_exclusive = false;
		}
		return ret;
	}

	return 0;
}

static int rockchip_pwm_probe(struct platform_device *pdev)
{
	struct pwm_chip *chip;
	struct rockchip_pwm_chip *pc;
	const struct platform_device_id *id;
	u32 enable_conf, ctrl;
	bool enabled;
	int ret, count;

	chip = devm_pwmchip_alloc(&pdev->dev, 1, sizeof(*pc));
	if (IS_ERR(chip))
		return PTR_ERR(chip);
	pc = to_rockchip_pwm_chip(chip);

	pc->data = device_get_match_data(&pdev->dev);
	if (!pc->data) {
		id = platform_get_device_id(pdev);
		if (!id)
			return -ENODEV;

		pc->data = (const void *)id->driver_data;
	}
	chip->ops = pc->data->ops;

	if (chip->ops == &rockchip_pwm_v4_ops)
		return rockchip_pwm_probe_v4(pdev, chip);

	pc->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(pc->base))
		return PTR_ERR(pc->base);

	pc->clk = devm_clk_get(&pdev->dev, "pwm");
	if (IS_ERR(pc->clk)) {
		pc->clk = devm_clk_get(&pdev->dev, NULL);
		if (IS_ERR(pc->clk))
			return dev_err_probe(&pdev->dev, PTR_ERR(pc->clk),
					     "Can't get PWM clk\n");
	}

	count = of_count_phandle_with_args(pdev->dev.of_node,
					   "clocks", "#clock-cells");
	if (count == 2)
		pc->pclk = devm_clk_get(&pdev->dev, "pclk");
	else
		pc->pclk = pc->clk;

	if (IS_ERR(pc->pclk))
		return dev_err_probe(&pdev->dev, PTR_ERR(pc->pclk), "Can't get APB clk\n");

	ret = clk_prepare_enable(pc->clk);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "Can't prepare enable PWM clk\n");

	ret = clk_prepare_enable(pc->pclk);
	if (ret) {
		dev_err_probe(&pdev->dev, ret, "Can't prepare enable APB clk\n");
		goto err_clk;
	}

	platform_set_drvdata(pdev, chip);

	enable_conf = pc->data->enable_conf;
	ctrl = readl_relaxed(pc->base + pc->data->regs.ctrl);
	enabled = (ctrl & enable_conf) == enable_conf;

	ret = pwmchip_add(chip);
	if (ret < 0) {
		dev_err_probe(&pdev->dev, ret, "pwmchip_add() failed\n");
		goto err_pclk;
	}

	/* Keep the PWM clk enabled if the PWM appears to be up and running. */
	if (!enabled)
		clk_disable(pc->clk);

	clk_disable(pc->pclk);

	return 0;

err_pclk:
	clk_disable_unprepare(pc->pclk);
err_clk:
	clk_disable_unprepare(pc->clk);

	return ret;
}

static void rockchip_pwm_remove(struct platform_device *pdev)
{
	struct pwm_chip *chip = platform_get_drvdata(pdev);
	struct rockchip_pwm_chip *pc = to_rockchip_pwm_chip(chip);

	pwmchip_remove(chip);

	if (chip->ops == &rockchip_pwm_v4_ops) {
		if (pc->rate_exclusive) {
			clk_rate_exclusive_put(pc->v4->core);
			clk_disable(pc->v4->core);
			pc->rate_exclusive = false;
		}

		return;
	}

	clk_unprepare(pc->pclk);
	clk_unprepare(pc->clk);
}

static struct platform_driver rockchip_pwm_driver = {
	.driver = {
		.name = "rockchip-pwm",
		.of_match_table = rockchip_pwm_dt_ids,
	},
	.probe = rockchip_pwm_probe,
	.remove = rockchip_pwm_remove,
	.id_table = rockchip_pwm_driver_ids,
};
module_platform_driver(rockchip_pwm_driver);

MODULE_AUTHOR("Beniamino Galvani <b.galvani@gmail.com>");
MODULE_DESCRIPTION("Rockchip SoC PWM driver");
MODULE_LICENSE("GPL v2");
