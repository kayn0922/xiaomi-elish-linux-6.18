// 针对已经完成 OS 移植的线刷包更新启动镜像，保留该包各自的 Magisk 配置和 ODM。
import {readFileSync, writeFileSync, mkdirSync} from "node:fs";
import {
    components, extraFiles, kernelDir, readComponent, softwareFace,
    updateInit, updateVendorManifest, useMiTee,
} from "./packaging/ramdisk.mjs";
import {basename, join} from "node:path";
import {execFileSync} from "node:child_process";
import {gzipSync, gunzipSync} from "node:zlib";
import assert from "node:assert/strict";
import {mapTurnipBgra} from "./packaging/turnip-bgra.mjs";

const [base, output] = process.argv.slice(2);
assert(base && output, "node scripts/pack-display.mjs <base images> <staging images>");
mkdirSync(output, {recursive: true});
const align = (size, unit) => Math.ceil(size / unit) * unit;
const pad = (data, unit) => Buffer.concat([data], align(data.length, unit));
// 可逆引导的候选内核单独打包，正式 dist 保留已验证的版本。
const image = readFileSync(process.env.ELISH_KERNEL_IMAGE || join(kernelDir, "Image"));
const kernelRelease = image.toString("latin1").match(/Linux version (\S+) /)[1];

// 底包中没有的文件沿用 ashmem 的权限和设备号。
function appendFile(records, header, file, inode, data, mode = 0o100644) {
    const name = Buffer.from(file + "\0");
    header.write(mode.toString(16).padStart(8, "0"), 14, 8, "ascii");
    header.write(inode.toString(16).padStart(8, "0"), 6, 8, "ascii");
    header.write(data.length.toString(16).padStart(8, "0"), 54, 8, "ascii");
    header.write(name.length.toString(16).padStart(8, "0"), 94, 8, "ascii");
    records.push(pad(Buffer.concat([header, name]), 4), pad(data, 4));
}

