// SPDX-License-Identifier: GPL-2.0
/*
 * CPU frequency scaling for Amlogic S4 (S905W2/S805X2/S905Y4).
 *
 * The CPU clock registers (sys_pll and the cpu_clk mux/divider) are owned by
 * BL31 and can only be changed through SMC calls. Frequencies up to 1 GHz come
 * from the fclk based dynamic divider path, higher ones from sys_pll.
 *
 * The CPU voltage is produced by a PWM output that the bootloader already
 * runs from the 24 MHz crystal with a 36 count period. Only the high/low
 * counts are rewritten here (one 32-bit write, applied at the next period), so
 * the PWM clock tree is never touched. One count of high time is worth 10 mV:
 * voltage = 1049 mV - 10 mV * high_counts.
 */

#include <linux/arm-smccc.h>
#include <linux/bitfield.h>
#include <linux/cpu.h>
#include <linux/cpufreq.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_opp.h>

#define S4_SMC_PLL_CLK		0x82000098
#define S4_SMC_CPU_CLK		0x82000099

#define SECID_SYS0_DCO_PLL	0
#define SECID_SYS0_DCO_PLL_DIS	1
#define SECID_SYS0_PLL_OD	2
#define SECID_CPU_CLK_SEL	6
#define SECID_CPU_CLK_RD	7
#define SECID_CPU_CLK_DYN	8

#define CPU_CLK_SEL_SHIFT	11
#define SYS_PLL_OD_SHIFT	16
#define SYS_PLL_OD_MASK		0x7

#define PWM_PERIOD_COUNTS	36
#define PWM_HIGH_MASK		GENMASK(31, 16)
#define PWM_LOW_MASK		GENMASK(15, 0)
#define PWM_VOLT_MAX_UV		1049000
#define PWM_VOLT_STEP_UV	10000
#define PWM_MIN_HIGH		1
#define PWM_MAX_HIGH		(PWM_PERIOD_COUNTS - 1)

#define SAFE_FREQ_KHZ		1000000
#define SAFE_VOLT_UV		769000

struct s4_dyn_rate {
	unsigned int khz;
	unsigned int pre_mux;
	unsigned int post_mux;
	unsigned int div;
};

struct s4_pll_rate {
	unsigned int khz;
	unsigned int m;
	unsigned int od;
};

static const struct s4_dyn_rate s4_dyn_rates[] = {
	{ 100000, 1, 1, 9 },
	{ 250000, 1, 1, 3 },
	{ 500000, 1, 1, 1 },
	{ 666666, 2, 0, 0 },
	{ 1000000, 1, 0, 0 },
};

/* DCO = 24 MHz * m (n = 1), output = DCO >> od */
static const struct s4_pll_rate s4_pll_rates[] = {
	{ 1200000, 200, 2 },
	{ 1404000, 234, 2 },
	{ 1500000, 125, 1 },
	{ 1608000, 134, 1 },
	{ 1704000, 142, 1 },
	{ 1800000, 150, 1 },
};

struct s4_cpufreq {
	struct device *cpu_dev;
	void __iomem *pwm;
	unsigned int cur_khz;
	unsigned int cur_uv;
};

static struct s4_cpufreq *s4_priv;

static unsigned long s4_smc(u32 fn, unsigned long id, unsigned long a,
			    unsigned long b, unsigned long c)
{
	struct arm_smccc_res res;

	arm_smccc_smc(fn, id, a, b, c, 0, 0, 0, &res);

	return res.a0;
}

static void s4_cpu_clk_select(unsigned int sel)
{
	s4_smc(S4_SMC_CPU_CLK, SECID_CPU_CLK_SEL, BIT(CPU_CLK_SEL_SHIFT),
	       sel << CPU_CLK_SEL_SHIFT, 0);
}

static void s4_cpu_dyn_set(unsigned int pre, unsigned int post, unsigned int div)
{
	s4_smc(S4_SMC_CPU_CLK, SECID_CPU_CLK_DYN, pre, post, div);
}

