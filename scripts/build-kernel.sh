#!/usr/bin/env bash
# 在区分大小写的 Docker Linux 卷中编译小米平板 5 Pro (elish) 的 Linux 6.18.32 内核
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE_NAME="${IMAGE_NAME:-elish-kernel-builder:arm64}"
# 旧卷有已应用 0010 的标记，但键盘 Makefile 可能只剩 Pogo 键盘一行。
VOLUME_NAME="${VOLUME_NAME:-elish-6.18.32}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 8)}"
KERNEL_VER="6.18.32"
DIST_DIR="${ELISH_DIST_DIR:-${ROOT_DIR}/dist}"
SIGNING_ARGS=()
CACHE_ARGS=()
if [ -n "${ELISH_MSM_CACHE_VOLUME:-}" ]; then
  # 只读复用相同 MSM 寄存器描述生成的头文件，其他目标仍在新卷中编译。
  MSM_PATH="out-${KERNEL_VER}/drivers/gpu/drm/msm/generated"
  CACHE_ARGS=(--mount "type=volume,src=${ELISH_MSM_CACHE_VOLUME},dst=/work/${MSM_PATH},volume-subpath=${MSM_PATH},readonly"
              --mount "type=volume,src=${ELISH_MSM_CACHE_VOLUME},dst=/cached-msm,volume-subpath=linux-${KERNEL_VER}/drivers/gpu/drm/msm,readonly")
fi

if [ -n "${ELISH_MODULE_SIGNING_KEY:-}" ]; then
  if [ ! -f "${ELISH_MODULE_SIGNING_KEY}" ] || [ ! -r "${ELISH_MODULE_SIGNING_KEY}" ]; then
    echo '错误: ELISH_MODULE_SIGNING_KEY 必须指向可读取的 PEM 签名密钥。' >&2
    exit 1
  fi
  KEY_PATH="$(cd "$(dirname "${ELISH_MODULE_SIGNING_KEY}")" && pwd -P)/$(basename "${ELISH_MODULE_SIGNING_KEY}")"
  SIGNING_ARGS=(--mount "type=bind,src=${KEY_PATH},dst=/run/elish-module-signing.pem,readonly"
                --env ELISH_SIGNING_KEY=/run/elish-module-signing.pem)
fi

mkdir -p "${DIST_DIR}/dtbs" "${ROOT_DIR}/build"

if ! docker image inspect "${IMAGE_NAME}" >/dev/null 2>&1; then
  echo "==> 本地未找到构建容器镜像 ${IMAGE_NAME}，正在从 deploy/Dockerfile 构建..."
  docker build -t "${IMAGE_NAME}" "${ROOT_DIR}/deploy"
fi

if [ ! -d "${ROOT_DIR}/firmware/qcom" ] || [ ! -d "${ROOT_DIR}/firmware/novatek" ]; then
  echo "错误: 缺少 ${ROOT_DIR}/firmware/ 目录下的原机固件（Adreno / QCA6390 / NT36523），请先运行 ./scripts/extract-device-deps.sh 提取。" >&2
  exit 1
fi

# cfg80211 在 vendor 挂载前请求签名库，它和 QCA6390 自身的 regdb.bin 不能互换。
REGDB=wireless-regdb-2026.09.03
REGDB_ARCHIVE="${ROOT_DIR}/build/${REGDB}.tar.xz"
if [ ! -s "$REGDB_ARCHIVE" ]; then
  curl -fL --remove-on-error "https://cdn.kernel.org/pub/software/network/wireless-regdb/${REGDB}.tar.xz" -o "$REGDB_ARCHIVE"
fi
printf '%s  %s\n' b22e0901227b820cd1c280abe681a15b773a5103a5e10dc442e94ebb34cbf58d "$REGDB_ARCHIVE" | shasum -a 256 -c -
tar -xJf "$REGDB_ARCHIVE" -C "${ROOT_DIR}/firmware" --strip-components=1 \
  "$REGDB/regulatory.db" "$REGDB/regulatory.db.p7s"

docker run --rm \
  ${SIGNING_ARGS[@]+"${SIGNING_ARGS[@]}"} \
  -v "${VOLUME_NAME}:/work" \
  ${CACHE_ARGS[@]+"${CACHE_ARGS[@]}"} \
  -v "${ROOT_DIR}/build:/host-build" \
  -v "${ROOT_DIR}/config:/host-config:ro" \
  -v "${ROOT_DIR}/src/kernel:/elish-kernel:ro" \
  -v "${ROOT_DIR}/patches:/host-patches:ro" \
  -v "${ROOT_DIR}/firmware:/src/firmware:ro" \
  -v "${ROOT_DIR}/src/ashmem_elish:/src/ashmem_elish:ro" \
  -v "${ROOT_DIR}/src/dual_fuel_gauge:/src/dual_fuel_gauge:ro" \
  -v "${ROOT_DIR}/src/qtee:/src/qtee:ro" \
  -v "${DIST_DIR}:/host-dist" \
  "${IMAGE_NAME}" bash -c "
