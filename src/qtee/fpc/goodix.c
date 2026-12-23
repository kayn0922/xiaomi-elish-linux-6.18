/* K81A 的 Goodix 平台接口，ABI 对照 MiCode elish-r-oss 的
 * drivers/input/fingerprint/goodix/gf_spi.h。SPI 和比对留在原厂安全端。
 */
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/regulator/consumer.h>
#include <linux/security.h>
#include <net/netlink.h>
#include "platform.h"

#define GF_NETLINK 25
#define GF_EVENT_IRQ 1
#define GF_EVENT_BLACK 2
#define GF_EVENT_UNBLACK 3
#define GF_INIT _IOR('g', 0, u8)
#define GF_EXIT _IO('g', 1)
#define GF_RESET _IO('g', 2)
#define GF_ENABLE_IRQ _IO('g', 3)
#define GF_DISABLE_IRQ _IO('g', 4)
#define GF_ENABLE_CLOCK _IOW('g', 5, u32)
#define GF_DISABLE_CLOCK _IO('g', 6)
#define GF_ENABLE_POWER _IO('g', 7)
#define GF_DISABLE_POWER _IO('g', 8)
#define GF_SLEEP _IO('g', 10)
#define GF_FW_INFO _IOR('g', 11, u8)
#define GF_REMOVE _IO('g', 12)
#define GF_CHIP_INFO _IOW('g', 13, u8[8])

/* 原厂协议只有一个指纹 HAL 和一个单播端点。注册包不含传感器数据，
 * 不读取用户提供的 PID，也不把 IRQ 发送给另一个进程。 */
static struct sock *events;
static u32 hal_sid;
static pid_t owner;
static u32 portid;

static bool goodix_caller(void)
{
	u32 sid;

	security_cred_getsecid(current_cred(), &sid);
	return sid == hal_sid && uid_eq(current_euid(), KUIDT_INIT(1000));
}

static void goodix_subscribe(struct sk_buff *skb)
{
	if (skb->len != 32 || !nlmsg_ok(nlmsg_hdr(skb), skb->len) ||
	    nlmsg_hdr(skb)->nlmsg_len != skb->len || !goodix_caller() ||
	    task_tgid_vnr(current) != READ_ONCE(owner))
		return;
	WRITE_ONCE(portid, NETLINK_CB(skb).portid);
}

static void goodix_event(u8 code)
{
	struct nlmsghdr *header;
	struct sk_buff *skb;
	u32 target = READ_ONCE(portid);

	if (!target)
		return;
	skb = nlmsg_new(32, GFP_KERNEL);
	if (!skb)
		return;
	header = nlmsg_put(skb, 0, 0, 0, 32, 0);
	memset(nlmsg_data(header), 0, 32);
	*(u8 *)nlmsg_data(header) = code;
	nlmsg_unicast(events, skb, target);
}

void goodix_irq(struct elish_fpc *fp)
{
	if (device_may_wakeup(fp->dev))
		pm_wakeup_event(fp->dev, 2000);
	goodix_event(GF_EVENT_IRQ);
}

static int goodix_display_on(struct drm_panel_follower *display)
{
	goodix_event(GF_EVENT_UNBLACK);
	return 0;
}

static int goodix_display_off(struct drm_panel_follower *display)
{
	goodix_event(GF_EVENT_BLACK);
	return 0;
}

static const struct drm_panel_follower_funcs goodix_display_ops = {
	.panel_enabled = goodix_display_on,
	.panel_disabling = goodix_display_off,
};

static void goodix_reset(struct elish_fpc *fp)
{
	/* reset-gpios 低有效：物理拉低 3 ms，释放后再等 3 ms。 */
	gpiod_set_value_cansleep(fp->reset, 1);
	usleep_range(3000, 3200);
	gpiod_set_value_cansleep(fp->reset, 0);
	usleep_range(3000, 3200);
}

static int goodix_power(struct elish_fpc *fp, bool on)
{
	int ret;

	if (fp->goodix_powered == on)
		return 0;
	if (on) {
		ret = regulator_enable(fp->goodix_supply);
		if (ret)
			return ret;
		msleep(10);
		goodix_reset(fp);
	} else {
		elish_fp_listen(fp, false);
		gpiod_set_value_cansleep(fp->reset, 1);
		ret = regulator_disable(fp->goodix_supply);
		if (ret)
			return ret;
	}
	fp->goodix_powered = on;
	return 0;
}

