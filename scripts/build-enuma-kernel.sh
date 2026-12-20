#!/usr/bin/env bash
# Build an experimental Linux 6.18.32 kernel and DTB for Xiaomi Pad 5 Pro 5G (enuma).
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
KERNEL_VER=6.18.32
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
WORK="${RUNNER_TEMP:-${TMPDIR:-/tmp}}/enuma-kernel-${KERNEL_VER}"
OUT="${WORK}/out"
SRC="${WORK}/linux-${KERNEL_VER}"
CONFIG_FRAGMENT="${ROOT_DIR}/config/enuma-6.18.32-android.fragment"

mkdir -p "${WORK}" "${ROOT_DIR}/dist"
if [ ! -s "${WORK}/linux-${KERNEL_VER}.tar.xz" ]; then
  curl -fL "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-${KERNEL_VER}.tar.xz" -o "${WORK}/linux-${KERNEL_VER}.tar.xz"
fi
if [ ! -d "${SRC}/.git" ] && [ ! -f "${SRC}/Makefile" ]; then
  mkdir -p "${SRC}"
  tar -xf "${WORK}/linux-${KERNEL_VER}.tar.xz" --strip-components=1 -C "${SRC}"
fi

# Install mainline enuma DTS directly; its base support is already upstream in Linux 6.18.
cd "${SRC}"
install -D "${ROOT_DIR}/src/kernel/arch/arm64/boot/dts/qcom/sm8250-xiaomi-enuma.dts" \
  "${SRC}/arch/arm64/boot/dts/qcom/sm8250-xiaomi-enuma.dts"

# Mirror pstore console into the pmsg zone so 6.18 printk output survives a
# reboot back to the 4.19 stock kernel (which clobbers the console zone but
# not the pmsg zone). Scoped to CONFIG_PSTORE_CONSOLE+PMSG and guarded by
# cxt->mprz; no effect when no pmsg zone exists.
python3 "${ROOT_DIR}/scripts/patch-ram-console-mirror.py" \
  --src "${SRC}/fs/pstore/ram.c"

# This source overlay includes elish-specific drivers and DTS fragments; never
# merge it into an enuma kernel until the hardware-specific pieces are audited.
# Build enuma using the in-tree 6.18 drivers and the enuma board DTS only.

make O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" defconfig
"${SRC}/scripts/kconfig/merge_config.sh" -m -O "${OUT}" "${OUT}/.config" "${CONFIG_FRAGMENT}"
"${SRC}/scripts/config" --file "${OUT}/.config" --set-str MODULE_SIG_KEY "certs/signing_key.pem"
make -C "${SRC}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" olddefconfig

# Enuma kernel artifacts only. No original-device firmware, boot image or signing key is used.
make -C "${SRC}" -j"${JOBS}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" Image Image.gz modules
make -C "${SRC}" -j"${JOBS}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" qcom/sm8250-xiaomi-enuma.dtb

KREL="$(make -s -C "${SRC}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" kernelrelease)"
mkdir -p "${ROOT_DIR}/dist/enuma"
cp "${OUT}/arch/arm64/boot/Image" "${ROOT_DIR}/dist/enuma/Image"
cp "${OUT}/arch/arm64/boot/Image.gz" "${ROOT_DIR}/dist/enuma/Image.gz"
cp "${OUT}/arch/arm64/boot/dts/qcom/sm8250-xiaomi-enuma.dtb" "${ROOT_DIR}/dist/enuma/sm8250-xiaomi-enuma.dtb"
cp "${OUT}/.config" "${ROOT_DIR}/dist/enuma/config-${KREL}"
printf '%s\n' "${KREL}" > "${ROOT_DIR}/dist/enuma/kernelrelease.txt"

# Adapt the freshly built DTB for the Xiaomi V816 Qualcomm ABL. Upstream DTBs
# use node names/paths the stock ABL cannot fix up and omit firmware-reserved
# regions; without this the kernel can hang before console/USB comes up.
# Emit as a SEPARATE artifact so the raw upstream DTB stays available for diff.
ABL_DTB="${ROOT_DIR}/dist/enuma/sm8250-xiaomi-enuma-abl.dtb"
python3 "${ROOT_DIR}/scripts/patch-elish-dtb-for-abl.py" \
  --in  "${ROOT_DIR}/dist/enuma/sm8250-xiaomi-enuma.dtb" \
  --out "${ABL_DTB}" \
  --enuma

# Fail the build if the ABL DTB is missing or not a valid DTB. The patch script
# itself raises on every required handoff node (memory/chosen/firmware/soc/usb/
# ramoops), so re-checking label-prefixed names here is brittle across dtc
# versions. Only assert the nodes the script newly inserts, by stable name.
test -s "${ABL_DTB}" || { echo "ABL DTB missing" >&2; exit 1; }
ABL_DTS="$(dtc -I dtb -O dts "${ABL_DTB}" 2>/dev/null)" || { echo "ABL DTB invalid" >&2; exit 1; }
for token in "mem-offline" "res_xbl_uefi_log_region@" "dfps_data_region@" \
             "disp_rdump_region@" "ramoops@b0000000"; do
  grep -qF "${token}" <<<"${ABL_DTS}" || { echo "ABL DTB check failed: missing ${token}" >&2; exit 1; }
done
echo "ABL-adapted DTB verified: ${ABL_DTB}"

mkdir -p "${WORK}/modules"
make -C "${SRC}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" INSTALL_MOD_PATH="${WORK}/modules" INSTALL_MOD_STRIP=1 modules_install
tar -C "${WORK}/modules" -czf "${ROOT_DIR}/dist/enuma/modules-${KREL}.tar.gz" lib/modules
sha256sum "${ROOT_DIR}/dist/enuma/"* > "${ROOT_DIR}/dist/enuma/SHA256SUMS.txt"
echo "Built ${KREL}; artifacts: dist/enuma/"
