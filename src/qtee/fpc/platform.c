// SPDX-License-Identifier: GPL-2.0-only
/*
 * K81A 侧边指纹共用的电源、复位和中断。保留原厂 fpc1540 的属性约定，
 * 传感器数据留给安全端处理，普通内核不接管指纹 SPI。
 */
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeirq.h>
#include <linux/regulator/consumer.h>
#include "platform.h"

extern const u8 elish_fpc_begin[], elish_fpc_end[];
static int overlay;

/* 统一镜像使用 none，同时注册两厂接口，不以历史缓存限定本次探测。 */
static char vendor[16] = "none";
module_param_string(vendor, vendor, sizeof(vendor), 0444);

static irqreturn_t fpc_irq(int irq, void *data)
{
	struct elish_fpc *fp = data;

	if (READ_ONCE(fp->goodix_active)) {
		goodix_irq(fp);
		return IRQ_HANDLED;
	}
	/* 原厂 fpc1540 每次中断均持 2s 唤醒锁，避免 wait_finger_lost 与采集期落回 s2idle。 */
	if (device_may_wakeup(fp->dev))
		pm_wakeup_event(fp->dev, 2000);
	sysfs_notify(&fp->dev->kobj, NULL, "irq");
	return IRQ_HANDLED;
}

static void fpc_hw_reset_pulse(struct elish_fpc *fp)
{
	/* 原厂 fpc1540 hw_reset 的高(100-200us)、低(5-5.1ms)、高(5-5.1ms)复位移位时序（低有效）。 */
	gpiod_set_value_cansleep(fp->reset, 0);
	usleep_range(100, 200);
	gpiod_set_value_cansleep(fp->reset, 1);
	usleep_range(5000, 5100);
	gpiod_set_value_cansleep(fp->reset, 0);
	usleep_range(5000, 5100);
}

void elish_fp_listen(struct elish_fpc *fp, bool on)
{
	if (fp->listening == on)
		return;
	if (on)
		enable_irq(fp->irq);
	else
		disable_irq(fp->irq);
	fp->listening = on;
}

static int fpc_power(struct elish_fpc *fp, bool on)
{
	int ret;

	if (fp->powered == on)
		return 0;
	/* reset-gpios 低有效，逻辑 1 表示保持复位。 */
	gpiod_set_value_cansleep(fp->reset, 1);
	if (on) {
		ret = regulator_set_load(fp->supply, 100000);
		if (ret)
			return ret;
		ret = regulator_enable(fp->supply);
		if (ret) {
			regulator_set_load(fp->supply, 0);
			return ret;
		}
		usleep_range(100, 1000);
		/* 与原厂 device_prepare(enable) 一致：上电稳定后必须执行完整 5ms 硬件复位，
		 * 确保 FPC1540 模拟前端与电容基线完成初始化后再交由 QTEE 采集。 */
		fpc_hw_reset_pulse(fp);
	} else {
		usleep_range(100, 1000);
		ret = regulator_disable(fp->supply);
		if (ret)
			return ret;
		regulator_set_load(fp->supply, 0);
	}
	fp->powered = on;
	return 0;
}

static ssize_t power_cfg_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	/* FPC 只接 L4C，不接受另一种供电配置。 */
	if (!sysfs_streq(buf, "1V8"))
		return -EINVAL;
	return count;
}
static DEVICE_ATTR_WO(power_cfg);

static ssize_t request_vreg_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct elish_fpc *fp = dev_get_drvdata(dev);
	int ret = 0;

	guard(mutex)(&fp->lock);
	if (fp->goodix_active)
		return -EBUSY;
	if (sysfs_streq(buf, "enable")) {
		elish_fp_listen(fp, true);
	} else if (sysfs_streq(buf, "disable")) {
		elish_fp_listen(fp, false);
		WRITE_ONCE(fp->fingerdown_wait, false);
		ret = fpc_power(fp, false);
	} else {
		return -EINVAL;
	}
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(request_vreg);

static ssize_t device_prepare_store(struct device *dev, struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct elish_fpc *fp = dev_get_drvdata(dev);
	bool on = sysfs_streq(buf, "enable");
	int ret;

	if (!on && !sysfs_streq(buf, "disable"))
		return -EINVAL;
	guard(mutex)(&fp->lock);
	if (fp->goodix_active)
		return -EBUSY;
	ret = fpc_power(fp, on);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(device_prepare);

static ssize_t hw_reset_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct elish_fpc *fp = dev_get_drvdata(dev);

	if (!sysfs_streq(buf, "reset"))
		return -EINVAL;
	guard(mutex)(&fp->lock);
	if (!fp->powered)
		return -EHOSTDOWN;
	fpc_hw_reset_pulse(fp);
	return count;
}
static DEVICE_ATTR_WO(hw_reset);

static ssize_t irq_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct elish_fpc *fp = dev_get_drvdata(dev);
	int value = gpiod_get_value_cansleep(fp->line);

	return value < 0 ? value : sysfs_emit(buf, "%d\n", value);
}

/* 与 fpc1540 的 irq_ack 一致，写入只表示 HAL 已读事件，传感器由 TA 清中断。 */
static ssize_t irq_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	dev_dbg(dev, "IRQ acknowledged by HAL\n");
	return count;
}
static DEVICE_ATTR_RW(irq);

