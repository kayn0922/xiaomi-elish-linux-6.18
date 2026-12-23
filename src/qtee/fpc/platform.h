#ifndef ELISH_FINGERPRINT_PLATFORM_H
#define ELISH_FINGERPRINT_PLATFORM_H

#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <drm/drm_panel.h>

/* 两个原厂 ABI 共用一份 GPIO/IRQ 所有权。只有 HAL 打开设备后才供电。 */
struct elish_fpc {
	struct device *dev;
	struct gpio_desc *reset, *line;
	struct regulator *supply;
	struct mutex lock;
	int irq;
	bool powered;
	bool listening;
	bool fingerdown_wait;
	struct regulator *goodix_supply;
	struct miscdevice goodix;
	struct drm_panel_follower display;
	bool goodix_active;
	bool goodix_powered;
	bool goodix_wakeup_added;
};

void elish_fp_listen(struct elish_fpc *fp, bool on);
int goodix_register(struct elish_fpc *fp);
void goodix_irq(struct elish_fpc *fp);

#endif
