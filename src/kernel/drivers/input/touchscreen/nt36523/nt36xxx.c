/*
 * Copyright (C) 2010 - 2018 Novatek, Inc.
 * Copyright (C) 2021 XiaoMi, Inc.
 *
 * $Revision: 73033 $
 * $Date: 2020-11-26 10:09:14 +0800 (週四, 26 十一月 2020) $
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 */
#include <linux/gpio/consumer.h>
#include <linux/input/mt.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/power_supply.h>
#include <linux/unaligned.h>
#include <drm/nt36523.h>

#include "nt36xxx.h"

/* K81A 只有一组级联控制器。Novatek 下载器、触摸和笔共用这个 SPI 端口。 */
struct nvt_ts_data *ts;
static u32 SWRST_N8_ADDR, SPI_RD_FAST_ADDR;

/* SPI 首字节为地址，读操作还要跳过一个空字节。调用方持有 ts->lock。 */
int CTP_SPI_READ(struct spi_device *client, u8 *buf, u16 len)
{
	struct spi_transfer xfer = {
		.tx_buf = ts->xbuf,
		.rx_buf = ts->rbuf,
		.len = len + DUMMY_BYTES,
	};
	int ret;

	if (len < 2 || xfer.len > NVT_READ_LEN)
		return -EINVAL;
	memset(ts->xbuf, 0, xfer.len);
	ts->xbuf[0] = buf[0] & 0x7f;
	ret = spi_sync_transfer(client, &xfer, 1);
	if (!ret)
		memcpy(buf + 1, ts->rbuf + 2, len - 1);
	return ret;
}

int CTP_SPI_WRITE(struct spi_device *client, u8 *buf, u16 len)
{
	if (!len || len > NVT_TRANSFER_LEN + 1)
		return -EINVAL;
	memcpy(ts->xbuf, buf, len);
	ts->xbuf[0] |= 0x80;
	return spi_write(client, ts->xbuf, len);
}

/* 以下寄存器访问按小米 elish-r-oss 的 NT36523 固件协议执行。 */
int32_t nvt_set_page(uint32_t addr)
{
	uint8_t buf[4] = {0};

	buf[0] = 0xFF;	//set index/page/addr command
	buf[1] = (addr >> 15) & 0xFF;
	buf[2] = (addr >> 7) & 0xFF;

	return CTP_SPI_WRITE(ts->client, buf, 3);
}



int32_t nvt_write_addr(uint32_t addr, uint8_t data)
{
	int32_t ret = 0;
	uint8_t buf[4] = {0};

	//---set xdata index---
	buf[0] = 0xFF;	//set index/page/addr command
	buf[1] = (addr >> 15) & 0xFF;
	buf[2] = (addr >> 7) & 0xFF;
	ret = CTP_SPI_WRITE(ts->client, buf, 3);
	if (ret) {
		NVT_ERR("set page 0x%06X failed, ret = %d\n", addr, ret);
		return ret;
	}

	//---write data to index---
	buf[0] = addr & (0x7F);
	buf[1] = data;
	ret = CTP_SPI_WRITE(ts->client, buf, 2);
	if (ret) {
		NVT_ERR("write data to 0x%06X failed, ret = %d\n", addr, ret);
		return ret;
	}

	return ret;
}

void nvt_bld_crc_enable(void)
{
	uint8_t buf[4] = {0};

	//---set xdata index to BLD_CRC_EN_ADDR---
	nvt_set_page(ts->mmap->BLD_CRC_EN_ADDR);

	//---read data from index---
	buf[0] = ts->mmap->BLD_CRC_EN_ADDR & (0x7F);
	buf[1] = 0xFF;
	CTP_SPI_READ(ts->client, buf, 2);

	//---write data to index---
	buf[0] = ts->mmap->BLD_CRC_EN_ADDR & (0x7F);
	buf[1] = buf[1] | (0x01 << 7);
	CTP_SPI_WRITE(ts->client, buf, 2);
}