// Android boot v3 使用 4 KiB 页，newc 内每个文件的名称和数据分别对齐到 4 字节。
function rebuildBoot(name) {
    const old = readFileSync(join(base, name));
    const header = Buffer.from(old.subarray(0, 4096));
    assert.equal(header.toString("ascii", 0, 8), "ANDROID!");
    assert.equal(header.readUInt32LE(40), 3);
    const start = 4096 + align(header.readUInt32LE(8), 4096);
    const cpio = gunzipSync(old.subarray(start, start + header.readUInt32LE(12)));
    const pending = new Map(components);
    // 目录中的历史短名可能来自别的平板，只与 K81A 原厂文件逐字节比对。
    const touchFirmware = new Map([["nt36523-csot.bin", "fw01"], ["nt36523-boe.bin", "fw02_pen"]]);
    // 关机充电的 first-stage init 只读 /lib/modules，不执行 overlay.d。
    // 不提供普通 modules.load，避免正常启动时与 early-init 重复注册。
    const chargerFiles = new Map([
        ["lib", null], ["lib/modules", null],
        ["lib/modules/modules.dep", Buffer.from("elish_dual_fg.ko:\n")],
        ["lib/modules/modules.load.charger", Buffer.from("elish_dual_fg.ko\n")],
        ["lib/modules/elish_dual_fg.ko", readComponent("elish_dual_fg.ko")],
    ]);
    // 在第二阶段 init 解析启动脚本前通过 magiskinit 覆盖 init.usb.configfs.rc，
    // 使纯 mtp/ptp 与 mtp,adb/ptp,adb 显式走 FunctionFS，避免命中不存在的 mtp.gs0/ptp.gs1。
    const overlaySystemFiles = new Map([
        ["overlay.d/system", null],
        ["overlay.d/system/etc", null],
        ["overlay.d/system/etc/init", null],
        ["overlay.d/system/etc/init/hw", null],
        ["overlay.d/system/etc/init/hw/init.usb.configfs.rc", readFileSync("scripts/ramdisk/init.usb.configfs.rc")],
    ]);
    const records = [];
    let hasManifest = false;
    let hasTurnip = false;
    let moduleHeader;
    let nextInode = 1;
    let offset = 0;
    for (;;) {
        assert.equal(cpio.toString("ascii", offset, offset + 6), "070701");
        const inode = parseInt(cpio.toString("ascii", offset + 6, offset + 14), 16);
        nextInode = Math.max(nextInode, inode + 1);
        const size = parseInt(cpio.toString("ascii", offset + 54, offset + 62), 16);
        const len = parseInt(cpio.toString("ascii", offset + 94, offset + 102), 16);
        const file = cpio.toString("utf8", offset + 110, offset + 109 + len);
        const body = align(offset + 110 + len, 4);
        const next = align(body + size, 4);
        const key = basename(file);
        if (file === "overlay.d/sbin/" + key && touchFirmware.has(key)) {
            const original = `firmware/novatek/novatek_nt36523_k81a_${touchFirmware.get(key)}.bin`;
            assert(size && cpio.subarray(body, body + size).equals(readFileSync(original)), `触控固件不匹配: ${key}`);
            touchFirmware.delete(key);
        }
        // 人脸试验镜像还改写了 VINTF，不能把它作为后续打包的普通 FPC 底包。
        assert(!file.startsWith("overlay.d/sbin/miface__"), "请使用未启用人脸试验的 FPC 底包");
        if (chargerFiles.has(file) || overlaySystemFiles.has(file) || file === "overlay.d/sbin/adbd_elish" ||
            (useMiTee && file === "overlay.d/sbin/" + key && softwareFace.has(key))) {
            offset = next;
            continue;
        }
        if (file === "overlay.d/sbin/ashmem_linux.ko")
            moduleHeader = Buffer.from(cpio.subarray(offset, offset + 110));
        if (file === "TRAILER!!!") {
            for (const [path, data] of chargerFiles) {
                appendFile(records, Buffer.from(moduleHeader), path, nextInode++, data ?? Buffer.alloc(0),
                    data ? 0o100644 : 0o40755);
            }
            for (const [path, data] of overlaySystemFiles) {
                appendFile(records, Buffer.from(moduleHeader), path, nextInode++, data ?? Buffer.alloc(0),
                    data ? 0o100644 : 0o40755);
            }
            for (const name of extraFiles) {
                if (!pending.has(name)) continue;
                const mode = ["elish618_thermal", "elish618_wait_wifi", "elish618_office_index.sh"].includes(name) ? 0o100755 : 0o100644;
                appendFile(records, Buffer.from(moduleHeader), "overlay.d/sbin/" + name, nextInode++, readComponent(name), mode);
                pending.delete(name);
            }
        }
        const init = file === "overlay.d/init.elish618.rc";
        const manifest = file === "overlay.d/sbin/vendor_manifest_618.xml";
        if (manifest) hasManifest = true;
        if (file === "overlay.d/sbin/vulkan.adreno.so") {
            assert(!hasTurnip, "重复的 Turnip 驱动");
            hasTurnip = true;
            records.push(cpio.subarray(offset, body), pad(mapTurnipBgra(cpio.subarray(body, body + size)), 4));
        } else if (init || manifest || (file === "overlay.d/sbin/" + key && pending.has(key))) {
            const data = init ? updateInit(cpio.toString("utf8", body, body + size))
                : manifest ? updateVendorManifest(cpio.toString("utf8", body, body + size))
                : readComponent(key);
            const entry = Buffer.from(cpio.subarray(offset, body));
            entry.write(data.length.toString(16).padStart(8, "0"), 54, 8, "ascii");
            records.push(entry, pad(data, 4));
            pending.delete(key);
        } else {
            records.push(cpio.subarray(offset, next));
        }
        offset = next;
        if (file === "TRAILER!!!") break;
    }
    assert(hasManifest, "缺少 vendor HAL 主清单");
    assert(hasTurnip, "缺少 Turnip 驱动");
    assert.equal(pending.size, 0, [...pending.keys()].join(", "));
    assert.equal(touchFirmware.size, 0, "缺少面板触控固件: " + [...touchFirmware.keys()].join(", "));
    assert(cpio.subarray(offset).every(b => !b));
    const ramdisk = gzipSync(pad(Buffer.concat(records), 512), {level: 6});
    header.writeUInt32LE(image.length, 8);
    header.writeUInt32LE(ramdisk.length, 12);
    const boot = Buffer.concat([header, pad(image, 4096), pad(ramdisk, 4096)]);
    writeFileSync(join(output, name), boot);
    console.log(name, kernelRelease, boot.length);
}

