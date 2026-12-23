# 硬件与系统支持

[项目首页](../README.md) · [线刷说明](RELEASE.md) · [上游与许可证](REFERENCES.md)

实机为 K81A CSOT + FPC。表中含此前版本的机主反馈；[v4 逐项记录](V4-VALIDATION.md)以 v3 分区临时引导为准。没有在 BOE、Goodix 或持久刷入新版 `vendor_boot` 和 `super` 的设备上验收。

| 模块 | 当前状态 | 主线驱动 / 自研桥接实现说明 |
| :--- | :---: | :--- |
| **高通 V816 ABL 引导** | 正常重启已确认 | 使用 Boot Header v3 并保留固件 `no-map` 内存区。恢复原厂普通重启模式后能进入系统，未验证内核崩溃后的自动恢复 |
| **11" 2560×1600 120 Hz 双路 DSI** | CSOT 亮屏已确认 | 按 ABL 的 `msm_drm.dsi_display0` 名称在设备树枚举前选 CSOT 或 BOE。未知面板不猜测供应商。120 Hz 为显示模式，应用切换仍有掉帧 |
| **Adreno 650 GPU Vulkan / GLES 加速** | 部分验证 | Mesa 25.0.3 `Turnip` + Android 17 `ANGLE`，YV12 五种尺寸已通过导入。NV12 渲染目标和 NV21 采样仍有 EGL 12300 |
| **澎湃实时毛玻璃与锁屏渐变模糊** | 已接入 | `SkiaVk` Kawase 背景模糊 + `MiuiSystemUI` 锁屏清晰壁纸与密码页 `backgroundBlurRadius=77` 全屏渐变毛玻璃 |
| **触控与主动笔** | 输入能力已核对 | `nt36523_ts.ko` 使用 CSOT `fw01` / BOE `fw02_pen`，接入两路笔吸附霍尔事件与恢复扫描。实物书写、蓝牙、充电、防误触待测 |
| **8× CS35L41 与麦克风** | 机主确认外放 | 八路 DSP、Protection 和校准就绪，立体声外放获机主确认。RC10 由 AudioFlinger 混合视频和提示音。未逐颗测量，耳机插拔与麦克风未验收 |
| **USB 声卡及耳麦** | 策略已核对 | 使用原厂 `usb_audio_policy_configuration.xml`，由独立 USB HAL 处理输入输出。外设插拔和实际录放待测 |
| **前后置相机、自动对焦、录像与手电筒** | 已接入 | 主线 `camss` + 后置 `OV13B10`（13MP）+ `DW9714` 反差自动对焦 + 前置 `OV8856`（8MP）+ `PM8150L` 闪光灯 + 自研软 ISP Camera HAL3 |
| **Venus 硬件视频编解码** | 解码器直测通过，应用硬解未接通 | RC25 `/dev/video14` 直接解码 H.264、HEVC Main / Main 10；系统播放器 H.264 实际走软件 Codec2。`/dev/video15` 为编码器，不能凭节点存在认定应用已使用硬编。详见[验证记录](V4-VALIDATION.md) |
| **Wi-Fi 6 (`QCA6390`) 与澎湃妙享协同** | 5 GHz 真 WoW 已验证 | `ath11k` + `wlan0`/`p2p0`。内置签名频规库，响应 `COUNTRY XX` 私有 ioctl 并关闭 802.11d 劫持（0055/0058），中国区开放 2.4G CH1–13 与 5G CH36–64 / 149–165；RC80 启用 `s2idle` 真 WoW（0059），多轮息屏深睡全程零断连 |
| **蓝牙 (`QCA6390`)** | 音箱此前已实测 | 软件 A2DP 输出。RC43 修复指针 BGRA 纹理软重启；虚拟键盘/触控板在应用中验证 Shift+A、点击、按下移动及双指滚动。实体配对、手势和重连待测 |
| **SLPI 45 路传感器与自动旋转** | 已枚举 45 路 | 通过本次启动在内存中的光感和惯性配置写入确认加载进度。仅在完全没有写入且 HAL 未启动时重试一次，实际旋转与光感待确认 |
| **音量加键与保护套开合** | 驱动已绑定 | 修复 `0010` 对键盘构建清单的覆盖，实机 Android 已启用 `gpio-keys` 输入设备，已注册 `KEY_VOLUMEUP`、`SW_LID` 和 `SW_TABLET_MODE`，保护套实体开合及折叠待验证 |
| **双电量计与背光调光** | 双芯遥测已读，低电待验 | `elish_dual_fg.ko` 汇总两路 GL56K251，系统可读取双电芯剩余电量与满充容量。补回 RCA 低电预警，不修改临界保护。`KTZ8866` 负责背光 |
| **锁屏密码、密钥库与小米云服务** | 原厂服务已注册 | `keystore2` 通过兼容层连接原厂 Keymaster，密钥协商成功。小米设备服务使用原厂 `cardapp`，首次设置通过。 |
| **USB 持久 ADB 与 MTP 文件传输** | macOS 已验证，RC81 规则待上机 | 启用 FunctionFS 分支并修复 `UDC="none"` 幂等解绑（0054）；macOS `libusb` 双向读写校验一致。RC81 覆盖 `init.usb.configfs.rc` 分流 `ffs.mtp`/`ffs.ptp` 并清理残留链，待上机回归；Windows 资源管理器未测 |
| **Type-C 与 OTG U 盘** | 机主此前确认识别、读写、安全弹出和复插；v4 实体切换待复测 | 原厂 USB 1.2 服务上报 `port0`、双角色和电脑供电状态，`vold` 使用主线 xHCI 路径。内建 USB Storage、UAS、VFAT 和 exFAT。[有线调试角色切换](../scripts/ramdisk/elish618_otg.sh)仅处理纯 ADB，设备控制器消失后最多等待 500 ms 确认主机控制器出现 |
| **关机充电** | 待实测 | 引导程序传入 `charger` 时由原厂充电服务接管显示。等待 USB、背光和两颗电量计就绪后映射临时节点，转入 Android 时撤销 |
| **WPS for PC、CAJ 和中望 CAD** | WPS 编辑 DOCX、CAJViewer 阅读 PDF、中望触控编辑 DWG 并重新打开 | MSLg 运行期间补充主用户下载和文档目录顶层的办公文件索引；原生 CAJ 和 CAD 键盘坐标编辑仍待验证 |
| **侧边指纹与人脸** | FPC 服务已复测 | 同一镜像注册两厂接口，原厂 HAL 等待节点授权后识别，不再根据旧缓存隐藏接口。FPC 和 Goodix 互斥供电。保留原 FPC 录入；新录入、本人按压及 Goodix 待验。此前机主已验证 FPC 和软件 2D 人脸解锁，后者不支持 TEE 或支付。 |