static int goodix_open(struct inode *inode, struct file *file)
{
	struct elish_fpc *fp = container_of(file->private_data, struct elish_fpc, goodix);
	bool add_wakeup;
	int ret;

	if (!goodix_caller())
		return -EACCES;
	guard(mutex)(&fp->lock);
	if (fp->goodix_active || fp->powered || fp->listening)
		return -EBUSY;
	/* FPC 探测退出后共享唤醒源可能仍在。重复注册会返回 -EEXIST，
	 * 只在本次打开确实新增时，才由 Goodix 在失败或关闭时撤销。 */
	add_wakeup = !device_may_wakeup(fp->dev);
	if (add_wakeup) {
		ret = device_set_wakeup_enable(fp->dev, true);
		if (ret)
			return ret;
	}
	ret = goodix_power(fp, true);
	if (ret) {
		if (add_wakeup)
			device_set_wakeup_enable(fp->dev, false);
		return ret;
	}
	fp->goodix_wakeup_added = add_wakeup;
	WRITE_ONCE(fp->goodix_active, true);
	WRITE_ONCE(owner, task_tgid_vnr(current));
	file->private_data = fp;
	return 0;
}

static int goodix_release(struct inode *inode, struct file *file)
{
	struct elish_fpc *fp = file->private_data;
	int ret;

	guard(mutex)(&fp->lock);
	WRITE_ONCE(owner, 0);
	WRITE_ONCE(portid, 0);
	ret = goodix_power(fp, false);
	if (fp->goodix_wakeup_added) {
		device_set_wakeup_enable(fp->dev, false);
		fp->goodix_wakeup_added = false;
	}
	/* 关电失败时不能把仍在供电的引脚转交另一家。 */
	if (!ret)
		WRITE_ONCE(fp->goodix_active, false);
	return ret;
}

static long goodix_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct elish_fpc *fp = file->private_data;

	if (!goodix_caller() || task_tgid_vnr(current) != READ_ONCE(owner))
		return -EACCES;
	guard(mutex)(&fp->lock);
	if (cmd == GF_ENABLE_POWER || cmd == GF_DISABLE_POWER)
		return goodix_power(fp, cmd == GF_ENABLE_POWER);
	if (!fp->goodix_powered)
		return -EHOSTDOWN;
	switch (cmd) {
	case GF_INIT:
		return put_user(GF_NETLINK, (u8 __user *)arg);
	case GF_ENABLE_IRQ:
	case GF_DISABLE_IRQ:
		elish_fp_listen(fp, cmd == GF_ENABLE_IRQ);
		return 0;
	case GF_RESET:
		goodix_reset(fp);
		return 0;
	case GF_EXIT:
		elish_fp_listen(fp, false);
		return 0;
	case GF_ENABLE_CLOCK:
	case GF_DISABLE_CLOCK:
	case GF_SLEEP:
	case GF_FW_INFO:
	case GF_REMOVE:
	case GF_CHIP_INFO:
		/* 与原厂平台模式一致：SPI 时钟由 TEE 管理，不在内核升级固件。 */
		return 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations goodix_ops = {
	.owner = THIS_MODULE,
	.open = goodix_open,
	.release = goodix_release,
	.unlocked_ioctl = goodix_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static void goodix_unregister(void *data)
{
	misc_deregister(data);
}

static void goodix_stop_events(void *data)
{
	netlink_kernel_release(data);
}

int goodix_register(struct elish_fpc *fp)
{
	static const char domain[] = "u:r:hal_fingerprint_default:s0";
	struct netlink_kernel_cfg cfg = { .input = goodix_subscribe };
	int ret;

	ret = security_secctx_to_secid(domain, sizeof(domain) - 1, &hal_sid);
	if (ret)
		return ret;
	fp->goodix_supply = devm_regulator_get_optional(fp->dev, "goodix");
	if (IS_ERR(fp->goodix_supply))
		return dev_err_probe(fp->dev, PTR_ERR(fp->goodix_supply), "L10A unavailable\n");
	events = netlink_kernel_create(&init_net, GF_NETLINK, &cfg);
	if (!events)
		return -EADDRINUSE;
	ret = devm_add_action_or_reset(fp->dev, goodix_stop_events, events);
	if (ret)
		return ret;
	fp->display.funcs = &goodix_display_ops;
	ret = devm_drm_panel_add_follower(fp->dev, &fp->display);
	if (ret)
		return ret;
	fp->goodix.minor = MISC_DYNAMIC_MINOR;
	fp->goodix.name = "goodix_fp";
	fp->goodix.mode = 0600;
	fp->goodix.fops = &goodix_ops;
	fp->goodix.parent = fp->dev;
	ret = misc_register(&fp->goodix);
	if (ret)
		return ret;
	return devm_add_action_or_reset(fp->dev, goodix_unregister, &fp->goodix);
}