void nvt_fw_crc_enable(void)
{
	uint8_t buf[4] = {0};

	//---set xdata index to EVENT BUF ADDR---
	nvt_set_page(ts->mmap->EVENT_BUF_ADDR);

	//---clear fw reset status---
	buf[0] = EVENT_MAP_RESET_COMPLETE & (0x7F);
	buf[1] = 0x00;
	CTP_SPI_WRITE(ts->client, buf, 2);

	//---enable fw crc---
	buf[0] = EVENT_MAP_HOST_CMD & (0x7F);
	buf[1] = 0xAE;	//enable fw crc command
	CTP_SPI_WRITE(ts->client, buf, 2);
}

void nvt_boot_ready(void)
{
	//---write BOOT_RDY status cmds---
	nvt_write_addr(ts->mmap->BOOT_RDY_ADDR, 1);

	mdelay(5);

	if (!ts->hw_crc) {
		//---write BOOT_RDY status cmds---
		nvt_write_addr(ts->mmap->BOOT_RDY_ADDR, 0);

		//---write POR_CD cmds---
		nvt_write_addr(ts->mmap->POR_CD_ADDR, 0xA0);
	}
}

void nvt_tx_auto_copy_mode(void)
{
	//---write TX_AUTO_COPY_EN cmds---
	nvt_write_addr(ts->mmap->TX_AUTO_COPY_EN, 0x69);

	NVT_ERR("tx auto copy mode enable\n");
}

int32_t nvt_check_spi_dma_tx_info(void)
{
	uint8_t buf[8] = {0};
	int32_t i = 0;
	const int32_t retry = 200;

	for (i = 0; i < retry; i++) {
		//---set xdata index to EVENT BUF ADDR---
		nvt_set_page(ts->mmap->SPI_DMA_TX_INFO);

		//---read fw status---
		buf[0] = ts->mmap->SPI_DMA_TX_INFO & 0x7F;
		buf[1] = 0xFF;
		CTP_SPI_READ(ts->client, buf, 2);

		if (buf[1] == 0x00)
			break;

		usleep_range(1000, 1000);
	}

	if (i >= retry) {
		NVT_ERR("failed, i=%d, buf[1]=0x%02X\n", i, buf[1]);
		return -1;
	} else {
		return 0;
	}
}

void nvt_bootloader_reset(void)
{
	//---reset cmds to SWRST_N8_ADDR---
	nvt_write_addr(SWRST_N8_ADDR, 0x69);

	mdelay(5);	//wait tBRST2FR after Bootload RST

	if (SPI_RD_FAST_ADDR) {
		/* disable SPI_RD_FAST */
		nvt_write_addr(SPI_RD_FAST_ADDR, 0x00);
	}
}



int32_t nvt_check_fw_reset_state(RST_COMPLETE_STATE check_reset_state)
{
	uint8_t buf[8] = {0};
	int32_t ret = 0;
	int32_t retry = 0;
	int32_t retry_max = (check_reset_state == RESET_STATE_INIT) ? 10 : 50;

	//---set xdata index to EVENT BUF ADDR---
	ret = nvt_set_page(ts->mmap->EVENT_BUF_ADDR | EVENT_MAP_RESET_COMPLETE);
	if (ret)
		return ret;

	while (1) {
		//---read reset state---
		buf[0] = EVENT_MAP_RESET_COMPLETE;
		buf[1] = 0x00;
		ret = CTP_SPI_READ(ts->client, buf, 6);
		if (ret)
			return ret;

		if ((buf[1] >= check_reset_state) && (buf[1] <= RESET_STATE_MAX)) {
			ret = 0;
			break;
		}

		retry++;
		if(unlikely(retry > retry_max)) {
			NVT_ERR("error, retry=%d, buf[1]=0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X\n",
				retry, buf[1], buf[2], buf[3], buf[4], buf[5]);
			ret = -1;
			break;
		}

		usleep_range(10000, 10000);
	}

	return ret;
}



static int nvt_read_pid(void)
{
	uint8_t buf[4] = {0};
	int32_t ret = 0;

	//---set xdata index to EVENT BUF ADDR---
	nvt_set_page(ts->mmap->EVENT_BUF_ADDR | EVENT_MAP_PROJECTID);

	//---read project id---
	buf[0] = EVENT_MAP_PROJECTID;
	buf[1] = 0x00;
	buf[2] = 0x00;
	CTP_SPI_READ(ts->client, buf, 3);

	ts->nvt_pid = (buf[2] << 8) + buf[1];

	//---set xdata index to EVENT BUF ADDR---
	nvt_set_page(ts->mmap->EVENT_BUF_ADDR);

	NVT_LOG("PID=%04X\n", ts->nvt_pid);

	return ret;
}