// 普通树与 ABL 树共用板级配置，分别按目标树的符号解析。
const boardOverlay = join(output, "..", "elish-board.dtbo");
const boardDtsi = ["hall", "audio", "gpu", "thermal", "keyboard"].map(part =>
    readFileSync(`src/kernel/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-${part}.dtsi`, "utf8"));
execFileSync("dtc", ["-@", "-I", "dts", "-O", "dtb", "-o", boardOverlay, "-"], {
    input: "/dts-v1/;\n/plugin/;\n" + boardDtsi.join("\n"),
});

// 第一阶段已经尝试挂载 metadata，不能等 early-init 才处理。原位补空格，
// 保持 newc 条目长度、权限和对齐不变，不修改 Recovery 或厂商重置入口。
function protectFirstStage(ramdisk) {
    const archive = gunzipSync(ramdisk);
    let found = 0;
    for (let pos = 0; pos < archive.length;) {
        assert.equal(archive.toString("ascii", pos, pos + 6), "070701");
        const size = parseInt(archive.toString("ascii", pos + 54, pos + 62), 16);
        const length = parseInt(archive.toString("ascii", pos + 94, pos + 102), 16);
        const file = archive.toString("utf8", pos + 110, pos + 109 + length);
        if (file === "TRAILER!!!") break;
        const start = align(pos + 110 + length, 4);
        pos = align(start + size, 4);
        if (file !== "first_stage_ramdisk/fstab.qcom") continue;
        found++;
        const mounts = new Set();
        const text = archive.toString("utf8", start, start + size).split("\n").map(line => {
            const fields = line.trim().split(/\s+/);
            if (!fields[0].startsWith("/dev/") || !["/metadata", "/data"].includes(fields[1])) return line;
            mounts.add(fields[1]);
            const updated = line.replace(/,formattable(?=,|\s|$)/, "");
            assert(!updated.includes("formattable"), file + ": 无法移除格式化标记");
            return updated.padEnd(line.length);
        }).join("\n");
        assert.equal(mounts.size, 2, "缺少 data 或 metadata 挂载项");
        assert.equal(Buffer.byteLength(text), size);
        archive.write(text, start, size);
    }
    assert.equal(found, 1, "需要唯一的 first_stage_ramdisk/fstab.qcom");
    return gzipSync(archive);
}

