// SPDX-License-Identifier: GPL-2.0-only
/*
 * elish 的旧版 QSEECom 指纹接口。用户接口取自小米 elish-r-oss
 * 52a2f180865f8368828985d6384130acd093fa93 的 include/uapi/linux/qseecom.h
 * 及 drivers/misc/qseecom.c。只接受原厂 fpcenu、gfenu 和 cardapp，不传递用户提供的物理地址。
 */
#include <linux/dma-buf.h>
#include <linux/elf.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/firmware/qcom/qcom_tzmem.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/security.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#ifdef MIFACE_TA_SHA256
#include <crypto/sha2.h>
#include <linux/hex.h>
#include <linux/kernel_read_file.h>
#include <linux/vmalloc.h>
#endif
#include "listener.h"

struct qseecom_load_img_req {
	__u32 mdt_len;
	__u32 img_len;
	__s32 fd;
	char app_name[64];
	__u32 app_arch;
	__u32 app_id;
};

struct qseecom_set_sb_mem_param_req {
	__s32 fd;
	void __user *base;
	__u32 len;
};

struct qseecom_qseos_app_load_query {
	char app_name[64];
	__u32 app_id;
	__u32 app_arch;
};

struct qseecom_send_cmd_req {
	void __user *request;
	__u32 request_len;
	void __user *response;
	__u32 response_len;
};

struct qseecom_send_modfd_cmd_req {
	/* 原厂 LP64 的 buffers 从字节 28 开始，嵌套 cmd 结构会额外补齐 4 字节。 */
	void __user *request;
	__u32 request_len;
	void __user *response;
	__u32 response_len;
	struct {
		__s32 fd;
		__u32 offset;
	} buffers[4];
};

static_assert(offsetof(struct qseecom_send_modfd_cmd_req, buffers) == 28);

#define QSEECOM_IOCTL_SEND_CMD_REQ _IOWR(0x97, 3, struct qseecom_send_cmd_req)
#define QSEECOM_IOCTL_SEND_MODFD_CMD_REQ _IOWR(0x97, 4, struct qseecom_send_modfd_cmd_req)
#define QSEECOM_IOCTL_LOAD_APP_REQ _IOWR(0x97, 7, struct qseecom_load_img_req)
#define QSEECOM_IOCTL_SET_MEM_PARAM_REQ _IOWR(0x97, 8, struct qseecom_set_sb_mem_param_req)
#define QSEECOM_IOCTL_UNLOAD_APP_REQ _IO(0x97, 9)
#define QSEECOM_IOCTL_GET_QSEOS_VERSION_REQ _IOWR(0x97, 10, __u32)
#define QSEECOM_IOCTL_APP_LOADED_QUERY_REQ \
	_IOWR(0x97, 15, struct qseecom_qseos_app_load_query)

struct vendor_app {
	enum elish_app index;
	const char *name;
	u32 arch;
	u32 mdt_len;
	u32 id;
	unsigned int clients;
};

static struct vendor_app fpc = { ELISH_FPC, "fpcenu", ELFCLASS64, 7464 };
static struct vendor_app goodix = { ELISH_GOODIX, "gfenu", ELFCLASS32, 7260 };
static struct vendor_app card = { ELISH_CARD, "cardapp", ELFCLASS32, 7260 };
/* piano 的 libmiface 传给原机 IGPAppConnector 的完整人脸应用名。 */
static const char face_uuid[] = "a3ba6512-6e0e-4065-93165e4a7d04ca08";

struct elish_client {
	u32 sid;
	struct listener *listener;
	struct vendor_app *app;
	struct dma_buf *shared;
	void __user *base;
	size_t len;
	bool holds_app;
	u32 resident_id;
};

/* 指纹按 HAL 会话加载，设备身份应用由模块持有，进程只引用各自的会话。 */
static DEFINE_MUTEX(app_lock);
static struct qcom_tzmem_pool *pool;
static u32 fingerprint_sid, gatekeeper_sid, keymaster_sid, tee_sid, mtd_sid, connector_sid;