int32_t nvt_get_fw_info(void)
{
	uint8_t buf[64] = {0};
	uint32_t retry_count = 0;
	int32_t ret = 0;

info_retry:
	//---set xdata index to EVENT BUF ADDR---
	nvt_set_page(ts->mmap->EVENT_BUF_ADDR | EVENT_MAP_FWINFO);

	//---read fw info---
	buf[0] = EVENT_MAP_FWINFO;
	CTP_SPI_READ(ts->client, buf, 39);
	ts->fw_ver = buf[1];
	ts->x_num = buf[3];
	ts->y_num = buf[4];
	ts->abs_x_max = (uint16_t)((buf[5] << 8) | buf[6]);
	ts->abs_y_max = (uint16_t)((buf[7] << 8) | buf[8]);
	ts->max_button_num = buf[11];
	ts->cascade = buf[34] & 0x01;
	if (ts->pen_support) {
		ts->x_gang_num = buf[37];
		ts->y_gang_num = buf[38];
	}

	//---clear x_num, y_num if fw info is broken---
	if ((buf[1] + buf[2]) != 0xFF) {
		NVT_ERR("FW info is broken! fw_ver=0x%02X, ~fw_ver=0x%02X\n", buf[1], buf[2]);
		ts->fw_ver = 0;
		ts->x_num = 18;
		ts->y_num = 32;
		ts->abs_x_max = TOUCH_DEFAULT_MAX_WIDTH;
		ts->abs_y_max = TOUCH_DEFAULT_MAX_HEIGHT;
		ts->max_button_num = TOUCH_KEY_NUM;

		if(retry_count < 3) {
			retry_count++;
			NVT_ERR("retry_count=%d\n", retry_count);
			goto info_retry;
		} else {
			NVT_ERR("Set default fw_ver=%d, x_num=%d, y_num=%d, "
					"abs_x_max=%d, abs_y_max=%d, max_button_num=%d!\n",
					ts->fw_ver, ts->x_num, ts->y_num,
					ts->abs_x_max, ts->abs_y_max, ts->max_button_num);
			ret = -1;
		}
	} else {
		ret = 0;
	}

	NVT_LOG("fw_ver = 0x%02X, fw_type = 0x%02X, x_num=%d, y_num=%d\n", ts->fw_ver, buf[14], ts->x_num, ts->y_num);

	//---Get Novatek PID---
	nvt_read_pid();

	return ret;
}

#define NVT_POINTS 65
#define NVT_PEN 14
/*
 * K81A 的 WGP 手写笔原始坐标为手指坐标的 8 倍（12800x20480），
 * 沿用 2 倍上限（3199x5119）会把大部分笔迹压缩到右下角。
 */
#define NVT_PEN_MAX_X (TOUCH_DEFAULT_MAX_WIDTH * 8 - 1)
#define NVT_PEN_MAX_Y (TOUCH_DEFAULT_MAX_HEIGHT * 8 - 1)

static void nvt_pen(const u8 *pen)
{
	struct input_dev *input = ts->pen_input_dev;
	bool present;
	u16 pressure, distance;

	if (!input || (pen && pen[0] != 1 && pen[0] != 0xff))
		return;
	present = pen && pen[0] == 1;
	/* 手指帧的校验不覆盖笔数据。按输入设备公布的轴范围上报。 */
	pressure = present ? min_t(u16, get_unaligned_be16(pen + 5), 4095) : 0;
	distance = present && get_unaligned_be16(pen + 9);
	if (present) {
		input_report_abs(input, ABS_X, min_t(u16, get_unaligned_be16(pen + 1), NVT_PEN_MAX_X));
		input_report_abs(input, ABS_Y, min_t(u16, get_unaligned_be16(pen + 3), NVT_PEN_MAX_Y));
	}
	input_report_abs(input, ABS_PRESSURE, pressure);
	input_report_abs(input, ABS_DISTANCE, distance);
	input_report_abs(input, ABS_TILT_X, present ? clamp_t(int, (s8)pen[7], -60, 60) : 0);
	input_report_abs(input, ABS_TILT_Y, present ? clamp_t(int, (s8)pen[8], -60, 60) : 0);
	input_report_key(input, BTN_TOUCH, !!pressure);
	input_report_key(input, BTN_TOOL_PEN, !!pressure || !!distance);
	input_report_key(input, BTN_STYLUS, present && (pen[11] & 1));
	input_report_key(input, BTN_STYLUS2, present && (pen[11] & 2));
	input_sync(input);
}

