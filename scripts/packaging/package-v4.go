package main

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	"io"
	"log"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
)

const (
	releaseBase   = "elish-OS4.0.6.0.XPYCNXM-6.18.32-v4"
	releaseFormal = "elish-OS4.0.6.0.XPYCNXM-6.18.32-release-v4"
)

// 核对 boot.img / boot_noroot.img 中新增的 FunctionFS USB 规则覆盖与仓库源码一致。
func checkUsbConfigfsOverlay(boot string, expected []byte) {
	actual := ramdiskEntry(boot, "overlay.d/system/etc/init/hw/init.usb.configfs.rc")
	if !bytes.Equal(actual, expected) {
		log.Fatalf("%s 的 init.usb.configfs.rc 覆盖与仓库不一致", boot)
	}
}

func check(err error) {
	if err != nil {
		log.Fatal(err)
	}
}

// 只读指定的 newc 条目，不能把 ramdisk 中的其他脚本或二进制当成生效配置。
func ramdiskEntry(boot, entry string) []byte {
	file, err := os.Open(boot)
	check(err)
	defer file.Close()
	var header [44]byte
	_, err = io.ReadFull(file, header[:])
	check(err)
	var start, size int64
	switch string(header[:8]) {
	case "ANDROID!":
		if binary.LittleEndian.Uint32(header[40:]) != 3 {
			log.Fatal("仅支持 boot v3")
		}
		kernel := int64(binary.LittleEndian.Uint32(header[8:]))
		start = 4096 + (kernel+4095)/4096*4096
		size = int64(binary.LittleEndian.Uint32(header[12:]))
	case "VNDRBOOT":
		if binary.LittleEndian.Uint32(header[8:]) != 3 || binary.LittleEndian.Uint32(header[12:]) != 4096 {
			log.Fatal("仅支持 4096 字节页的 vendor_boot v3")
		}
		start = 4096
		size = int64(binary.LittleEndian.Uint32(header[24:]))
	default:
		log.Fatalf("不是 Android 启动镜像：%s", boot)
	}
	command := exec.Command("bsdtar", "-xOf", "-", entry)
	command.Stdin = io.NewSectionReader(file, start, size)
	command.Stderr = os.Stderr
	data, err := command.Output()
	check(err)
	return data
}

// 从实际要分发的两份 boot 读取标记，避免拿旧镜像搭配新版升级检查。
func checkUpgradeTarget(boot string, script []byte) {
	init := ramdiskEntry(boot, "overlay.d/init.elish618.rc")
	// 档案标签一致仍可能误入软件认证模板。两种启动镜像必须与来源检查使用相同的原厂入口。
	if regexp.MustCompile(`(?m)^[ \t]*(service|start)[ \t]+elish618_(gatekeeper|keymint)\b`).Match(init) {
		log.Fatalf("%s 混入软件认证服务", boot)
	}
	for service, program := range map[string]string{
		"vendor.qseecomd":  "/vendor/bin/qseecomd",
		"elish_keymaster":  "/vendor/bin/hw/android.hardware.keymaster@4.0-service-qti",
		"elish_gatekeeper": "/vendor/bin/hw/android.hardware.gatekeeper@1.0-service-qti",
	} {
		name := regexp.QuoteMeta(service)
		definitions := regexp.MustCompile(`(?m)^[ \t]*service[ \t]+`+name+`[ \t]+(\S+)`).FindAllSubmatch(init, -1)
		started := regexp.MustCompile(`(?m)^[ \t]*start[ \t]+` + name + `[ \t]*$`).Match(init)
		checked := regexp.MustCompile(`(?m)^check_provider ` + name + ` ` + regexp.QuoteMeta(program) + `$`).Match(script)
		if len(definitions) != 1 || string(definitions[0][1]) != program || !started || !checked {
			log.Fatalf("%s 的 %s 与原厂认证档案或来源预检不一致", boot, service)
		}
	}
	for _, field := range []string{"generation", "profile"} {
		property := field
		if field == "profile" {
			property = "data_profile"
		}
		target := regexp.MustCompile(`(?m)^target_`+field+`=([a-z0-9-]+)$`).FindAllSubmatch(script, -1)
		actual := regexp.MustCompile(`(?m)^[ \t]*setprop ro\.elish618\.`+property+` ([a-z0-9-]+)$`).FindAllSubmatch(init, -1)
		if len(target) != 1 || len(actual) != 1 || !bytes.Equal(target[0][1], actual[0][1]) {
			log.Fatalf("%s 的 %s 与升级脚本不一致或不唯一", boot, property)
		}
		if field == "generation" && !strings.HasSuffix(releaseBase, "-v"+string(target[0][1])) {
			log.Fatal("发布包名与目标代数不一致")
		}
	}
}