#ifdef MIFACE_TA_SHA256
static bool miface_verified __ro_after_init;
static const struct kernel_param_ops miface_status_ops = {
	.get = param_get_bool,
};
module_param_cb(miface_verified, &miface_status_ops, &miface_verified, 0444);

/* 两个摘要随模块签名一起验证，不能用启动参数或 Android 属性替换。
 * 这只授权 Linux 侧的目标访问，不代替安全固件对可信应用的验证。
 */
static int __init match_face_file(const char *path, size_t limit, const char *hex)
{
	u8 expected[SHA256_DIGEST_SIZE], digest[SHA256_DIGEST_SIZE];
	void *data = NULL;
	ssize_t size;

	if (strlen(hex) != sizeof(expected) * 2 || hex2bin(expected, hex, sizeof(expected)))
		return -EINVAL;
	size = kernel_read_file_from_path(path, 0, &data, limit, NULL, READING_FIRMWARE);
	if (size < 0)
		return size;
	sha256(data, size, digest);
	vfree(data);
	return memcmp(expected, digest, sizeof(digest)) ? -EKEYREJECTED : 0;
}

static void __init authorize_face_connector(void)
{
	static const char domain[] = "u:r:vendor_hal_qteeconnector_qti:s0";
	int ret;

	ret = match_face_file("/debug_ramdisk/miface__miface.sha256", PAGE_SIZE,
			      MIFACE_LIST_SHA256);
	if (!ret)
		ret = match_face_file("/debug_ramdisk/miface__a3ba6512-6e0e-4065-93165e4a7d04ca08.ta",
				      19610040, MIFACE_TA_SHA256);
	if (!ret)
		ret = security_secctx_to_secid(domain, sizeof(domain) - 1, &connector_sid);
	miface_verified = !ret;
	if (ret)
		pr_err("elish_qseecom: face connector denied: %d\n", ret);
	else
		pr_info("elish_qseecom: verified face manifest and TA for %s\n", face_uuid);
}
#endif

/* 仅原机 system 身份的生物识别与凭据 HAL 能调用客户端，按安全域隔离目标。 */
static u32 caller_sid(void)
{
	u32 sid;

	security_cred_getsecid(current_cred(), &sid);
	if (sid == tee_sid)
		return sid;
	if (sid == mtd_sid)
		return uid_eq(current_euid(), GLOBAL_ROOT_UID) ? sid : 0;
	if (sid != fingerprint_sid && sid != gatekeeper_sid && sid != keymaster_sid &&
	    sid != connector_sid)
		return 0;
	return uid_eq(current_euid(), KUIDT_INIT(1000)) ? sid : 0;
}

static int drop_app(struct elish_client *client)
{
	int ret = 0;

	if (client->resident_id) {
		/* 只释放会话，不卸载引导固件加载的 Keymaster。 */
		client->resident_id = 0;
		return 0;
	}
	if (!client->holds_app)
		return -ENODEV;
	client->holds_app = false;
	/* 原厂 mtd 每次查询都会开关一个独立文件。保留已通过验签的同一份
	 * cardapp 实例，不在连续查询之间重复向安全端装载 ELF。每次关闭文件
	 * 仍释放该请求自己的共享区，不复用请求、应答或任何设备身份数据。
	 */
	if (!--client->app->clients && client->app != &card) {
		ret = qcom_scm_elish_stop(client->app->index);
		if (!ret)
			client->app->id = 0;
	}
	return ret;
}

static struct vendor_app *fingerprint_target(const char *name)
{
	if (!strncmp(name, fpc.name, 64))
		return &fpc;
	if (!strncmp(name, goodix.name, 64))
		return &goodix;
	return NULL;
}