/* 原厂 0x7B 的参数为 disable。只切换笔扫描，不改变手指扫描和息屏手势。 */
void nvt_apply_pen_mode(void)
{
	u8 command[] = { EVENT_MAP_HOST_CMD, 0x7b, ts->pen_docked };

	if (nvt_set_page(ts->mmap->EVENT_BUF_ADDR | EVENT_MAP_HOST_CMD) ||
	    CTP_SPI_WRITE(ts->client, command, sizeof(command)))
		dev_warn(&ts->client->dev, "pen mode command failed\n");
}

/* 原厂充电抗噪模式：0x53 充电中，0x51 离线；下发后切回 EVENT_BUF_ADDR 供 IRQ 直接读取。 */
void nvt_apply_charger_mode(void)
{
	u8 command[] = { EVENT_MAP_HOST_CMD, ts->usb_charging ? 0x53 : 0x51, 0x00 };

	if (nvt_set_page(ts->mmap->EVENT_BUF_ADDR | EVENT_MAP_HOST_CMD) ||
	    CTP_SPI_WRITE(ts->client, command, sizeof(command)))
		dev_warn(&ts->client->dev, "charger mode command failed\n");
	nvt_set_page(ts->mmap->EVENT_BUF_ADDR);
}

static void nvt_charger_work_fn(struct work_struct *work)
{
	bool charging = power_supply_is_system_supplied() > 0;

	mutex_lock(&ts->lock);
	if (!ts->removing && ts->usb_charging != charging) {
		ts->usb_charging = charging;
		if (ts->mode == NVT_ACTIVE)
			nvt_apply_charger_mode();
	}
	mutex_unlock(&ts->lock);
}

static int nvt_pen_changed(struct notifier_block *notifier, unsigned long event, void *data)
{
	struct power_supply *supply = data;
	union power_supply_propval dock;

	if (event != PSY_EVENT_PROP_CHANGED)
		return NOTIFY_DONE;

	if (!strcmp(supply->desc->name, "usb") ||
	    !strncmp(supply->desc->name, "tcpm-source-psy", 15)) {
		/* 使用可冻结队列，避免 s2idle 唤醒早期抢在 spi4 resume 前执行 SPI 传输。 */
		queue_work(system_freezable_wq, &ts->charger_work);
		return NOTIFY_OK;
	}

	if (!ts->pen_support || strcmp(supply->desc->name, "pen-wpc-p9418"))
		return NOTIFY_DONE;

	/* 霍尔在位与充电成功无关。吸附时立即释放笔尖和侧键，息屏变化留到固件恢复。 */
	mutex_lock(&ts->lock);
	if (!ts->removing && !power_supply_get_property(supply, POWER_SUPPLY_PROP_PRESENT, &dock) &&
	    ts->pen_docked != !!dock.intval) {
		ts->pen_docked = !!dock.intval;
		input_report_switch(ts->pen_input_dev, SW_PEN_INSERTED, ts->pen_docked);
		nvt_pen(NULL);
		if (ts->mode == NVT_ACTIVE) {
			nvt_apply_pen_mode();
			nvt_set_page(ts->mmap->EVENT_BUF_ADDR);
		}
	}
	mutex_unlock(&ts->lock);
	return NOTIFY_OK;
}

static void nvt_stop_pen_notifier(void *data)
{
	power_supply_unreg_notifier(data);
}

