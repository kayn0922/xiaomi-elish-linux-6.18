#!/usr/bin/env python3
"""
将上游 Linux 6.18.32 编译的 sm8250-xiaomi-elish-*.dtb 适配为小米平板 5 Pro (elish)
V816 固件高通 ABL (Boot Header v3) 可正常加载且不踩固件保护区的 DTB。

处理的实机问题：
1. /memory@80000000 -> /memory（修复高通 ABL UpdateDeviceTree EFI_LOAD_ERROR）；
2. /chosen 补齐 bootargs = ""；
3. qcom,board-id 设为 <0x0 0x0>（与 dtbo-6.18.32-elish-noop.img 的 <0x2f 0x0> 配对）；
4. /reserved-memory/ramoops@b0000000 参数对齐原机 4.19（record-size=0, console-size=2M, pmsg-size=2M, ecc-size=0）；
5. 补齐原机 V816 固件实际占用但上游 DTS 缺失的 3 段 no-map reserved-memory：
   - res_xbl_uefi_log_region@80880000 (0x14000)
   - dfps_data_region@9e300000 (0x100000)
   - disp_rdump_region@b0400000 (0x1000000)
6. 使用 dtc -@ 保留 /__symbols__ 供 ABL ufdt_apply_overlay 使用。
"""

import argparse
import re
import subprocess
import tempfile
import os


EXTRA_RESERVED = """
\t\tres_xbl_uefi_log_region@80880000 {
\t\t\treg = <0x00 0x80880000 0x00 0x14000>;
\t\t\tno-map;
\t\t};

\t\tdfps_data_region@9e300000 {
\t\t\treg = <0x00 0x9e300000 0x00 0x100000>;
\t\t\tno-map;
\t\t};

\t\tdisp_rdump_region@b0400000 {
\t\t\treg = <0x00 0xb0400000 0x00 0x1000000>;
\t\t\tno-map;
\t\t};
"""

ANDROID_FIRMWARE_NODE = """
\t\tandroid {
\t\t\tcompatible = "android,firmware";

\t\t\tvbmeta {
\t\t\t\tcompatible = "android,vbmeta";
\t\t\t\tparts = "vbmeta,boot,system,vendor,dtbo,recovery";
\t\t\t};

\t\t\tfstab {
\t\t\t\tcompatible = "android,fstab";

\t\t\t\tvendor {
\t\t\t\t\tcompatible = "android,vendor";
\t\t\t\t\tdev = "/dev/block/platform/soc/1d84000.ufshc/by-name/vendor";
\t\t\t\t\ttype = "ext4";
\t\t\t\t\tmnt_flags = "ro,barrier=1,discard";
\t\t\t\t\tfsmgr_flags = "wait,avb";
\t\t\t\t\tstatus = "ok";
\t\t\t\t};
\t\t\t};
\t\t};
"""

MEM_OFFLINE_NODE = """
\tmem-offline {
\t\tcompatible = "qcom,mem-offline";
\t\toffline-sizes = <0x01 0x40000000 0x00 0x40000000 0x01 0xc0000000 0x00 0x80000000 0x02 0xc0000000 0x01 0x40000000>;
\t\tgranule = <0x200>;
\t};
"""


