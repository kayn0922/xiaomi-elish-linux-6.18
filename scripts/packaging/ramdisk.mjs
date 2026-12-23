// elish 的启动文件、认证服务选择和 VINTF 声明。镜像格式处理见 pack-display.mjs。
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFileSync} from "node:fs";
import {basename, join} from "node:path";

export const kernelDir = process.env.ELISH_DIST_DIR || "dist";
const qteeDir = process.env.ELISH_QTEE_DIR || "build/qtee";
export const components = new Map([
    ["elish618_allocator", "build/graphics/elish618_allocator"],
    ["elish618_composer3", "build/graphics/elish618_composer3"],
    ["elish618_bluetooth", "build/graphics/elish618_bluetooth"],
    ["elish618_thermal", "build/graphics/elish618_thermal"],
    ["elish618_wait_wifi", "build/graphics/elish618_wait_wifi"],
    ["elish618_gatekeeper", "build/graphics/elish618_gatekeeper"],
    ["elish618_touch_settings.jar", "build/graphics/elish618_touch_settings.jar"],
    ["elish618_wifi_only.xml", "scripts/ramdisk/elish618_wifi_only.xml"],
    ...["adb", "adb_guardian", "watchdog", "early", "props", "bt_audio", "common", "otg", "office_index", "mediadrm"].map(name => {
        const file = `elish618_${name}.sh`;
        return [file, join("scripts/ramdisk", file)];
    }),
    ["audio64.primary.kona.so", "build/graphics/lib64/audio.primary.kona.so"],
    ["audio32.primary.kona.so", "build/graphics/lib32/audio.primary.kona.so"],
]);
for (const name of ["ashmem_linux", "elish_dual_fg", "qcomtee", "nt36523_ts", "v4l2-mem2mem", "venus-core",
                    "venus-dec", "venus-enc", "videobuf2-dma-contig"]) {
    components.set(name + ".ko", join(kernelDir, name + ".ko"));
}

// 兼容已有构建参数：ELISH_FPC 开启的是原厂认证链，不选择实际传感器。
export const useFpc = process.env.ELISH_FPC === "1";
export const useMiTee = process.env.ELISH_MIFACE === "1";
// 两种服务互斥。普通版本保留独立触控桥，TEE 试验不加载软件比对。
export const softwareFace = new Map([
    ["elish618_facesvc.sh", "scripts/ramdisk/elish618_facesvc.sh"],
    ["elish618_facesvc.jar", "build/graphics/elish618_facesvc.jar"],
    ...["libopencv_java4.so", "libc++_shared.so", "yunet.onnx", "sface.onnx"]
        .map(file => [file, join("build/face", file)]),
]);
const faceDigests = new Map();
export const extraFiles = ["elish_dual_fg.ko", "qcomtee.ko", "elish618_touch_settings.jar", "elish618_thermal", "elish618_wait_wifi"];
if (useFpc) {
    components.set("elish618_fingerprint.sh", "scripts/ramdisk/elish618_fingerprint.sh");
    extraFiles.push("elish618_fingerprint.sh");
    for (const file of ["elish_fpc.ko", "elish_qseecom.ko", "libion.so"]) {
        components.set(file, join(qteeDir, file));
        extraFiles.push(file);
    }
}

if (!useMiTee) {
    for (const [file, source] of softwareFace) {
        components.set(file, source);
        extraFiles.push(file);
    }
} else {
    // 试验仅引入厂商用户态和 TA，不打包其他机型的内核模块和虚拟机固件。
    assert(useFpc, "人脸试验必须保留原厂指纹和凭据服务");
    components.set("elish_qseecom.ko", "build/miface/elish_qseecom.ko");
    const root = "build/miface/verified";
    // 只打包审核过的原厂组件，不能让目录里额外的 so 覆盖本机 VNDK 库。
    const manifest = "src/qtee/qseecom/miface.sha256";
    components.set("miface__miface.sha256", manifest);
    for (const line of readFileSync(manifest, "utf8").trimEnd().split("\n")) {
        const [digest, path] = line.split("  ");
        const key = "miface__" + basename(path);
        faceDigests.set(key, digest);
        components.set(key, join(root, basename(path)));
    }
    components.set("miface__elish.xml",
        "build/port-os4.0.6.0/elish_live_ref/files/device_features/elish.xml");
    for (const file of ["miface-mount.sh", "android.hardware.biometrics.face.xml"])
        components.set("miface__" + file, join("scripts/ramdisk", file));
    extraFiles.push(...Array.from(components.keys()).filter(name => name.startsWith("miface__")));
}
extraFiles.push("elish618_common.sh", "elish618_otg.sh", "elish618_office_index.sh", "elish618_wifi_only.xml", "elish618_mediadrm.sh");

