// SPDX-License-Identifier: GPL-2.0-only
/*
 * elish_pogo_kb_mon.c — 小米平板 5 Pro (elish) 官方磁吸键盘 (Pogo Pin) MCU 上电与监测
 *
 * 探测时拉高 vdd 给板载 USB 键盘 MCU 上电，并释放 rst 复位；之后仅监测接入中断与 GPIO 状态。
 */

#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

struct elish_pogo_kb {
	struct gpio_desc *in_irq_gpio;
	struct gpio_desc *rst_gpio;
	struct gpio_desc *vdd_gpio;
	int irq;
	atomic_t irq_count;
};

static irqreturn_t elish_pogo_irq_handler(int irq, void *data)
{
	struct elish_pogo_kb *kb = data;

	atomic_inc(&kb->irq_count);
	return IRQ_HANDLED;
}

static ssize_t attached_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct elish_pogo_kb *kb = dev_get_drvdata(dev);
	int v = kb->in_irq_gpio ? gpiod_get_value_cansleep(kb->in_irq_gpio) : -1;

	return sysfs_emit(buf, "%d\n", v);
}
static DEVICE_ATTR_RO(attached);

static ssize_t irq_count_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct elish_pogo_kb *kb = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&kb->irq_count));
}
static DEVICE_ATTR_RO(irq_count);

static struct attribute *elish_pogo_attrs[] = {
	&dev_attr_attached.attr,
	&dev_attr_irq_count.attr,
	NULL,
};
ATTRIBUTE_GROUPS(elish_pogo);

static int elish_pogo_probe(struct platform_device *pdev)
{
	struct elish_pogo_kb *kb;
	int ret;

	kb = devm_kzalloc(&pdev->dev, sizeof(*kb), GFP_KERNEL);
	if (!kb)
		return -ENOMEM;

	kb->in_irq_gpio = devm_gpiod_get_optional(&pdev->dev, "in-irq", GPIOD_IN);
	if (IS_ERR(kb->in_irq_gpio))
		return PTR_ERR(kb->in_irq_gpio);
	/*
	 * GPIO127 enables the MCU's 3.3 V and switched 1.8 V rails. Keep reset
	 * asserted while the rails come up, then release it as the vendor
	 * driver does (vdd high -> reset low -> reset high).
	 */
	kb->vdd_gpio = devm_gpiod_get_optional(&pdev->dev, "vdd", GPIOD_OUT_HIGH);
	if (IS_ERR(kb->vdd_gpio)) {
		dev_warn(&pdev->dev, "pogo vdd gpio unavailable: %ld\n",
			 PTR_ERR(kb->vdd_gpio));
		kb->vdd_gpio = NULL;
	}
	kb->rst_gpio = devm_gpiod_get_optional(&pdev->dev, "rst", GPIOD_OUT_LOW);
	if (IS_ERR(kb->rst_gpio)) {
		dev_warn(&pdev->dev, "pogo rst gpio unavailable: %ld\n",
			 PTR_ERR(kb->rst_gpio));
		kb->rst_gpio = NULL;
	}

	platform_set_drvdata(pdev, kb);

	/*
	 * Match the hardware-verified Pogo MCU power sequence:
	 * VDD(GPIO127) high -> 80 ms -> reset(GPIO141) low -> 30 ms -> reset high.
	 */
	if (kb->vdd_gpio)
		msleep(80);
	if (kb->rst_gpio) {
		gpiod_set_value_cansleep(kb->rst_gpio, 0);
		msleep(30);
		gpiod_set_value_cansleep(kb->rst_gpio, 1);
		msleep(20);
	} else if (kb->vdd_gpio) {
		msleep(20);
	}

	if (kb->in_irq_gpio) {
		kb->irq = gpiod_to_irq(kb->in_irq_gpio);
		if (kb->irq > 0) {
			ret = devm_request_threaded_irq(&pdev->dev, kb->irq, NULL,
							elish_pogo_irq_handler,
							IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
							"elish-pogo-kb", kb);
			if (ret)
				dev_warn(&pdev->dev, "pogo irq request failed: %d\n", ret);
		}
	}

	dev_info(&pdev->dev, "elish Pogo Pin keyboard MCU powered (vdd=%d rst=%d attached=%d irq=%d)\n",
		 kb->vdd_gpio ? gpiod_get_value_cansleep(kb->vdd_gpio) : -1,
		 kb->rst_gpio ? gpiod_get_value_cansleep(kb->rst_gpio) : -1,
		 kb->in_irq_gpio ? gpiod_get_value_cansleep(kb->in_irq_gpio) : -1, kb->irq);
	return 0;
}

static const struct of_device_id elish_pogo_of_match[] = {
	{ .compatible = "xiaomi,keyboard" },
	{ }
};
MODULE_DEVICE_TABLE(of, elish_pogo_of_match);

static struct platform_driver elish_pogo_driver = {
	.driver = {
		.name = "elish-pogo-kb-mon",
		.of_match_table = elish_pogo_of_match,
		.dev_groups = elish_pogo_groups,
	},
	.probe = elish_pogo_probe,
};
module_platform_driver(elish_pogo_driver);

MODULE_DESCRIPTION("Xiaomi Pad 5 Pro (elish) Pogo Pin Keyboard MCU Power and Monitor");
MODULE_LICENSE("GPL");