## 显示服务

Android 通过 `android.hardware.graphics.composer3.IComposer/default` 调用[项目的 Composer3 服务](../src/composer3/elish618_composer3.cpp)。[init](../scripts/ramdisk/init.elish618.base.rc) 直接启动 `/debug_ramdisk/elish618_composer3`。[早期挂载](../scripts/ramdisk/elish618_early.sh)还把同一个文件覆盖到高通的 `/vendor/bin/hw/vendor.qti.hardware.display.composer-service` 路径。

RC70 起枚举 SM8250 DPU 全部 8 个硬件平面（4×VIG + 4×DMA），支持全硬件多平面叠加（`DEVICE_ONLY`）与混合合成（`MIXED`，仅旋转层走 `CLIENT`），并通过 [DRM 代码](../src/composer3/drm_display_present.cpp) 按层精确发放释放围栏。排查帧率时应区分面板刷新率、应用绘制和最终送显。

## 实机截图

> 截图来自小米平板 5 Pro Wi-Fi 的 CSOT 面板实机，界面可能随系统设置变化。

<table>
  <tr>
    <td align="center" width="50%">
      <img src="images/desktop-home-hyperos4.png" alt="澎湃 OS 4 横屏桌面与组件渲染" width="100%" />
      <br />
      <sub><b>澎湃 OS 4 横屏桌面（120Hz Turnip Vulkan + ANGLE）</b><br />桌面小部件与充电状态图标，120 Hz 为显示模式，应用帧率会波动</sub>
    </td>
    <td align="center" width="50%">
      <img src="images/control-center-blur.png" alt="控制中心实时 Kawase 毛玻璃与高光描边" width="100%" />
      <br />
      <sub><b>控制中心实时 Kawase 毛玻璃</b><br /><code>SkiaVk</code> 背景模糊与高光边缘</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="images/lockscreen-charging-6.18.32.png" alt="锁屏原彩壁纸与双电芯充电状态" width="100%" />
      <br />
      <sub><b>锁屏原彩壁纸与充电状态上报</b><br />锁屏壁纸清晰显示，双电芯 <code>bq27z561</code> 充电百分比与闪电图标正常同步</sub>
    </td>
    <td align="center" width="50%">
      <img src="images/magisk-v31.1.png" alt="Magisk v31.1 单流 Ramdisk 实机状态" width="100%" />
      <br />
      <sub><b>Magisk <code>v31.1 (31100)</code> 单流 Ramdisk</b><br />标准单流 gzip CPIO，官方直修保留 <code>overlay.d/</code>，另有免 Root 镜像</sub>
    </td>
  </tr>
  <tr>
    <td align="center" colspan="2">
      <img src="images/boot-splash-hyperos.png" alt="early-init 双路 C-PHY DSI 横屏澎湃开机画面" width="68%" />
      <br />
      <sub><b>early-init 双通道 C-PHY DSI 引导画面交接</b><br />保留 UEFI <code>cont-splash</code>（SMMU 1:1 映射 + MDSS/DPU PM + 双路 DSI PLL bias），首次接管仍完整初始化面板，从 A 槽启动时背光关闭 <code>147–150 ms</code></sub>
    </td>
  </tr>
</table>