static void nvt_points(const u8 *data)
{
	struct input_dev *input = ts->input_dev;
	int i;

	for (i = 0; data && i < TOUCH_MAX_FINGER_NUM; i++) {
		const u8 *p = data + 1 + 6 * i;
		unsigned int id = p[0] >> 3, state = p[0] & 7;
		int x, y, pressure;

		if (!id || id > TOUCH_MAX_FINGER_NUM || (state != 1 && state != 2))
			continue;
		x = (p[1] << 4) | (p[3] >> 4);
		y = (p[2] << 4) | (p[3] & 15);
		if (x >= TOUCH_DEFAULT_MAX_WIDTH || y >= TOUCH_DEFAULT_MAX_HEIGHT)
			continue;
		pressure = p[5];
		if (i < 2)
			pressure |= data[63 + i] << 8;
		input_mt_slot(input, id - 1);
		input_mt_report_slot_state(input, MT_TOOL_FINGER, true);
		input_report_abs(input, ABS_MT_POSITION_X, x);
		input_report_abs(input, ABS_MT_POSITION_Y, y);
		input_report_abs(input, ABS_MT_TOUCH_MAJOR, max_t(int, 1, p[4]));
		input_report_abs(input, ABS_MT_PRESSURE, clamp(pressure, 1, TOUCH_FORCE_NUM));
	}
	input_mt_sync_frame(input);
	input_sync(input);
	if (!ts->pen_docked)
		nvt_pen(data ? data + 1 + NVT_POINTS : NULL);
}

static int nvt_command(u8 command)
{
	u8 buf[] = { EVENT_MAP_HOST_CMD, command };
	int ret = nvt_set_page(ts->mmap->EVENT_BUF_ADDR);

	return ret ?: CTP_SPI_WRITE(ts->client, buf, sizeof(buf));
}

static irqreturn_t nvt_irq(int irq, void *data)
{
	u8 packet[1 + NVT_POINTS + NVT_PEN] = {};
	u8 sum = 0, gesture;
	bool watchdog = true;
	int i, ret;

	/*
	 * s2idle 期间由触摸中断唤醒 CPU 时，spi4 控制器可能尚未完成 resume。
	 * 先申请短唤醒保护并在锁外等待 PM resume 完成，避免与 nvt_pm_suspend 死锁或丢失边沿。
	 */
	if (READ_ONCE(ts->pm_suspended)) {
		pm_wakeup_event(&ts->client->dev, 1000);
		if (!wait_for_completion_timeout(&ts->pm_resume_done, msecs_to_jiffies(500))) {
			dev_warn(&ts->client->dev, "spi resume wait timeout in irq\n");
			return IRQ_HANDLED;
		}
	}

	mutex_lock(&ts->lock);
	if (ts->mode == NVT_OFF)
		goto done;
	if (ts->mode == NVT_GESTURE)
		pm_wakeup_event(&ts->client->dev, 1000);
	ret = CTP_SPI_READ(ts->client, packet, 1 + NVT_POINTS + (ts->pen_support ? NVT_PEN : 0));
	if (ret) {
		nvt_set_page(ts->mmap->EVENT_BUF_ADDR);
		goto done;
	}

	/* 原厂在手势解析之前判断看门狗、握手帧和 65 字节校验和。 */
	for (i = 1; i <= 6; i++)
		watchdog &= packet[i] == 0xfd || packet[i] == 0xfe;
	if (watchdog) {
		if (++ts->watchdog_frames == 11) {
			ts->watchdog_frames = 0;
			dev_err(&ts->client->dev, "firmware watchdog in mode %d\n", ts->mode);
			if (ts->mode == NVT_ACTIVE) {
				/* 重载会丢掉抬起帧，不能让应用继续保持拖拽、笔尖或侧键按下。 */
				nvt_points(NULL);
				ret = nvt_update_firmware(ts->fw_name);
				if (ret)
					dev_err(&ts->client->dev, "firmware reload: %d\n", ret);
			} else if (ts->mode == NVT_GESTURE && !ts->removing) {
				/* 息屏手势态固件看门狗复位后重载固件并重发 0x13 恢复双击唤醒。 */
				ret = nvt_update_firmware(ts->fw_name);
				if (!ret)
					ret = nvt_command(0x13);
				if (ret)
					dev_err(&ts->client->dev, "gesture firmware reload: %d\n", ret);
				else
					dev_info(&ts->client->dev, "gesture standby recovered\n");
			}
		}
		goto done;
	}
	ts->watchdog_frames = 0;
	if (!memchr_inv(packet + 1, 0x77, 6))
		goto done;
	for (i = 1; i <= NVT_POINTS; i++)
		sum += packet[i];
	if (sum) {
		dev_warn_ratelimited(&ts->client->dev, "invalid packet checksum\n");
		if (++ts->checksum_errors >= 3) {
			ts->checksum_errors = 0;
			nvt_set_page(ts->mmap->EVENT_BUF_ADDR);
		}
		goto done;
	}
	ts->checksum_errors = 0;

	if (ts->mode == NVT_ACTIVE) {
		nvt_points(packet);
	} else {
		gesture = packet[1] >> 3;
		if (gesture == 30 && packet[2] == 1)
			gesture = packet[3];
		if (gesture == 15) {
			dev_info(&ts->client->dev, "double tap\n");
			input_report_key(ts->input_dev, KEY_WAKEUP, 1);
			input_sync(ts->input_dev);
			input_report_key(ts->input_dev, KEY_WAKEUP, 0);
			input_sync(ts->input_dev);
		}
	}
done:
	mutex_unlock(&ts->lock);
	return IRQ_HANDLED;
}