set -euo pipefail
SRC=/work/linux-${KERNEL_VER}
export KBUILD_BUILD_VERSION=release KBUILD_BUILD_USER=elish KBUILD_BUILD_HOST=release
OUT=/work/out-${KERNEL_VER}
MOD_STAGE=/work/modules-stage
TARBALL=/host-build/linux-${KERNEL_VER}.tar.xz

mkdir -p \"\${OUT}\" \"\${MOD_STAGE}\"
# 从老工作卷迁移时，旧的触控补丁已改写多处源文件，保留原树并重新解包。
if compgen -G \"\${SRC}/.applied_0003-input-touchscreen-*\" >/dev/null; then
  mv -T \"\${SRC}\" \"\${SRC}-old-input\"
fi
if [ ! -d \"\${SRC}\" ]; then
  if [ ! -s \"\${TARBALL}\" ]; then
    echo '==> 正在从 kernel.org 下载 Linux ${KERNEL_VER} 源码包...'
    curl -fL \"https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-${KERNEL_VER}.tar.xz\" -o \"\${TARBALL}\"
  fi
  echo '==> 正在解压 Linux ${KERNEL_VER} 到区分大小写的 Docker 卷...'
  mkdir -p \"\${SRC}\"
  tar -xf \"\${TARBALL}\" --strip-components=1 -C \"\${SRC}\"
fi
cd \"\${SRC}\"

echo '==> 检查并幂等应用 elish ${KERNEL_VER} 内核补丁...'
for pf in /host-patches/0001-*.patch /host-patches/000[4-9]-*.patch /host-patches/001[01689]-*.patch /host-patches/00[2-6][0-9]-*.patch; do
  if [ -f \"\${pf}\" ]; then
    stamp=\".applied_\$(basename \"\${pf}\")\"
    # 反向预检须固定方向，不能让 patch 自动切回正向并把未应用项误判为已应用。
    if [ -f \"\${stamp}\" ] || patch -p1 -R --force --dry-run -s < \"\${pf}\" >/dev/null 2>&1; then
      touch \"\${stamp}\"
      echo \"  [已应用] \$(basename \"\${pf}\")\"
    else
      echo \"  [应用中] \$(basename \"\${pf}\")\"
      patch -p1 < \"\${pf}\"
      touch \"\${stamp}\"
    fi
  fi
done

# 显示与触控直接使用工程中的完整驱动，旧卷的补丁标记不能参与此目录的构建。
cp -a /elish-kernel/. ./
if [ -d /cached-msm ]; then
  cmp /cached-msm/Makefile drivers/gpu/drm/msm/Makefile
  diff -qr /cached-msm/registers drivers/gpu/drm/msm/registers
  ln -sf /bin/false /usr/bin/python3
fi

if ! grep -Eq 'CONFIG_KEYBOARD_GPIO[)][[:space:]]*[+]=[[:space:]]*gpio_keys[.]o' drivers/input/keyboard/Makefile; then
  echo '错误: 工作卷的键盘 Makefile 缺少 gpio_keys.o，请使用默认卷或指定新的 VOLUME_NAME。' >&2
  exit 1
fi

echo '==> 生成基础 arm64 defconfig 并合并 elish 配置片段...'
make O=\"\${OUT}\" ARCH=arm64 defconfig
./scripts/kconfig/merge_config.sh -m -O \"\${OUT}\" \"\${OUT}/.config\" /host-config/elish-6.18.32-android.fragment
./scripts/config --file \"\${OUT}/.config\" --set-str MODULE_SIG_KEY \"\${ELISH_SIGNING_KEY:-certs/signing_key.pem}\"
make O=\"\${OUT}\" ARCH=arm64 olddefconfig

echo '==> 校验关键配置项...'
if ! grep -q '^CONFIG_QFMT_V2=y$' \"\${OUT}/.config\"; then
  echo '错误: userdata 挂载需要内建的 V2 配额格式驱动。' >&2
  exit 1
fi
for opt in DRM_PANEL_NOVATEK_NT36523 OF_DYNAMIC OF_OVERLAY BACKLIGHT_KTZ8866 BT_BREDR BT_LE BT_HIDP UHID HID_GENERIC HID_MULTITOUCH INPUT_EVDEV USB_XHCI_PLATFORM USB_STORAGE USB_UAS BLK_DEV_SD VFAT_FS EXFAT_FS NLS_UTF8 CFG80211_CERTIFICATION_ONUS ATH_REG_DYNAMIC_USER_REG_HINTS; do
  if ! grep -qx \"CONFIG_\${opt}=y\" \"\${OUT}/.config\"; then
    echo \"错误: 蓝牙输入或 OTG 存储缺少内建的 CONFIG_\${opt}。\" >&2
    exit 1
  fi
done
grep -E '^(CONFIG_LOCALVERSION|CONFIG_ARM64_VA_BITS|CONFIG_QCOM_TZMEM_MODE_|CONFIG_QCOM_QSEECOM|CONFIG_DRM_MSM=|CONFIG_ANDROID_BINDER_IPC|CONFIG_LRU_GEN|CONFIG_DRM_PANEL_NOVATEK_NT36523|CONFIG_BACKLIGHT_KTZ8866|CONFIG_BATTERY_BQ27XXX_I2C|CONFIG_SCSI_UFS_QCOM|CONFIG_ATH11K_PCI|CONFIG_BT_HCIUART_QCA|CONFIG_ZRAM|CONFIG_EROFS_FS|CONFIG_F2FS_FS|CONFIG_DEFAULT_BBR|CONFIG_PSTORE_CONSOLE|CONFIG_MODULE_SIG|CONFIG_MODULE_SIG_FORCE|CONFIG_MODULE_SIG_SHA256)=' \"\${OUT}/.config\" | sort

if ! { grep -q '^CONFIG_MODULE_SIG=y$' \"\${OUT}/.config\" && grep -q '^CONFIG_MODULE_SIG_FORCE=y$' \"\${OUT}/.config\" &&
       grep -q '^CONFIG_MODULE_SIG_ALL=y$' \"\${OUT}/.config\" && grep -q '^CONFIG_MODULE_SIG_SHA256=y$' \"\${OUT}/.config\"; }; then
  echo '错误: 内核模块强制签名配置未生效。' >&2
  exit 1
fi

# 默认使用内核生成的一次性密钥。指定的外部 PEM 只读挂载，清理逻辑只处理构建目录。
SIGNING_KEY=\"\${ELISH_SIGNING_KEY:-\${OUT}/certs/signing_key.pem}\"
wipe_signing_key() {
  shred -u \"\${OUT}/certs/signing_key.pem\" 2>/dev/null || rm -f \"\${OUT}/certs/signing_key.pem\"
}
if [ -z \"\${ELISH_SIGNING_KEY:-}\" ]; then
  trap wipe_signing_key EXIT
  wipe_signing_key
fi
rm -f \"\${OUT}/certs/signing_key.x509\" \"\${OUT}/certs/x509_certificate_list\"

# 工作卷可能被多个 checkout 复用，固件文件的时间戳无法标识其实际内容。
BUILTIN_FIRMWARE=\$(sed -n 's/^CONFIG_EXTRA_FIRMWARE=\"\(.*\)\"$/\1/p' \"\${OUT}/.config\")
version=\$(od -An -j4 -N4 -tu4 /src/firmware/qcom/a650_sqe.fw)
if (( (version & 4095) < 149 )); then
  echo '错误: Adreno A650 SQE 固件低于 0x095，Vulkan 无法初始化。' >&2
  exit 1
fi
for firmware in \${BUILTIN_FIRMWARE}; do
  rm -f \"\${OUT}/drivers/base/firmware_loader/builtin/\${firmware}.gen.o\"
done

echo '==> 开始编译 Image / Image.gz / elish DTB / modules (jobs=${JOBS})...'
make -j${JOBS} O=\"\${OUT}\" ARCH=arm64 Image Image.gz modules
# 只给两块板追加符号表，保留 Kbuild 对复用总线的地址检查规则。
make -j${JOBS} O=\"\${OUT}\" ARCH=arm64 DTC_FLAGS_sm8250-xiaomi-elish-boe=-@ DTC_FLAGS_sm8250-xiaomi-elish-csot=-@ qcom/sm8250-xiaomi-elish-boe.dtb qcom/sm8250-xiaomi-elish-csot.dtb

# 旧版 0010 曾覆盖键盘 Makefile，只查 .config 无法发现驱动没有参与链接。
for driver in input/keyboard/gpio_keys input/keyboard/elish_pogo_kb_mon power/supply/elish_chargepump_mon power/supply/elish_idtp9418_mon; do
  if ! grep -Fxq \"kernel/drivers/\${driver}.ko\" \"\${OUT}/modules.builtin\"; then
    echo \"错误: 内核缺少 \${driver}，请核对 0010 补丁或用新的 VOLUME_NAME 重新构建。\" >&2
    exit 1
  fi
done

perl -0777 -e '
  my \$image = <>;
  for my \$name (@ARGV) {
    open(my \$file, \"<\", \"/src/firmware/\$name\") or die \$!;
    my \$data = <\$file>;
    die \"missing firmware: \$name\" if !length(\$data) || index(\$image, \$data) < 0;
  }
' \"\${OUT}/arch/arm64/boot/Image\" \${BUILTIN_FIRMWARE}

echo '==> 安装内核模块并打包...'
rm -rf \"\${MOD_STAGE}\"/*
make O=\"\${OUT}\" ARCH=arm64 INSTALL_MOD_PATH=\"\${MOD_STAGE}\" INSTALL_MOD_STRIP=1 modules_install

KREL=\$(make -s O=\"\${OUT}\" ARCH=arm64 kernelrelease)
echo \"KERNELRELEASE=\${KREL}\"

echo '==> 编译 ashmem 和双电量计模块...'
# 外部模块必须在 strip 完成后签名，使用本次 Image 对应的密钥。
build_external_module() {
  local dir=/work/\$1-build
  local module=\$dir/\$2.ko
  mkdir -p \"\$dir\"
  cp /src/\$1/Makefile /src/\$1/\$2.c \"\$dir/\"
  make -j${JOBS} -C \"\${SRC}\" O=\"\${OUT}\" ARCH=arm64 M=\"\$dir\" KCFLAGS=-Werror modules
  \${CROSS_COMPILE:-aarch64-linux-gnu-}strip --strip-debug \"\$module\" 2>/dev/null || llvm-strip --strip-debug \"\$module\"
  \"\${OUT}/scripts/sign-file\" sha256 \"\${SIGNING_KEY}\" \"\${OUT}/certs/signing_key.x509\" \"\$module\"
}
build_external_module ashmem_elish ashmem_linux
build_external_module dual_fuel_gauge elish_dual_fg
# 原厂 5.2 固件使用旧版注册协议。保持系统其余 SCM 客户端的内存配置不变。
bash /src/qtee/build.sh \"\${SRC}\" \"\${OUT}\" \"\${SIGNING_KEY}\" /work
if [ -z \"\${ELISH_SIGNING_KEY:-}\" ]; then
  wipe_signing_key
  trap - EXIT
fi

echo '==> 校验待交付模块的签名尾标...'
staged_modules=(
  \"\${MOD_STAGE}/lib/modules/\${KREL}/kernel/drivers/input/touchscreen/nt36523/nt36523_ts.ko\"
  \"\${MOD_STAGE}/lib/modules/\${KREL}/kernel/drivers/media/v4l2-core/v4l2-mem2mem.ko\"
  \"\${MOD_STAGE}/lib/modules/\${KREL}/kernel/drivers/media/common/videobuf2/videobuf2-dma-contig.ko\"
  \"\${MOD_STAGE}/lib/modules/\${KREL}/kernel/drivers/media/platform/qcom/venus/venus-core.ko\"
  \"\${MOD_STAGE}/lib/modules/\${KREL}/kernel/drivers/media/platform/qcom/venus/venus-dec.ko\"
  \"\${MOD_STAGE}/lib/modules/\${KREL}/kernel/drivers/media/platform/qcom/venus/venus-enc.ko\"
  /work/ashmem_elish-build/ashmem_linux.ko
  /work/dual_fuel_gauge-build/elish_dual_fg.ko
  /work/qcomtee.ko
)
for module in \"\${staged_modules[@]}\"; do
  if [ ! -f \"\${module}\" ] || ! tail -c 28 \"\${module}\" | cmp -s - <(printf '%s\n' '~Module signature appended~'); then
    echo \"错误: 模块缺失或没有签名尾标: \${module}\" >&2
    exit 1
  fi
done

cp \"\${OUT}/arch/arm64/boot/Image\" /host-dist/Image
cp \"\${OUT}/arch/arm64/boot/Image.gz\" /host-dist/Image.gz
# 保留已有 ABL 适配版 DTB，普通 DTB 重新构建后须通过 patch-elish-dtb-for-abl.py 生成适配版。
cp \"\${OUT}/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-boe.dtb\" /host-dist/dtbs/
cp \"\${OUT}/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-csot.dtb\" /host-dist/dtbs/
cp \"\${OUT}/.config\" /host-dist/config-6.18.32-elish
for module in \"\${staged_modules[@]}\"; do
  cp \"\${module}\" /host-dist/
done
cat \"\${OUT}/arch/arm64/boot/Image.gz\" \"\${OUT}/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-csot.dtb\" > /host-dist/Image.gz-dtb-csot
cat \"\${OUT}/arch/arm64/boot/Image.gz\" \"\${OUT}/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-boe.dtb\" > /host-dist/Image.gz-dtb-boe
tar -C \"\${MOD_STAGE}\" -czf /host-dist/modules-\${KREL}.tar.gz lib/modules
echo \"\${KREL}\" > /host-dist/kernelrelease.txt
echo '==> 内核编译完成!'
"
