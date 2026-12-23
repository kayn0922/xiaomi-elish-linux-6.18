/*
 * Copyright (C) 2010 - 2018 Novatek, Inc.
 * Copyright (C) 2021 XiaoMi, Inc.
 *
 * $Revision: 69262 $
 * $Date: 2020-09-23 15:07:14 +0800 (週三, 23 九月 2020) $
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
#ifndef _LINUX_NVT_TOUCH_H
#define _LINUX_NVT_TOUCH_H

#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/notifier.h>
#include <linux/spi/spi.h>
#include <drm/drm_panel.h>
#include "nt36xxx_mem_map.h"

#define NVT_SPI_NAME "NVT-ts-spi"
#define NVT_TS_NAME "NVTCapacitiveTouchScreen"
#define NVT_PEN_NAME "NVTCapacitivePen"
#define NVT_LOG(fmt, ...) pr_debug("nt36523: " fmt, ##__VA_ARGS__)
#define NVT_ERR(fmt, ...) pr_err("nt36523: " fmt, ##__VA_ARGS__)
#define TOUCH_DEFAULT_MAX_WIDTH 1600
#define TOUCH_DEFAULT_MAX_HEIGHT 2560
#define TOUCH_MAX_FINGER_NUM 10
#define TOUCH_FORCE_NUM 1000
#define TOUCH_KEY_NUM 0

enum nvt_mode {
	NVT_OFF,
	NVT_ACTIVE,
	NVT_GESTURE,
};

struct nvt_ts_data {
	struct spi_device *client;
	struct input_dev *input_dev;
	struct input_dev *pen_input_dev;
	struct notifier_block pen_notifier;
	bool pen_docked;
	bool usb_charging;
	struct work_struct charger_work;
	struct drm_panel_follower display;
	struct work_struct resume_work;
	struct mutex lock;
	struct completion pm_resume_done;
	enum nvt_mode mode;
	bool removing;
	bool pm_suspended;
	bool pen_support;
	u8 watchdog_frames;
	u8 checksum_errors;

	/* Novatek 级联固件下载协议和控制器报告的几何参数。 */
	const struct nvt_ts_mem_map *mmap;
	const char *fw_name;
	u8 *rbuf, *xbuf;
	u8 fw_ver, hw_crc, cascade;
	u8 x_num, y_num, x_gang_num, y_gang_num, max_button_num;
	u16 abs_x_max, abs_y_max, nvt_pid;
};

typedef enum {
	RESET_STATE_INIT = 0xa0,
	RESET_STATE_REK = 0xa1,
	RESET_STATE_MAX = 0xaf
} RST_COMPLETE_STATE;

#define EVENT_MAP_HOST_CMD 0x50
#define EVENT_MAP_RESET_COMPLETE 0x60
#define EVENT_MAP_FWINFO 0x78
#define EVENT_MAP_PROJECTID 0x9a
#define DUMMY_BYTES 1
#define NVT_TRANSFER_LEN (63 * 1024)
#define NVT_READ_LEN 2048

extern struct nvt_ts_data *ts;
int CTP_SPI_READ(struct spi_device *client, u8 *buf, u16 len);
int CTP_SPI_WRITE(struct spi_device *client, u8 *buf, u16 len);
void nvt_bootloader_reset(void);
void nvt_boot_ready(void);
void nvt_bld_crc_enable(void);
void nvt_fw_crc_enable(void);
void nvt_tx_auto_copy_mode(void);
int nvt_update_firmware(const char *name);
void nvt_apply_pen_mode(void);
void nvt_apply_charger_mode(void);
int nvt_check_fw_reset_state(RST_COMPLETE_STATE state);
int nvt_get_fw_info(void);
int nvt_check_spi_dma_tx_info(void);
int nvt_set_page(u32 addr);
int nvt_write_addr(u32 addr, u8 data);
#endif