// 沿用已匹配 ABL 的节点布局。phandle 属于各自的最终 DTB，不能从普通树照抄。
function rebuildVendorBoot() {
    const name = "vendor_boot.img";
    const old = readFileSync(join(base, name));
    assert.equal(old.toString("ascii", 0, 8), "VNDRBOOT");
    assert.equal(old.readUInt32LE(8), 3);
    const page = old.readUInt32LE(12);
    const start = align(old.readUInt32LE(2096), page);
    const ramdisk = protectFirstStage(old.subarray(start, start + old.readUInt32LE(24)));
    const pos = start + align(old.readUInt32LE(24), page);
    assert.equal(pos + align(old.readUInt32LE(2100), page), old.length);
    const dtb = join(output, "..", "sm8250-xiaomi-elish-abl.dtb");
    writeFileSync(dtb, old.subarray(pos, pos + old.readUInt32LE(2100)));
    execFileSync("fdtoverlay", ["-i", dtb, "-o", dtb, boardOverlay]);
    const get = (type, node, key, tree = dtb) =>
        execFileSync("fdtget", ["-t", type, tree, node, key], {encoding: "utf8"}).trim();
    const touch = get("s", "/__symbols__", "touchscreen");
    const display = get("s", "/__symbols__", "display_panel");
    for (const [adc, channel, label] of [["pm8150_adc", "4d", "skin_therm"],
        ["pm8150_adc", "4e", "pa_therm1"], ["pm8150l_adc", "4e", "skin_msm_therm"]]) {
        const input = `${get("s", "/__symbols__", adc)}/channel@${channel}`;
        assert.equal(get("s", input, "label"), label);
        assert.equal(get("x", input, "reg"), channel);
    }
    // 校验 Pogo 磁吸键盘所需的第二路 USB2 Host、HS PHY 供电与 GPIO155 pinctrl 已叠加进 ABL DTB。
    const usb2 = get("s", "/__symbols__", "usb_2");
    const usb2Dwc3 = get("s", "/__symbols__", "usb_2_dwc3");
    const usb2Phy = get("s", "/__symbols__", "usb_2_hsphy");
    const kbPin = `${get("s", "/__symbols__", "tlmm")}/keyboard-mcu-default-state`;
    assert.equal(get("s", usb2, "status"), "okay");
    assert.equal(get("s", usb2Phy, "status"), "okay");
    assert.equal(get("s", usb2Dwc3, "dr_mode"), "host");
    assert.equal(get("s", usb2Dwc3, "maximum-speed"), "high-speed");
    assert.equal(get("x", usb2Dwc3, "phys"), get("x", usb2Phy, "phandle"));
    assert.equal(get("x", usb2Dwc3, "pinctrl-0"), get("x", kbPin, "phandle"));
    // 覆盖层要同时保留 USB 数据端点和模拟音频链，两端不能引用其他 DTB 的 phandle。
    const connector = get("s", "/__symbols__", "pm8150b_typec") + "/connector";
    const codec = get("s", "/__symbols__", "wcd938x");
    const mux = get("s", "/__symbols__", "i2c15") + "/typec-mux@42";
    const sbu = connector + "/ports/port@2/endpoint";
    assert.equal(get("s", mux, "compatible"), "fcs,fsa4480");
    assert.equal(get("x", connector, "mode-switch"), get("x", codec, "phandle"));
    assert.equal(get("x", sbu, "remote-endpoint"), get("x", mux + "/port/endpoint", "phandle"));
    assert.equal(get("x", mux + "/port/endpoint", "remote-endpoint"), get("x", sbu, "phandle"));
    assert(get("x", connector + "/ports/port@0/endpoint", "remote-endpoint"));
    // 对齐原厂 PD 协商窗口，防止小米 67W A-to-C 充电头在 310ms 默认超时触发 Hard Reset 断流。
    execFileSync("fdtput", ["-t", "u", dtb, connector, "sink-wait-cap-time-ms", "620"]);
    assert(image.includes("fcs,fsa4480"), "Type-C 模拟音频开关必须内建");
    const handle = get("x", display, "phandle");
    // 不继承底包的厂商选择。ABL 给出真实 ID 后，由内核在枚举前同时填写面板和固件。
    assert(image.includes("qcom,mdss_dsi_k81_42_02_0a_dual_cphy_video") &&
           image.includes("qcom,mdss_dsi_k81_35_02_0b_dual_cphy_video"), "内核不支持双面板自动识别");
    execFileSync("fdtput", ["-t", "s", dtb, "/", "model", "Xiaomi Mi Pad 5 Pro (elish)"]);
    execFileSync("fdtput", ["-t", "s", dtb, display, "compatible", "xiaomi,elish-auto-nt36523", "novatek,nt36523"]);
    execFileSync("fdtput", ["-t", "s", dtb, touch, "firmware-name", "novatek/nt36523.bin"]);
    execFileSync("fdtput", ["-t", "x", dtb, touch, "panel", handle]);
    assert.equal(get("x", touch, "panel"), handle);
    // 与 wm_adsp 的 system_name 和 ASoC name_prefix 组合对应。
    for (const amp of ["trh","tlh","trl","tll","brh","blh","bll","brl"]) {
        const speaker = get("s", "/__symbols__", "spk_" + amp);
        assert.equal(get("s", speaker, "sound-name-prefix"), amp.toUpperCase());
        execFileSync("fdtput", ["-t", "s", dtb, speaker, "cirrus,subsystem-id", "elish"]);
    }
    const tree = readFileSync(dtb);
    const header = Buffer.from(old.subarray(0, start));
    // 原机只在 panic 时请求热复位。普通重启强制走 RESET2 曾让 K81A 停在关机末尾。
    const cmdline = header.subarray(28, 28 + 2048);
    const args = cmdline.toString("ascii").split("\0", 1)[0].split(" ");
    cmdline.fill(0);
    cmdline.write(args.filter(arg => arg !== "reboot=warm").join(" "), "ascii");
    header.writeUInt32LE(ramdisk.length, 24);
    header.writeUInt32LE(tree.length, 2100);
    const vendor = Buffer.concat([header, pad(ramdisk, page), pad(tree, page)]);
    writeFileSync(join(output, name), vendor);
    console.log(name, "touch ->", display, handle);
}

rebuildBoot("boot.img");
if (useMiTee) process.exit(0);
rebuildBoot("boot_noroot.img");
rebuildVendorBoot();