static int load_app(struct elish_client *client, void __user *user)
{
	struct qseecom_load_img_req req;
	struct vendor_app *app = client->app;
	struct iosys_map map;
	struct dma_buf *buf;
	int ret;

	if (copy_from_user(&req, user, sizeof(req)))
		return -EFAULT;
	if (client->sid == fingerprint_sid && !app)
		app = fingerprint_target(req.app_name);
	if (!app || strncmp(req.app_name, app->name, sizeof(req.app_name)) ||
	    req.app_arch != app->arch || req.mdt_len != app->mdt_len)
		return -EOPNOTSUPP;
	if (client->holds_app || client->resident_id || app->id)
		return -EBUSY;
	buf = dma_buf_get(req.fd);
	if (IS_ERR(buf))
		return PTR_ERR(buf);
	if (buf->size < req.img_len) {
		ret = -EINVAL;
		goto put;
	}
	ret = dma_buf_begin_cpu_access(buf, DMA_FROM_DEVICE);
	if (ret)
		goto put;
	ret = dma_buf_vmap_unlocked(buf, &map);
	if (!ret) {
		ret = map.is_iomem ? -EOPNOTSUPP :
		      qcom_scm_elish_start(app->index, map.vaddr, req.img_len, &app->id);
		if (ret)
			pr_err("elish_qseecom: %s start failed: %d\n", app->name, ret);
		dma_buf_vunmap_unlocked(buf, &map);
	}
	dma_buf_end_cpu_access(buf, DMA_FROM_DEVICE);
	if (!ret) {
		req.app_id = app->id;
		client->app = app;
		client->holds_app = true;
		app->clients++;
		if (copy_to_user(user, &req, sizeof(req))) {
			drop_app(client);
			ret = -EFAULT;
		}
	}
put:
	dma_buf_put(buf);
	return ret;
}

static int set_buffer(struct elish_client *client, void __user *user)
{
	struct qseecom_set_sb_mem_param_req req;
	struct dma_buf *buf;

	if (copy_from_user(&req, user, sizeof(req)))
		return -EFAULT;
	buf = dma_buf_get(req.fd);
	if (IS_ERR(buf))
		return PTR_ERR(buf);
	if (!req.len || req.len > buf->size || !access_ok(req.base, req.len)) {
		dma_buf_put(buf);
		return -EINVAL;
	}
	if (client->shared)
		dma_buf_put(client->shared);
	client->shared = buf;
	client->base = req.base;
	client->len = req.len;
	return 0;
}

/* V816 的 fpc_tac_transfer 与 gf_ca_invoke_command 各只用一个 DMA-BUF。
 * 两者的描述符位置不同，安全端均使用 32 位地址。只复制 HAL 写入的
 * 非地址字段，地址由内核填写，不把原始请求或物理地址回传给进程。
 */
struct goodix_request {
	u32 address;
	u32 reserved;
	u32 sequence;
	u32 group;
	u64 timestamp;
	u32 log_level;
	u32 padding;
	u32 command;
	u32 length;
};

static_assert(offsetof(struct goodix_request, length) == 36);