static int s4_set_freq(unsigned int khz)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(s4_dyn_rates); i++) {
		if (s4_dyn_rates[i].khz != khz)
			continue;

		s4_cpu_dyn_set(s4_dyn_rates[i].pre_mux, s4_dyn_rates[i].post_mux,
			       s4_dyn_rates[i].div);
		s4_cpu_clk_select(0);
		return 0;
	}

	for (i = 0; i < ARRAY_SIZE(s4_pll_rates); i++) {
		if (s4_pll_rates[i].khz != khz)
			continue;

		/* Park the CPU on the 1 GHz dynamic path while sys_pll changes */
		s4_cpu_dyn_set(1, 0, 0);
		s4_cpu_clk_select(0);
		udelay(10);

		s4_smc(S4_SMC_PLL_CLK, SECID_SYS0_DCO_PLL_DIS, 0, 0, 0);
		s4_smc(S4_SMC_PLL_CLK, SECID_SYS0_DCO_PLL, s4_pll_rates[i].m, 1, 0);
		s4_smc(S4_SMC_PLL_CLK, SECID_SYS0_PLL_OD,
		       SYS_PLL_OD_MASK << SYS_PLL_OD_SHIFT,
		       s4_pll_rates[i].od << SYS_PLL_OD_SHIFT, 0);
		udelay(200);

		s4_cpu_clk_select(1);
		return 0;
	}

	return -EINVAL;
}

static unsigned int s4_pwm_read_uv(struct s4_cpufreq *priv)
{
	u32 val = readl(priv->pwm);
	unsigned int hi = FIELD_GET(PWM_HIGH_MASK, val) + 1;
	unsigned int lo = FIELD_GET(PWM_LOW_MASK, val) + 1;

	if (hi + lo != PWM_PERIOD_COUNTS)
		return 0;

	return PWM_VOLT_MAX_UV - PWM_VOLT_STEP_UV * hi;
}

static int s4_pwm_set_uv(struct s4_cpufreq *priv, unsigned int uv)
{
	unsigned int hi;

	if (uv > PWM_VOLT_MAX_UV || (PWM_VOLT_MAX_UV - uv) % PWM_VOLT_STEP_UV)
		return -EINVAL;

	hi = (PWM_VOLT_MAX_UV - uv) / PWM_VOLT_STEP_UV;
	if (hi < PWM_MIN_HIGH || hi > PWM_MAX_HIGH)
		return -EINVAL;

	writel(FIELD_PREP(PWM_HIGH_MASK, hi - 1) |
	       FIELD_PREP(PWM_LOW_MASK, PWM_PERIOD_COUNTS - hi - 1), priv->pwm);
	priv->cur_uv = uv;
	usleep_range(500, 1000);

	return 0;
}

static int s4_cpufreq_target_index(struct cpufreq_policy *policy,
				   unsigned int index)
{
	struct s4_cpufreq *priv = s4_priv;
	unsigned int khz = policy->freq_table[index].frequency;
	unsigned long freq = khz * 1000UL;
	struct dev_pm_opp *opp;
	unsigned long uv;
	int ret;

	opp = dev_pm_opp_find_freq_exact(priv->cpu_dev, freq, true);
	if (IS_ERR(opp))
		return PTR_ERR(opp);
	uv = dev_pm_opp_get_voltage(opp);
	dev_pm_opp_put(opp);

	if (khz > priv->cur_khz && uv > priv->cur_uv) {
		ret = s4_pwm_set_uv(priv, uv);
		if (ret)
			return ret;
	}

	ret = s4_set_freq(khz);
	if (ret)
		return ret;

	if (khz < priv->cur_khz && uv < priv->cur_uv) {
		ret = s4_pwm_set_uv(priv, uv);
		if (ret)
			dev_warn(priv->cpu_dev, "failed to lower voltage: %d\n", ret);
	}

	priv->cur_khz = khz;

	return 0;
}

static unsigned int s4_cpufreq_get(unsigned int cpu)
{
	return s4_priv->cur_khz;
}

