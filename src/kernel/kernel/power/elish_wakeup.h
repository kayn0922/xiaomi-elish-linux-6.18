#include <linux/kobject.h>
#include <linux/of.h>
#include <linux/timekeeping.h>

/* Android SystemSuspend 读取最近一次尝试，而不是从开机开始的累积值。
 * 与 enter_state 共用串行写入顺序，单独锁定快照以免读者阻塞挂起。 */
static DEFINE_MUTEX(elish_wakeup_lock);
static struct timespec64 elish_overhead, elish_asleep;
static unsigned int elish_wake_irq;
static int elish_suspend_error;

/* 仅显式启用 no_console_suspend 调试时记录。时钟用 boottime，
 * 避免把 printk 时间戳不含的睡眠段误当作瞬间恢复。 */
static void elish_suspend_stage(const char *stage)
{
	if (READ_ONCE(console_suspend_enabled) || !of_machine_is_compatible("xiaomi,elish"))
		return;
	pr_info("elish_stage=%s boot_ms=%lld irq=%u\n", stage,
		ktime_to_ms(ktime_get_boottime()), pm_wakeup_irq());
}

static void elish_record_suspend(ktime_t start, ktime_t offset, int error)
{
	ktime_t overhead = ktime_get() - start;
	ktime_t asleep = ktime_mono_to_any(0, TK_OFFS_BOOT) - offset;

	guard(mutex)(&elish_wakeup_lock);
	elish_overhead = ktime_to_timespec64(overhead);
	/* BOOTTIME 与 MONOTONIC 的偏移只在实际睡眠时增加。 */
	elish_asleep = ktime_to_timespec64(asleep);
	elish_suspend_error = error;
	elish_wake_irq = error ? 0 : pm_wakeup_irq();
}

static ssize_t last_suspend_time_show(struct kobject *kobj,
				      struct kobj_attribute *attr, char *buf)
{
	guard(mutex)(&elish_wakeup_lock);
	return sysfs_emit(buf, "%lld.%09ld %lld.%09ld\n",
			  elish_overhead.tv_sec, elish_overhead.tv_nsec,
			  elish_asleep.tv_sec, elish_asleep.tv_nsec);
}

static ssize_t last_resume_reason_show(struct kobject *kobj,
				       struct kobj_attribute *attr, char *buf)
{
	guard(mutex)(&elish_wakeup_lock);
	if (elish_suspend_error)
		return sysfs_emit(buf, "Abort: suspend errno %d\n", elish_suspend_error);
	/* 主线只保存首个唤醒中断，不推断外设名或编造未捕获的原因。 */
	if (!elish_wake_irq)
		return 0;
	return sysfs_emit(buf, "%u irq\n", elish_wake_irq);
}

static struct kobj_attribute elish_time_attr = __ATTR_RO(last_suspend_time);
static struct kobj_attribute elish_reason_attr = __ATTR_RO(last_resume_reason);
static struct attribute *elish_wakeup_attrs[] = {
	&elish_time_attr.attr, &elish_reason_attr.attr, NULL,
};
static const struct attribute_group elish_wakeup_group = {
	.name = "wakeup_reasons",
	.attrs = elish_wakeup_attrs,
};

static int __init elish_wakeup_init(void)
{
	if (!of_machine_is_compatible("xiaomi,elish"))
		return 0;
	return sysfs_create_group(kernel_kobj, &elish_wakeup_group);
}
late_initcall(elish_wakeup_init);