static int fingerprint_transfer(struct elish_client *client, void __user *user)
{
	struct qseecom_send_modfd_cmd_req req;
	struct goodix_request header = {};
	u8 *msg __free(qcom_tzmem) = NULL;
	void *payload __free(qcom_tzmem) = NULL;
	struct dma_buf *buf;
	struct iosys_map map;
	phys_addr_t addr;
	bool is_goodix = client->app == &goodix;
	size_t request_size = is_goodix ? 128 : 64;
	size_t address_offset = is_goodix ? 0 : sizeof(u32);
	size_t message_size = request_size + 64;
	size_t len;
	u32 fpc_len = 0;
	int ret;

	if (!client->holds_app || !client->shared)
		return -ENODEV;
	if (copy_from_user(&req, user, sizeof(req)))
		return -EFAULT;
	if (client->len < message_size || req.request != client->base ||
	    req.response != client->base + request_size ||
	    req.request_len != request_size || req.response_len != 64 ||
	    req.buffers[0].offset != address_offset ||
	    req.buffers[1].fd > 0 || req.buffers[2].fd > 0 || req.buffers[3].fd > 0)
		return -EOPNOTSUPP;
	if (is_goodix) {
		if (copy_from_user(&header, req.request, sizeof(header)))
			return -EFAULT;
		header.reserved = 0;
		header.padding = 0;
		/* 原厂 CA 在数据后预留 32 字节，按 64 字节对齐，不能只映射明文长度。 */
		len = ALIGN((size_t)header.length + 32, 64);
	} else {
		if (get_user(fpc_len, (u32 __user *)req.request))
			return -EFAULT;
		len = fpc_len;
	}
	buf = dma_buf_get(req.buffers[0].fd);
	if (IS_ERR(buf))
		return PTR_ERR(buf);
	if (!len || len > buf->size || buf == client->shared) {
		ret = -EINVAL;
		goto put;
	}
	msg = qcom_tzmem_alloc(pool, message_size, GFP_KERNEL);
	payload = qcom_tzmem_alloc(pool, len, GFP_KERNEL);
	if (!msg || !payload) {
		ret = -ENOMEM;
		goto put;
	}
	/* 旧接口的地址字段只有 32 位，即使 TA 本身是 ELF64。 */
	addr = qcom_tzmem_to_phys(payload);
	if (!addr || upper_32_bits(addr + len - 1)) {
		ret = -ERANGE;
		goto put;
	}
	ret = dma_buf_begin_cpu_access(buf, DMA_BIDIRECTIONAL);
	if (ret)
		goto put;
	ret = dma_buf_vmap_unlocked(buf, &map);
	if (!ret) {
		memset(msg, 0, message_size);
		if (is_goodix) {
			header.address = lower_32_bits(addr);
			memcpy(msg, &header, sizeof(header));
		} else {
			((u32 *)msg)[0] = fpc_len;
			((u32 *)msg)[1] = lower_32_bits(addr);
		}
		iosys_map_memcpy_from(payload, &map, 0, len);
		dma_wmb();
		ret = qcom_scm_qseecom_app_send(client->app->id, msg, request_size,
						msg + request_size, req.response_len);
		dma_rmb();
		if (!ret)
			iosys_map_memcpy_to(&map, 0, payload, len);
		dma_buf_vunmap_unlocked(buf, &map);
		memzero_explicit(payload, len);
	}
	dma_buf_end_cpu_access(buf, DMA_BIDIRECTIONAL);
	if (!ret && copy_to_user(req.response, msg + request_size, req.response_len))
		ret = -EFAULT;
	memzero_explicit(msg, message_size);
put:
	dma_buf_put(buf);
	return ret;
}

/* 只转交原厂 HAL 已注册的共享区，不解析或记录密钥消息。
 * 可信端服务 ID 来自内核查询，不接受调用方指定的目标。
 */
static int resident_transfer(struct elish_client *client, void __user *user)
{
	struct qseecom_send_cmd_req req;
	struct iosys_map map;
	void *data __free(qcom_tzmem) = NULL;
	size_t offset;
	int ret;

	/* 设备身份服务只使用自己的原厂应用，不允许它向 Keymaster 发送请求。 */
	u32 id = client->resident_id;

	if (client->app == &card && client->holds_app)
		id = card.id;
	if (!id || (client->sid == fingerprint_sid && !fpc.clients && !goodix.clients))
		return -EACCES;
	if (copy_from_user(&req, user, sizeof(req)))
		return -EFAULT;
	offset = (unsigned long)req.response - (unsigned long)client->base;
	if (!client->shared || req.request != client->base ||
	    !req.request_len || !req.response_len || req.request_len > offset ||
	    offset >= client->len || req.response_len > client->len - offset)
		return -EINVAL;
	/* 共享区可能按页预留，只传递本次调用真正占用的范围。 */
	data = qcom_tzmem_alloc(pool, offset + req.response_len, GFP_KERNEL);
	if (!data)
		return -ENOMEM;
	ret = dma_buf_begin_cpu_access(client->shared, DMA_BIDIRECTIONAL);
	if (ret)
		return ret;
	ret = dma_buf_vmap_unlocked(client->shared, &map);
	if (!ret) {
		memset(data, 0, offset + req.response_len);
		iosys_map_memcpy_from(data, &map, 0, req.request_len);
		dma_wmb();
		ret = qcom_scm_qseecom_app_send(id, data,
				req.request_len, data + offset, req.response_len);
		dma_rmb();
		if (!ret)
			iosys_map_memcpy_to(&map, offset, data + offset, req.response_len);
		memzero_explicit(data, offset + req.response_len);
		dma_buf_vunmap_unlocked(client->shared, &map);
	}
	dma_buf_end_cpu_access(client->shared, DMA_BIDIRECTIONAL);
	return ret;
}