static ssize_t irq_enable_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct elish_fpc *fp = dev_get_drvdata(dev);
	bool on = sysfs_streq(buf, "enable");

	if (!on && !sysfs_streq(buf, "disable"))
		return -EINVAL;
	guard(mutex)(&fp->lock);
	if (fp->goodix_active)
		return -EBUSY;
	elish_fp_listen(fp, on);
	return count;
}
static DEVICE_ATTR_WO(irq_enable);

static ssize_t wakeup_enable_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct elish_fpc *fp = dev_get_drvdata(dev);
	bool on = sysfs_streq(buf, "enable");
	int ret;

	if (!on && !sysfs_streq(buf, "disable"))
		return -EINVAL;
	/* 这是状态开关。原厂 HAL 每轮采集都写 enable，同一状态不能重复注册唤醒源。 */
	guard(mutex)(&fp->lock);
	if (fp->goodix_active)
		return -EBUSY;
	if (device_may_wakeup(dev) == on)
		return count;
	ret = device_set_wakeup_enable(dev, on);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(wakeup_enable);

static ssize_t fingerdown_wait_store(struct device *dev, struct device_attribute *attr,
				     const char *buf, size_t count)
{
	struct elish_fpc *fp = dev_get_drvdata(dev);
	bool on = sysfs_streq(buf, "enable");

	if (!on && !sysfs_streq(buf, "disable"))
		return -EINVAL;
	guard(mutex)(&fp->lock);
	if (fp->goodix_active)
		return -EBUSY;
	WRITE_ONCE(fp->fingerdown_wait, on);
	return count;
}
static DEVICE_ATTR_WO(fingerdown_wait);

static struct attribute *fpc_attrs[] = {
	&dev_attr_power_cfg.attr, &dev_attr_request_vreg.attr,
	&dev_attr_device_prepare.attr, &dev_attr_hw_reset.attr,
	&dev_attr_irq.attr, &dev_attr_irq_enable.attr, &dev_attr_wakeup_enable.attr,
	&dev_attr_fingerdown_wait.attr, NULL,
};
ATTRIBUTE_GROUPS(fpc);

static int fpc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct elish_fpc *fp;
	int ret;

	fp = devm_kzalloc(dev, sizeof(*fp), GFP_KERNEL);
	if (!fp)
		return -ENOMEM;
	fp->dev = dev;
	mutex_init(&fp->lock);
	fp->supply = devm_regulator_get(dev, "fp_vdd_vreg");
	if (IS_ERR(fp->supply))
		return dev_err_probe(dev, PTR_ERR(fp->supply), "L4C unavailable\n");
	ret = regulator_set_load(fp->supply, 100000);
	if (ret)
		return ret;
	fp->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(fp->reset))
		return dev_err_probe(dev, PTR_ERR(fp->reset), "reset unavailable\n");
	fp->line = devm_gpiod_get(dev, "irq", GPIOD_IN);
	if (IS_ERR(fp->line))
		return dev_err_probe(dev, PTR_ERR(fp->line), "irq unavailable\n");
	fp->irq = gpiod_to_irq(fp->line);
	if (fp->irq < 0)
		return fp->irq;
	platform_set_drvdata(pdev, fp);
	ret = devm_request_threaded_irq(dev, fp->irq, NULL, fpc_irq,
					IRQF_TRIGGER_RISING | IRQF_ONESHOT | IRQF_NO_AUTOEN,
					"fpc1540", fp);
	if (ret)
		return ret;
	/* 由系统挂起流程管理唤醒 IRQ，不在指纹中断里直接操作显示面板。 */
	device_set_wakeup_capable(dev, true);
	ret = devm_pm_set_wake_irq(dev, fp->irq);
	if (ret) {
		device_set_wakeup_capable(dev, false);
		return ret;
	}
	if (!strcmp(vendor, "fpc"))
		return 0;
	ret = goodix_register(fp);
	if (ret && strcmp(vendor, "goodix") && ret != -EPROBE_DEFER) {
		dev_warn(dev, "Goodix unavailable (%d), retaining FPC interface\n", ret);
		return 0;
	}
	return ret;
}

static void fpc_remove(struct platform_device *pdev)
{
	struct elish_fpc *fp = platform_get_drvdata(pdev);

	elish_fp_listen(fp, false);
	device_init_wakeup(&pdev->dev, false);
	fpc_power(fp, false);
	regulator_set_load(fp->supply, 0);
}

static const struct of_device_id fpc_ids[] = {
	{ .compatible = "fpc,fpc1020" }, {}
};
static struct platform_driver fpc_driver = {
	.probe = fpc_probe,
	.remove = fpc_remove,
	.driver = {
		.name = "elish-fpc",
		.suppress_bind_attrs = true,
		.of_match_table = fpc_ids,
		.dev_groups = fpc_groups,
	},
};

static int __init fpc_init(void)
{
	int ret;

	if (!of_machine_is_compatible("xiaomi,elish"))
		return -ENODEV;
	if (!strcmp(vendor, "goodix"))
		fpc_driver.driver.dev_groups = NULL;
	else if (strcmp(vendor, "fpc") && strcmp(vendor, "none"))
		return -EINVAL;
	ret = platform_driver_register(&fpc_driver);
	if (ret)
		return ret;
	ret = of_overlay_fdt_apply(elish_fpc_begin, elish_fpc_end - elish_fpc_begin,
				   &overlay, NULL);
	if (ret)
		platform_driver_unregister(&fpc_driver);
	return ret;
}

static void __exit fpc_exit(void)
{
	platform_driver_unregister(&fpc_driver);
	of_overlay_remove(&overlay);
}
module_init(fpc_init);
module_exit(fpc_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Xiaomi elish shared FPC / Goodix platform resources");