/* UNBLANK 仅投递触控任务。视频此时已启动，背光只依赖锁屏首帧。 */
static void nvt_resume(struct work_struct *work)
{
	int ret;

	mutex_lock(&ts->lock);
	ret = nvt_update_firmware(ts->fw_name);
	if (!ret) {
		ts->watchdog_frames = 0;
		ts->checksum_errors = 0;
		ts->mode = NVT_ACTIVE;
		enable_irq(ts->client->irq);
		dev_info(&ts->client->dev, "scan active, pid=%04x fw=%02x\n", ts->nvt_pid, ts->fw_ver);
	} else {
		ts->mode = NVT_OFF;
		dev_err(&ts->client->dev, "touch resume: %d\n", ret);
	}
	mutex_unlock(&ts->lock);
}

static int nvt_panel_enabled(struct drm_panel_follower *f)
{
	schedule_work(&ts->resume_work);
	return 0;
}

/* PRE_BLANK 在 DRM 关背光之前发送。确认进入手势后立即让 IRQ 解析双击，
 * 两段命令之间不屏蔽 IRQ，也不占着 SPI 锁等待。 */
static int nvt_panel_disabling(struct drm_panel_follower *f)
{
	int ret = 0;

	flush_work(&ts->resume_work);
	mutex_lock(&ts->lock);
	if (ts->mode == NVT_ACTIVE && !ts->removing && device_may_wakeup(&ts->client->dev)) {
		ts->usb_charging = power_supply_is_system_supplied() > 0;
		nvt_apply_charger_mode();
		ret = nvt_command(0x13);
		if (!ret) {
			ts->mode = NVT_GESTURE;
			nvt_points(NULL);
		}
	}
	mutex_unlock(&ts->lock);
	if (ts->mode == NVT_GESTURE)
		msleep(20);
	return ret;
}

/* EARLY_BLANK 在 DSI 发送 Sleep In 前执行。保留电源的条件是手势已启动。 */
static int nvt_panel_unpreparing(struct drm_panel_follower *f)
{
	int ret;

	if (ts->mode == NVT_OFF)
		return 0;
	mutex_lock(&ts->lock);
	if (ts->mode == NVT_GESTURE && !ts->removing) {
		ret = nvt_command(0x13);
		if (!ret)
			ret = nt36523_arm_wake(f->panel, ts->client->irq);
		if (!ret) {
			mutex_unlock(&ts->lock);
			dev_info(&ts->client->dev, "gesture standby\n");
			msleep(50);
			return 0;
		}
		dev_err(&ts->client->dev, "gesture entry: %d\n", ret);
	}
	ts->mode = NVT_OFF;
	ret = nvt_command(0x11);
	nvt_points(NULL);
	mutex_unlock(&ts->lock);
	disable_irq(ts->client->irq);
	msleep(50);
	return ret;
}

static const struct drm_panel_follower_funcs nvt_display_ops = {
	.panel_enabled = nvt_panel_enabled,
	.panel_disabling = nvt_panel_disabling,
	.panel_unpreparing = nvt_panel_unpreparing,
};