// 从当前停用清单生成服务覆盖，避免旧模板继续屏蔽已经恢复的原厂服务。
export function updateInit(old) {
    let baseRc = readFileSync("scripts/ramdisk/init.elish618.base.rc", "utf8");
    if (useFpc) {
        // 只移除软件认证宿主，保留同一模板里的显示、音频和启动任务。
        baseRc = baseRc.replace(/^    start elish618_(keymint|gatekeeper)\n/gm, "")
            .replace(/^service elish618_(keymint|gatekeeper) [^\n]*\n(?:    [^\n]*\n)+/gm, "");
        assert(!baseRc.includes("elish618_keymint") && !baseRc.includes("elish618_gatekeeper"));
    }
    const header = readFileSync("scripts/ramdisk/disabled_419_services.txt", "utf8")
        .split("\n").map(line => line.trim()).filter(line => line && !line.startsWith("#"))
        .filter(name => !useFpc || !["vendor.fps_hal", "vendor.qseecomd", "vendor.mtdservice-1-3",
                                     "perf-hal-2-2"].includes(name))
        .filter(name => !useMiTee || name !== "qteeconnector-hal-1-0")
        // 这些覆盖项只执行 true，显式使用无特权用户，不继承 init 的 root 默认值。
        .map(name => `service ${name} /system/bin/true\n    user nobody\n    override\n    disabled\n    oneshot\n`)
        .join("\n");
    const tail = old.indexOf("\n# 无 Root 版");
    const fpRc = useFpc ? readFileSync("scripts/ramdisk/init.elish618.fpc.rc", "utf8") : "";
    const faceFile = useMiTee ? "init.elish618.miface.rc" : "init.elish618.face2d.rc";
    const faceRc = "\n" + readFileSync(join("scripts/ramdisk", faceFile), "utf8");
    return Buffer.from(header + "\n" + baseRc + "\n" + fpRc + faceRc + (tail < 0 ? "" : old.slice(tail)));
}

export function updateVendorManifest(manifest) {
    // 单独保留原厂 HIDL 片段，不替换厂商温控守护进程或内核调速器；
    // 同时声明 ITouchFeature AIDL V1 桩，避免 HyperOS 4 蓝牙 HID 连接时死等该服务。
    assert(manifest.includes("</manifest>") && !manifest.includes("android.hardware.thermal"));
    const tfBlock = manifest.includes("vendor.xiaomi.hw.touchfeature") ? "" : `    <hal format="aidl">
        <name>vendor.xiaomi.hw.touchfeature</name>
        <version>1</version>
        <fqname>ITouchFeature/default</fqname>
    </hal>
`;
    const updated = manifest.replace("</manifest>", `    <hal format="aidl">
        <name>android.hardware.thermal</name>
        <version>1</version>
        <fqname>IThermal/default</fqname>
    </hal>
${tfBlock}</manifest>`);
    return useFpc ? restoreBiometricHals(updated) : Buffer.from(updated);
}

// 原厂 manifest_fpc.xml 里的小米扩展仅为注释。实际声明位于主清单，
// 从同机的原始清单提取，保留已经移植的其他 HAL。
export function restoreBiometricHals(manifest) {
    const stock = readFileSync("build/vendor-manifest-orig.xml", "utf8");
    const entries = stock.match(/<hal format="hidl">[\s\S]*?<\/hal>/g);
    // keystore2 使用平台提供的 Keymaster 兼容层，不能再同时协商软件共享密钥。
    // 软件宿主还附带三个小米 AIDL 声明。原机查找设备走独立的 mtd@1.3 HIDL。
    const software = new Set(["android.hardware.gatekeeper", "android.hardware.security.keymint",
        "android.hardware.security.sharedsecret", "android.hardware.security.secureclock",
        "vendor.xiaomi.hardware.misauth", "vendor.xiaomi.hardware.miauthsecretd",
        "vendor.xiaomi.hardware.aidl.mtdservice"]);
    manifest = manifest.replace(/<hal format="aidl">[\s\S]*?<\/hal>/g, entry => {
        const name = entry.match(/<name>([^<]+)<\/name>/)?.[1];
        return software.has(name) ? "" : entry;
    });
    for (const name of ["vendor.xiaomi.hardware.fingerprintextension", "android.hardware.gatekeeper",
                        "android.hardware.keymaster", "vendor.qti.hardware.perf"]) {
        const entry = entries.find(hal => hal.includes("<name>" + name + "</name>"));
        assert(entry, "原厂主清单缺少 " + name);
        if (!manifest.includes(entry)) manifest = manifest.replace("</manifest>", "    " + entry + "\n</manifest>");
    }
    if (useMiTee) {
        const connector = entries.find(hal => hal.includes("<name>vendor.qti.hardware.qteeconnector</name>"));
        assert(connector);
        if (!manifest.includes("<name>vendor.qti.hardware.qteeconnector</name>"))
            manifest = manifest.replace("</manifest>", connector + "\n</manifest>");
        // 与 piano ODM 的两个 VINTF 片段一致，随现有 vendor 主清单在 early-init 生效。
        const face = `    <hal format="aidl">
        <name>android.hardware.biometrics.face</name>
        <version>4</version>
        <fqname>IFace/default</fqname>
    </hal>
    <hal format="aidl">
        <name>vendor.xiaomi.hardware.aek</name>
        <fqname>IAEKService/default</fqname>
    </hal>`;
        manifest = manifest.replace("</manifest>", face + "\n</manifest>");
    }
    return Buffer.from(manifest);
}

export function readComponent(name) {
    const data = readFileSync(components.get(name));
    if (faceDigests.has(name))
        assert.equal(createHash("sha256").update(data).digest("hex"), faceDigests.get(name),
            "原厂人脸组件未通过 SHA-256 校验: " + name);
    if (name !== "miface__elish.xml") return data;
    // 保留 elish 的硬件特性，仅让系统设置选择 AIDL 人脸服务。
    const line = '    <bool name="support_tee_face_unlock">true</bool>';
    assert(data.includes("</features>") && !data.includes("support_tee_face_unlock"));
    return Buffer.from(data.toString().replace("</features>", line + "\n</features>"));
}