def patch_dtb(in_dtb: str, out_dtb: str, enuma: bool = False) -> None:
    dts = subprocess.check_output(
        ["dtc", "-I", "dtb", "-O", "dts", in_dtb], stderr=subprocess.DEVNULL
    ).decode("utf-8")

    # 1. /memory@80000000 -> /memory 且初始 reg 对齐原机 <0 0 0 0>
    if "\tmemory@80000000 {" not in dts:
        raise RuntimeError("未在 DTB 中找到 memory@80000000 节点")
    dts = re.sub(
        r"\tmemory@80000000\s*\{[^}]*\};",
        '\tmemory {\n\t\tdevice_type = "memory";\n\t\treg = <0x00 0x00 0x00 0x00>;\n\t};',
        dts,
        count=1,
    )

    # 2. /chosen 补齐 bootargs，并添加 label 以便 dtc -@ 生成 phandle 与 __symbols__/chosen
    if "\tchosen {" not in dts:
        raise RuntimeError("未在 DTB 中找到 chosen 节点")
    if "bootargs =" not in dts.split("\tchosen {", 1)[1].split("\n\t};", 1)[0]:
        dts = dts.replace("\tchosen {", '\tchosen: chosen {\n\t\tbootargs = "";', 1)
    else:
        dts = dts.replace("\tchosen {", "\tchosen: chosen {", 1)

    # 2.5 补齐 /firmware/android 与 /mem-offline（供 V816 ABL UpdateDeviceTree 使用）
    if "\tfirmware {" not in dts:
        raise RuntimeError("未在 DTB 中找到 firmware 节点")
    if "\t\tandroid {" not in dts:
        dts = dts.replace("\tfirmware {", "\tfirmware {" + ANDROID_FIRMWARE_NODE, 1)
    if "\tmem-offline {" not in dts:
        dts = dts.replace("\tmemory {", MEM_OFFLINE_NODE.lstrip("\n") + "\n\tmemory {", 1)

    # 2.6 将 /soc@0 与 usb@a600000 对齐为 Android fstab/init 期望的路径名 (/soc 与 dwc3@a600000)
    # 注意：带 __symbols__ 的 DTB 反编译后可能带有 label 前缀（如 "soc: soc@0 {"），需兼容可选 label
    dts, n_soc = re.subn(
        r"^(\t(?:[A-Za-z0-9_]+:\s*)?)soc@0 \{",
        r"\1soc {",
        dts,
        count=1,
        flags=re.MULTILINE,
    )
    if n_soc != 1:
        raise RuntimeError("未在 DTB 中成功将 soc@0 重命名为 soc")
    dts = dts.replace('"/soc@0"', '"/soc"').replace('"/soc@0/', '"/soc/')

    dts, n_usb = re.subn(
        r"^(\t+(?:[A-Za-z0-9_]+:\s*)?)usb@a600000 \{",
        r"\1dwc3@a600000 {",
        dts,
        count=1,
        flags=re.MULTILINE,
    )
    if n_usb != 1:
        raise RuntimeError("未在 DTB 中成功将 usb@a600000 重命名为 dwc3@a600000")
    dts = dts.replace("/usb@a600000", "/dwc3@a600000")

    # 2.7-2.10 are elish feature-specific fixes (BT address, reboot mode flag,
    # antenna switch LDO, audio DAI check). enuma has different peripherals; do
    # not inject elish hardware nodes into its DTB. These are unrelated to the
    # ABL handoff this script exists to fix for early boot.
    if not enuma:
        # 2.7 为 QCA6390 蓝牙注入合法本地单播 BD_ADDR，避免 htnv20.bin 默认地址使 hci0 落入 HCI_UNCONFIGURED
        if 'compatible = "qcom,qca6390-bt";' in dts and "local-bd-address" not in dts:
            dts = dts.replace(
                'compatible = "qcom,qca6390-bt";',
                'compatible = "qcom,qca6390-bt";\n\t\t\t\tlocal-bd-address = [02 50 90 63 00 02];',
                1,
            )

        # 2.8 为 PMIC pon@800 补齐 mode-normal = <0x00>，使普通 reboot 清除预置的防死机 mode-bootloader 标志直达系统
        if "mode-bootloader = <0x02>;" in dts and "mode-normal =" not in dts:
            dts = dts.replace(
                "mode-bootloader = <0x02>;",
                "mode-normal = <0x00>;\n\t\t\t\t\tmode-bootloader = <0x02>;",
                1,
            )

        # 2.9 补齐 pm8150_l16 (vreg_l16a_3p0, 3.024V-3.304V)：为 QCA6390 Wi-Fi/BT 外置天线分集射频开关 (asd) 供电
        if "vreg_l16a_3p0" not in dts:
            ldo16_block = (
                "\t\t\t\tvreg_l16a_3p0: ldo16 {\n"
                '\t\t\t\t\tregulator-name = "vreg_l16a_3p0";\n'
                "\t\t\t\t\tregulator-min-microvolt = <0x2e2480>;\n"
                "\t\t\t\t\tregulator-max-microvolt = <0x326a40>;\n"
                "\t\t\t\t\tregulator-initial-mode = <0x03>;\n"
                "\t\t\t\t\tregulator-always-on;\n"
                "\t\t\t\t\tregulator-boot-on;\n"
                "\t\t\t\t};\n\n"
            )
            dts, n_l16 = re.subn(
                r"^(\t+(?:[A-Za-z0-9_]+:\s*)?ldo17 \{)",
                ldo16_block + r"\1",
                dts,
                count=1,
                flags=re.MULTILINE,
            )
            if n_l16 != 1:
                raise RuntimeError("未在 DTB regulators-0 中找到 ldo17 锚点以注入 ldo16")

        # 2.10 校验 qcom,q6asm-dais 包含 MultiMedia1/2 前端 DAI 子节点（缺省会导致 q6asm-dai 返回 -EINVAL 无声卡）
        if 'compatible = "qcom,q6asm-dais";' in dts:
            q6_chunk = dts.split('compatible = "qcom,q6asm-dais";', 1)[1].split("};", 3)[0]
            if "dai@0" not in q6_chunk:
                raise RuntimeError("DTB q6asmdai 缺少 dai@0 / dai@1 子节点，请检查 0006 音频补丁")

    # 3. 补齐 3 段 V816 固件 reserved-memory（插在 ramoops@b0000000 之前）
    if "ramoops@b0000000 {" not in dts:
        raise RuntimeError("未在 DTB 中找到 ramoops@b0000000 节点")
    if "res_xbl_uefi_log_region@80880000" not in dts:
        dts = dts.replace("\t\tramoops@b0000000 {", EXTRA_RESERVED.lstrip("\n") + "\n\t\tramoops@b0000000 {", 1)

    # 4. 对齐 ramoops@b0000000 属性
    dts = re.sub(
        r"ramoops@b0000000\s*\{[^}]*\}",
        (
            "ramoops@b0000000 {\n"
            '\t\t\tcompatible = "ramoops";\n'
            "\t\t\treg = <0x00 0xb0000000 0x00 0x400000>;\n"
            "\t\t\trecord-size = <0x00>;\n"
            "\t\t\tconsole-size = <0x200000>;\n"
            "\t\t\tpmsg-size = <0x200000>;\n"
            "\t\t\tecc-size = <0x00>;\n"
            "\t\t\tno-map;\n"
            "\t\t}"
        ),
        dts,
        count=1,
    )

    # 5. 确保存在非空 __symbols__ 节点（供旧版 Qualcomm libufdt 解析 &chosen fixup）
    if "\t__symbols__ {" not in dts:
        idx = dts.rfind("};")
        dts = dts[:idx] + '\n\t__symbols__ {\n\t\tchosen = "/chosen";\n\t};\n' + dts[idx:]
    elif 'chosen = "/chosen";' not in dts:
        dts = dts.replace("\t__symbols__ {", '\t__symbols__ {\n\t\tchosen = "/chosen";', 1)

    with tempfile.NamedTemporaryFile("w", suffix=".dts", delete=False) as tf:
        tf.write(dts)
        tmp_dts = tf.name

    try:
        os.makedirs(os.path.dirname(os.path.abspath(out_dtb)), exist_ok=True)
        subprocess.check_call(
            ["dtc", "-@", "-I", "dts", "-O", "dtb", "-o", out_dtb, tmp_dts],
            stderr=subprocess.DEVNULL,
        )
        # 6. 设置 qcom,board-id = <0x0 0x0>
        subprocess.check_call(["fdtput", "-t", "x", out_dtb, "/", "qcom,board-id", "0", "0"])
    finally:
        os.unlink(tmp_dts)

    print(f"[patch-dtb] 已生成 ABL 适配 DTB: {out_dtb}")


def main() -> int:
    parser = argparse.ArgumentParser(description="适配 elish 6.18.32 DTB 到高通 V816 ABL")
    parser.add_argument("--in", dest="in_dtb", required=True)
    parser.add_argument("--out", dest="out_dtb", required=True)
    parser.add_argument("--enuma", action="store_true",
                        help="skip elish-only feature fixes (BT addr, reboot flag, antenna LDO, audio DAI); keep ABL handoff fixes")
    args = parser.parse_args()
    patch_dtb(args.in_dtb, args.out_dtb, enuma=args.enuma)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