func main() {
	args := os.Args[1:]
	formalRelease := false
	if len(args) > 0 && args[0] == "--release" {
		formalRelease = true
		args = args[1:]
	}
	checkOnly := len(args) == 2 && args[0] == "--check-boot"
	if !checkOnly && len(args) != 3 {
		log.Fatal("用法：package-v4 [--release] <解包的 v3 目录> <新启动镜像目录> <新 super.img> 或 package-v4 [--release] --check-boot <新启动镜像目录>")
	}
	// 候选包按实际 rc 目录名编号；传入 --release 时生成正式 release-v4 命名包。
	boot, err := filepath.EvalSymlinks(args[1])
	check(err)
	candidate := filepath.Base(filepath.Dir(boot))
	if filepath.Base(boot) != "images" || !regexp.MustCompile(`^rc[1-9][0-9]*$`).MatchString(candidate) {
		log.Fatal("请指定 rc编号/images 目录，不使用未编号或诊断镜像打包")
	}
	release := releaseBase + "-" + candidate + "-test"
	if formalRelease {
		release = releaseFormal
	}
	upgrade, err := os.ReadFile("deploy/fastboot/check-upgrade.sh")
	check(err)
	upgrade = bytes.ReplaceAll(upgrade, []byte("\r\n"), []byte("\n"))
	usbConfigfs, err := os.ReadFile("scripts/ramdisk/init.usb.configfs.rc")
	check(err)
	for _, name := range []string{"boot.img", "boot_noroot.img"} {
		checkUpgradeTarget(filepath.Join(boot, name), upgrade)
		checkUsbConfigfsOverlay(filepath.Join(boot, name), usbConfigfs)
	}
	fstab := ramdiskEntry(filepath.Join(boot, "vendor_boot.img"), "first_stage_ramdisk/fstab.qcom")
	for mount, filesystem := range map[string]string{"/data": "f2fs", "/metadata": "ext4"} {
		lines := regexp.MustCompile(`(?m)^[ \t]*/dev/\S+[ \t]+`+mount+`[ \t]+.*$`).FindAll(fstab, -1)
		if len(lines) != 1 || bytes.Contains(lines[0], []byte("formattable")) {
			log.Fatalf("vendor_boot 缺少 %s 保数据保护", mount)
		}
		// a1 档案不允许悄悄切换文件系统或引入加密迁移。inlinecrypt 本身不表示 FBE。
		fields := strings.Fields(string(lines[0]))
		if len(fields) < 5 || fields[2] != filesystem {
			log.Fatalf("vendor_boot 的 %s 文件系统与 a1 档案不符", mount)
		}
		for _, option := range strings.Split(fields[4], ",") {
			name, _, _ := strings.Cut(option, "=")
			switch name {
			case "fileencryption", "metadata_encryption", "forceencrypt", "forcefdeorfbe", "encryptable":
				log.Fatalf("vendor_boot 的 %s 含 %s，需要独立迁移方案", mount, name)
			}
		}
	}
	if checkOnly {
		fmt.Println(release, "两种 boot 的认证入口、升级档案和 vendor_boot 第一阶段 fstab 检查通过，未打包。")
		return
	}
	base, super := args[0], args[2]
	const regdb = "wireless-regdb-2026.09.03"
	license, err := exec.Command("tar", "-xOJf", "build/"+regdb+".tar.xz", regdb+"/LICENSE").Output()
	check(err)

	check(os.MkdirAll("dist", 0755))
	out := filepath.Join("dist", release+".tgz")
	if _, err := os.Lstat(out); !os.IsNotExist(err) {
		log.Fatalf("不能创建 %s，请核对候选编号和已有文件", out)
	}
	file, err := os.OpenFile(out+".part", os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0644)
	check(err)
	archiveHash := sha256.New()
	compressed, err := gzip.NewWriterLevel(io.MultiWriter(file, archiveHash), gzip.BestSpeed)
	check(err)
	archive := tar.NewWriter(compressed)
	var sums bytes.Buffer

	// super 超过 8 GiB，使用 PAX 大文件记录。校验和覆盖入包的实际字节（含 Windows 换行）。
	add := func(name string, source io.Reader, size int64, mode int64) {
		if size == 0 {
			log.Fatalf("空文件：%s", name)
		}
		check(archive.WriteHeader(&tar.Header{Name: release + "/" + name, Mode: mode,
			Size: size, Typeflag: tar.TypeReg, Format: tar.FormatPAX}))
		digest := sha256.New()
		_, err := io.Copy(io.MultiWriter(archive, digest), source)
		check(err)
		if name != "SHA256SUMS.txt" {
			fmt.Fprintf(&sums, "%x  %s\n", digest.Sum(nil), name)
		}
	}
	addFile := func(name, path string) {
		input, err := os.Open(path)
		check(err)
		info, err := input.Stat()
		check(err)
		add(name, input, info.Size(), 0644)
		check(input.Close())
	}

	// 不递归复制底包或构建目录，防止旧面板镜像、调试文件和签名材料混入。
	addFile("README.md", "docs/RELEASE.md")
	// Windows 也通过 adb 标准输入交给 Android sh，必须保留 LF。
	add("check-upgrade.sh", bytes.NewReader(upgrade), int64(len(upgrade)), 0644)
	diagnosis, err := os.ReadFile("scripts/diagnose-shutdown.sh")
	check(err)
	diagnosis = bytes.ReplaceAll(diagnosis, []byte("\r\n"), []byte("\n"))
	add("diagnose-shutdown.sh", bytes.NewReader(diagnosis), int64(len(diagnosis)), 0644)
	addFile("FACE-LICENSES.txt", "docs/FACE-LICENSES.txt")
	add("WIRELESS-REGDB-LICENSE.txt", bytes.NewReader(license), int64(len(license)), 0644)
	addFile("Magisk-v31.1.apk", filepath.Join(base, "Magisk-v31.1.apk"))
	for _, script := range []string{"flash_all", "flash_all_except_storage", "flash_all_no_magisk", "flash_all_except_storage_no_magisk"} {
		for _, ext := range []string{".sh", ".bat"} {
			name := script + ext
			data, err := os.ReadFile(filepath.Join("deploy/fastboot", name))
			check(err)
			text := strings.ReplaceAll(string(data), "\r\n", "\n")
			mode := int64(0755)
			if ext == ".bat" {
				text = strings.ReplaceAll(text, "\n", "\r\n")
				mode = 0644
			}
			add(name, strings.NewReader(text), int64(len(text)), mode)
		}
	}
	for _, name := range []string{"dtbo.img", "metadata.img", "vbmeta.img", "vbmeta_system.img"} {
		addFile("images/"+name, filepath.Join(base, "images", name))
	}
	for _, name := range []string{"boot.img", "boot_noroot.img", "vendor_boot.img"} {
		addFile("images/"+name, filepath.Join(boot, name))
	}
	addFile("images/super.img", super)
	add("SHA256SUMS.txt", bytes.NewReader(sums.Bytes()), int64(sums.Len()), 0644)
	check(archive.Close())
	check(compressed.Close())
	check(file.Close())
	check(os.Rename(out+".part", out))
	fmt.Printf("%x  %s\n", archiveHash.Sum(nil), filepath.Base(out))
}