static long elish_qseecom_ioctl(struct file *file, unsigned int cmd,
				unsigned long arg)
{
	struct elish_client *client = file->private_data;
	struct qseecom_qseos_app_load_query req;
	struct vendor_app *app;
	void __user *user = (void __user *)arg;
	u32 sid = caller_sid();
	int ret;

	if (sid != client->sid)
		return -EACCES;
	/* 原厂连接服务既有 UID 监听线程，也会另开 fd 查询人脸应用。
	 * 监听等待不能持有 app_lock，否则安全端回调时会阻塞调用方。
	 */
	if (client->listener) {
		ret = elish_listener_ioctl(client->listener, cmd, arg);
		if (sid == tee_sid || ret != -ENOTTY)
			return ret;
	}
	if (sid != fingerprint_sid && cmd == QSEECOM_IOCTL_SEND_MODFD_CMD_REQ)
		return -EACCES;
	/* 小米 qseecom_init_control 定义的用户 ABI 版本，与 QTEE 固件版本分开。 */
	if (cmd == QSEECOM_IOCTL_GET_QSEOS_VERSION_REQ)
		return put_user(0x14U, (__u32 __user *)user);
	guard(mutex)(&app_lock);
	if (cmd == QSEECOM_IOCTL_LOAD_APP_REQ)
		return load_app(client, user);
	if (cmd == QSEECOM_IOCTL_SEND_MODFD_CMD_REQ)
		return fingerprint_transfer(client, user);
	if (cmd == QSEECOM_IOCTL_SEND_CMD_REQ)
		return resident_transfer(client, user);
	if (cmd == QSEECOM_IOCTL_SET_MEM_PARAM_REQ)
		return set_buffer(client, user);
	if (cmd == QSEECOM_IOCTL_UNLOAD_APP_REQ)
		return drop_app(client);
	if (cmd != QSEECOM_IOCTL_APP_LOADED_QUERY_REQ) {
		pr_debug("elish_qseecom: unsupported request %u\n", (unsigned int)_IOC_NR(cmd));
		return -ENOTTY;
	}
	if (copy_from_user(&req, user, sizeof(req)))
		return -EFAULT;
	req.app_name[sizeof(req.app_name) - 1] = 0;
	if (client->resident_id || client->holds_app)
		return -EBUSY;
	/* 同一个原厂 HAL 探测两家硬件，按本次查询绑定，不根据进程名猜供应商。 */
	if (sid == fingerprint_sid)
		client->app = fingerprint_target(req.app_name);
	app = client->app;
	if (sid == connector_sid) {
		if (strcmp(req.app_name, face_uuid))
			return -EACCES;
	} else if ((!app || strcmp(req.app_name, app->name)) &&
		   (sid == mtd_sid || strcmp(req.app_name, "keymaster64")))
		return -EACCES;
	if (app && app->id && !strcmp(req.app_name, app->name)) {
		req.app_id = app->id;
		req.app_arch = app->arch;
		if (copy_to_user(user, &req, sizeof(req)))
			return -EFAULT;
		app->clients++;
		client->holds_app = true;
		return -EEXIST;
	}
	ret = qcom_scm_qseecom_app_get_id(req.app_name, &req.app_id);
	if (sid == connector_sid)
		pr_info_once("elish_qseecom: face TA lookup returned %d\n", ret);
	if (ret == -ENOENT)
		return 0;
	if (ret)
		return ret;

	/* 原厂对引导阶段已加载、未在 Linux 登记的应用返回未知架构。
	 * libQSEEComAPI 用 EEXIST 区分已驻留与需要加载两种结果。
	 */
	req.app_arch = 0;
	if (copy_to_user(user, &req, sizeof(req)))
		return -EFAULT;
	if (sid == connector_sid || !strcmp(req.app_name, "keymaster64"))
		client->resident_id = req.app_id;
	return -EEXIST;
}