static int nvt_register_inputs(struct device *dev)
{
	struct input_dev *input = devm_input_allocate_device(dev);
	int ret;

	if (!input)
		return -ENOMEM;
	ts->input_dev = input;
	input->name = NVT_TS_NAME;
	input->phys = "input/ts";
	input->id.bustype = BUS_SPI;
	input_set_capability(input, EV_KEY, KEY_WAKEUP);
	input_set_abs_params(input, ABS_MT_POSITION_X, 0, TOUCH_DEFAULT_MAX_WIDTH - 1, 0, 0);
	input_set_abs_params(input, ABS_MT_POSITION_Y, 0, TOUCH_DEFAULT_MAX_HEIGHT - 1, 0, 0);
	input_set_abs_params(input, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
	input_set_abs_params(input, ABS_MT_PRESSURE, 0, TOUCH_FORCE_NUM, 0, 0);
	ret = input_mt_init_slots(input, TOUCH_MAX_FINGER_NUM, INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;
	ret = input_register_device(input);
	if (ret || !ts->pen_support)
		return ret;

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	ts->pen_input_dev = input;
	input->name = NVT_PEN_NAME;
	input->phys = "input/pen";
	input->id.bustype = BUS_SPI;
	/*
	 * 上报小米灵感触控笔 (M80P) 的 VID/PID (0x0022:0x4d80)，使 HyperOS 的
	 * InputDevice.isXiaomiStylus() 与“手写笔与键盘”设置页正确识别已连接状态。
	 */
	input->id.vendor = 0x0022;
	input->id.product = 0x4d80;
	dev_info(dev, "WGP pen registered as Xiaomi Smart Pen %04x:%04x\n",
		 input->id.vendor, input->id.product);
	__set_bit(INPUT_PROP_DIRECT, input->propbit);
	input_set_capability(input, EV_KEY, BTN_TOOL_PEN);
	input_set_capability(input, EV_KEY, BTN_TOUCH);
	input_set_capability(input, EV_KEY, BTN_STYLUS);
	input_set_capability(input, EV_KEY, BTN_STYLUS2);
	input_set_capability(input, EV_SW, SW_PEN_INSERTED);
	/* K81A 的 WGP 笔坐标精度为手指坐标的 8 倍。 */
	input_set_abs_params(input, ABS_X, 0, NVT_PEN_MAX_X, 0, 0);
	input_set_abs_params(input, ABS_Y, 0, NVT_PEN_MAX_Y, 0, 0);
	input_abs_set_res(input, ABS_X, NVT_PEN_MAX_X / 148);
	input_abs_set_res(input, ABS_Y, NVT_PEN_MAX_Y / 237);
	input_set_abs_params(input, ABS_PRESSURE, 0, 4095, 0, 0);
	input_set_abs_params(input, ABS_DISTANCE, 0, 1, 0, 0);
	input_set_abs_params(input, ABS_TILT_X, -60, 60, 0, 0);
	input_set_abs_params(input, ABS_TILT_Y, -60, 60, 0, 0);
	return input_register_device(input);
}

static int nvt_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct gpio_desc *irq;
	int ret;

	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;
	ts->client = spi;
	ts->mmap = &NT36523_memory_map;
	ts->hw_crc = 2;
	ts->pen_support = device_property_read_bool(dev, "novatek,pen-support");
	ts->xbuf = devm_kmalloc(dev, NVT_TRANSFER_LEN + 1 + DUMMY_BYTES, GFP_KERNEL);
	ts->rbuf = devm_kmalloc(dev, NVT_READ_LEN, GFP_KERNEL);
	if (!ts->xbuf || !ts->rbuf)
		return -ENOMEM;
	if (device_property_read_string(dev, "firmware-name", &ts->fw_name) ||
	    device_property_read_u32(dev, "novatek,swrst-n8-addr", &SWRST_N8_ADDR) ||
	    device_property_read_u32(dev, "novatek,spi-rd-fast-addr", &SPI_RD_FAST_ADDR))
		return -EINVAL;
	spi->bits_per_word = 8;
	spi->mode = SPI_MODE_0;
	ret = spi_setup(spi);
	if (ret)
		return ret;
	irq = devm_gpiod_get(dev, "novatek,irq", GPIOD_IN);
	if (IS_ERR(irq))
		return dev_err_probe(dev, PTR_ERR(irq), "missing touch IRQ\n");
	spi->irq = gpiod_to_irq(irq);
	if (spi->irq < 0)
		return spi->irq;
	mutex_init(&ts->lock);
	init_completion(&ts->pm_resume_done);
	complete_all(&ts->pm_resume_done);
	INIT_WORK(&ts->resume_work, nvt_resume);
	INIT_WORK(&ts->charger_work, nvt_charger_work_fn);
	ts->usb_charging = power_supply_is_system_supplied() > 0;
	ret = nvt_register_inputs(dev);
	if (ret)
		return ret;
	{
		struct power_supply *supply;

		ts->pen_notifier.notifier_call = nvt_pen_changed;
		ret = power_supply_reg_notifier(&ts->pen_notifier);
		if (ret)
			return ret;
		ret = devm_add_action_or_reset(dev, nvt_stop_pen_notifier, &ts->pen_notifier);
		if (ret)
			return ret;
		if (ts->pen_support) {
			supply = power_supply_get_by_name("pen-wpc-p9418");
			if (supply) {
				nvt_pen_changed(&ts->pen_notifier, PSY_EVENT_PROP_CHANGED, supply);
				power_supply_put(supply);
			}
		}
	}
	ret = devm_request_threaded_irq(dev, spi->irq, NULL, nvt_irq,
			IRQF_TRIGGER_RISING | IRQF_ONESHOT | IRQF_NO_AUTOEN, NVT_SPI_NAME, ts);
	if (ret)
		return ret;

	/* Android 设置只控制标准 power/wakeup 属性，屏幕状态完全交给 DRM。 */
	device_set_wakeup_capable(dev, true);
	ts->display.funcs = &nvt_display_ops;
	ret = drm_panel_add_follower(dev, &ts->display);
	if (ret) {
		device_set_wakeup_capable(dev, false);
		return dev_err_probe(dev, ret, "cannot bind touch to display\n");
	}
	dev_info(dev, "following %s\n", dev_name(ts->display.panel->dev));
	return 0;
}

static void nvt_remove(struct spi_device *spi)
{
	struct drm_panel *panel = ts->display.panel;

	mutex_lock(&panel->follower_lock);
	ts->removing = true;
	nt36523_disarm_wake(panel);
	mutex_unlock(&panel->follower_lock);
	drm_panel_remove_follower(&ts->display);
	cancel_work_sync(&ts->charger_work);
	cancel_work_sync(&ts->resume_work);
	device_init_wakeup(&spi->dev, false);
}

static int nvt_pm_suspend(struct device *dev)
{
	/*
	 * 先等完已入队的充电通知工作项，再持锁排空正在执行的 SPI 事务，
	 * 不调用 disable_irq，改用 completion 放行后续唤醒中断，避免 AB-BA 死锁与窗口丢边沿。
	 */
	flush_work(&ts->charger_work);
	mutex_lock(&ts->lock);
	reinit_completion(&ts->pm_resume_done);
	WRITE_ONCE(ts->pm_suspended, true);
	mutex_unlock(&ts->lock);
	return 0;
}

static int nvt_pm_resume(struct device *dev)
{
	WRITE_ONCE(ts->pm_suspended, false);
	complete_all(&ts->pm_resume_done);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(nvt_pm_ops, nvt_pm_suspend, nvt_pm_resume);

static const struct spi_device_id nvt_ids[] = { { NVT_SPI_NAME }, {} };
MODULE_DEVICE_TABLE(spi, nvt_ids);
static const struct of_device_id nvt_match[] = { { .compatible = "novatek,NVT-ts-spi" }, {} };
MODULE_DEVICE_TABLE(of, nvt_match);

static struct spi_driver nvt_driver = {
	.driver = {
		.name = NVT_SPI_NAME,
		.of_match_table = nvt_match,
		.pm = pm_sleep_ptr(&nvt_pm_ops),
	},
	.id_table = nvt_ids,
	.probe = nvt_probe,
	.remove = nvt_remove,
};
module_spi_driver(nvt_driver);
MODULE_DESCRIPTION("Xiaomi K81A Novatek NT36523 touch and pen");
MODULE_LICENSE("GPL");