static int s4_cpufreq_init(struct cpufreq_policy *policy)
{
	struct s4_cpufreq *priv = s4_priv;
	struct cpufreq_frequency_table *table;
	int ret;

	ret = dev_pm_opp_of_get_sharing_cpus(priv->cpu_dev, policy->cpus);
	if (ret)
		cpumask_setall(policy->cpus);

	ret = dev_pm_opp_init_cpufreq_table(priv->cpu_dev, &table);
	if (ret)
		return ret;

	policy->freq_table = table;
	policy->cpuinfo.transition_latency = 500 * NSEC_PER_USEC;
	policy->cur = priv->cur_khz;

	return 0;
}

static void s4_cpufreq_exit(struct cpufreq_policy *policy)
{
	dev_pm_opp_free_cpufreq_table(s4_priv->cpu_dev, &policy->freq_table);
}

static struct cpufreq_driver s4_cpufreq_driver = {
	.name		= "meson-s4",
	.flags		= CPUFREQ_NEED_INITIAL_FREQ_CHECK | CPUFREQ_IS_COOLING_DEV,
	.verify		= cpufreq_generic_frequency_table_verify,
	.target_index	= s4_cpufreq_target_index,
	.get		= s4_cpufreq_get,
	.init		= s4_cpufreq_init,
	.exit		= s4_cpufreq_exit,
	.register_em	= cpufreq_register_em_with_opp,
};

static int s4_cpufreq_probe(struct platform_device *pdev)
{
	struct s4_cpufreq *priv;
	unsigned int cur_uv;
	int ret;

	if (s4_smc(S4_SMC_CPU_CLK, SECID_CPU_CLK_RD, 0, 0, 0) == ~0UL)
		return -ENODEV;

	priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->cpu_dev = get_cpu_device(0);
	if (!priv->cpu_dev)
		return -ENODEV;

	priv->pwm = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(priv->pwm))
		return PTR_ERR(priv->pwm);

	/* Only trust a PWM state laid out like the bootloader leaves it */
	cur_uv = s4_pwm_read_uv(priv);
	if (!cur_uv) {
		dev_err(&pdev->dev, "unexpected PWM state 0x%08x, not scaling\n",
			readl(priv->pwm));
		return -ENODEV;
	}
	priv->cur_uv = cur_uv;
	dev_info(&pdev->dev, "CPU voltage is %u uV\n", cur_uv);

	ret = dev_pm_opp_of_cpumask_add_table(cpu_possible_mask);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "failed to add the OPP table\n");

	/* Settle on a known state: 1 GHz on the dynamic path, voltage never below its OPP */
	s4_priv = priv;
	if (cur_uv < SAFE_VOLT_UV) {
		ret = s4_pwm_set_uv(priv, SAFE_VOLT_UV);
		if (ret)
			goto remove_opp;
	}

	ret = s4_set_freq(SAFE_FREQ_KHZ);
	if (ret)
		goto remove_opp;
	priv->cur_khz = SAFE_FREQ_KHZ;

	ret = cpufreq_register_driver(&s4_cpufreq_driver);
	if (ret) {
		dev_err(&pdev->dev, "failed to register the cpufreq driver: %d\n", ret);
		goto remove_opp;
	}

	return 0;

remove_opp:
	s4_priv = NULL;
	dev_pm_opp_of_cpumask_remove_table(cpu_possible_mask);
	return ret;
}

static const struct of_device_id s4_cpufreq_of_match[] = {
	{ .compatible = "amlogic,s4-cpufreq" },
	{ }
};
MODULE_DEVICE_TABLE(of, s4_cpufreq_of_match);

static struct platform_driver s4_cpufreq_pdrv = {
	.driver = {
		.name = "meson-s4-cpufreq",
		.of_match_table = s4_cpufreq_of_match,
	},
	.probe = s4_cpufreq_probe,
};
module_platform_driver(s4_cpufreq_pdrv);

MODULE_DESCRIPTION("Amlogic S4 CPUFreq driver");
MODULE_LICENSE("GPL");