static int elish_open(struct inode *inode, struct file *file)
{
	struct elish_client *client;
	u32 sid = caller_sid();

	if (!sid)
		return -EACCES;
	client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return -ENOMEM;
	client->sid = sid;
	if (sid == tee_sid || sid == connector_sid) {
		client->listener = elish_listener_open(sid == connector_sid);
		if (!client->listener) {
			kfree(client);
			return -ENOMEM;
		}
	}
	if (sid == mtd_sid)
		client->app = &card;
	file->private_data = client;
	return 0;
}

static int elish_release(struct inode *inode, struct file *file)
{
	struct elish_client *client = file->private_data;
	int ret = 0;

	if (client->listener)
		ret = elish_listener_release(client->listener);
	guard(mutex)(&app_lock);
	if (client->holds_app)
		ret = drop_app(client);
	if (client->shared)
		dma_buf_put(client->shared);
	kfree(client);
	return ret;
}

static const struct file_operations elish_qseecom_fops = {
	.owner = THIS_MODULE,
	.open = elish_open,
	.release = elish_release,
	.unlocked_ioctl = elish_qseecom_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static struct miscdevice elish_qseecom = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "qseecom",
	.fops = &elish_qseecom_fops,
	.mode = 0600,
};

static int __init elish_qseecom_init(void)
{
	static const char domain[] = "u:r:hal_fingerprint_default:s0";
	static const char gk_domain[] = "u:r:vendor_hal_gatekeeper_qti:s0";
	static const char km_domain[] = "u:r:vendor_hal_keymaster_qti:s0";
	static const char mt_domain[] = "u:r:hal_mtdservice_default:s0";
	static const char tee_domain[] = "u:r:tee:s0";
	const struct qcom_tzmem_pool_config config = {
		/* 指纹数据库随录入增长，使用 6.18 TZMem 按实际请求分配并复用页。
		 * 载荷长度已经由 DMA-BUF 大小约束，不沿用 Keymaster 的会话长度。
		 */
		.policy = QCOM_TZMEM_POLICY_ON_DEMAND,
	};
	int ret;

	if (!of_machine_is_compatible("xiaomi,elish"))
		return -ENODEV;
	ret = security_secctx_to_secid(domain, sizeof(domain) - 1, &fingerprint_sid);
	if (ret)
		return ret;
	ret = security_secctx_to_secid(gk_domain, sizeof(gk_domain) - 1, &gatekeeper_sid);
	if (ret)
		return ret;
	ret = security_secctx_to_secid(km_domain, sizeof(km_domain) - 1, &keymaster_sid);
	if (ret)
		return ret;
	ret = security_secctx_to_secid(mt_domain, sizeof(mt_domain) - 1, &mtd_sid);
	if (ret)
		return ret;
	ret = security_secctx_to_secid(tee_domain, sizeof(tee_domain) - 1, &tee_sid);
	if (ret)
		return ret;
#ifdef MIFACE_TA_SHA256
	/* 人脸未获准时仍需启动原机 Gatekeeper、Keymaster 和指纹。 */
	authorize_face_connector();
#endif
	pool = qcom_tzmem_pool_new(&config);
	if (IS_ERR(pool))
		return PTR_ERR(pool);
	ret = misc_register(&elish_qseecom);
	if (ret)
		qcom_tzmem_pool_free(pool);
	return ret;
}

static void __exit elish_qseecom_exit(void)
{
	misc_deregister(&elish_qseecom);
	if (card.id)
		qcom_scm_elish_stop(ELISH_CARD);
	qcom_tzmem_pool_free(pool);
}
module_init(elish_qseecom_init);
module_exit(elish_qseecom_exit);
MODULE_IMPORT_NS("DMA_BUF");
MODULE_DESCRIPTION("Xiaomi elish QSEECom FPC and Goodix client");
MODULE_LICENSE("GPL");
