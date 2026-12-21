#!/usr/bin/env bash
# Cloud build of the original Lw5959 elish Linux 6.18.32 kernel + DTBs.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
KERNEL_VER="6.18.32"
JOBS="${JOBS:-4}"
CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
WORK="${RUNNER_TEMP:-${TMPDIR:-/tmp}}/elish-kernel-${KERNEL_VER}"
SRC="${WORK}/linux-${KERNEL_VER}"
OUT="${WORK}/out"
DIST="${ROOT_DIR}/dist/elish"

mkdir -p "${WORK}" "${DIST}"
if [ ! -s "${WORK}/linux-${KERNEL_VER}.tar.xz" ]; then
  curl -fL "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-${KERNEL_VER}.tar.xz" \
    -o "${WORK}/linux-${KERNEL_VER}.tar.xz"
fi
if [ ! -f "${SRC}/Makefile" ]; then
  mkdir -p "${SRC}"
  tar -xf "${WORK}/linux-${KERNEL_VER}.tar.xz" --strip-components=1 -C "${SRC}"
fi

cd "${SRC}"

# Match upstream scripts/build-kernel.sh patch selection.
for pf in "${ROOT_DIR}"/patches/0001-*.patch \
          "${ROOT_DIR}"/patches/000[4-9]-*.patch \
          "${ROOT_DIR}"/patches/001[01689]-*.patch \
          "${ROOT_DIR}"/patches/002[0-6]-*.patch; do
  [ -f "${pf}" ] || continue
  stamp=".applied_$(basename "${pf}")"
  if [ -f "${stamp}" ] || patch -p1 -R --force --dry-run -s < "${pf}" >/dev/null 2>&1; then
    touch "${stamp}"
    echo "[applied] $(basename "${pf}")"
  else
    echo "[applying] $(basename "${pf}")"
    patch -p1 < "${pf}"
    touch "${stamp}"
  fi
done

# Full elish source overlay: drivers, configs and board DTS.
cp -a "${ROOT_DIR}/src/kernel/." ./

# Mirror pstore console records into pmsg so failures survive a reboot to 4.19.
python3 "${ROOT_DIR}/scripts/patch-ram-console-mirror.py" \
  --src "${SRC}/fs/pstore/ram.c"

make O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" defconfig
"${SRC}/scripts/kconfig/merge_config.sh" -m -O "${OUT}" "${OUT}/.config" \
  "${ROOT_DIR}/config/elish-6.18.32-android.fragment"
# Proprietary firmware is not redistributable in CI; keep the kernel buildable.
"${SRC}/scripts/config" --file "${OUT}/.config" --set-str EXTRA_FIRMWARE ""
"${SRC}/scripts/config" --file "${OUT}/.config" --set-str MODULE_SIG_KEY "certs/signing_key.pem"
make -C "${SRC}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" olddefconfig

make -C "${SRC}" -j"${JOBS}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" Image Image.gz
make -C "${SRC}" -j"${JOBS}" O="${OUT}" ARCH=arm64 CROSS_COMPILE="${CROSS_COMPILE}" \
  DTC_FLAGS_sm8250-xiaomi-elish-boe=-@ DTC_FLAGS_sm8250-xiaomi-elish-csot=-@ \
  qcom/sm8250-xiaomi-elish-boe.dtb qcom/sm8250-xiaomi-elish-csot.dtb

cp "${OUT}/arch/arm64/boot/Image" "${DIST}/Image"
cp "${OUT}/arch/arm64/boot/Image.gz" "${DIST}/Image.gz"
cp "${OUT}/.config" "${DIST}/config-6.18.32-elish-cloud"

for panel in csot boe; do
  raw="${OUT}/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-${panel}.dtb"
  abl="${DIST}/sm8250-xiaomi-elish-${panel}-abl.dtb"
  cp "${raw}" "${DIST}/sm8250-xiaomi-elish-${panel}.dtb"
  python3 "${ROOT_DIR}/scripts/patch-elish-dtb-for-abl.py" --in "${raw}" --out "${abl}"
  dtc -I dtb -O dts "${abl}" -o /dev/null
done

python3 "${ROOT_DIR}/scripts/build-dtbo.py" --out "${DIST}/dtbo-6.18.32-elish.img"

cat "${DIST}/Image.gz" "${DIST}/sm8250-xiaomi-elish-csot-abl.dtb" \
  > "${DIST}/Image.gz-dtb-csot-abl"
cat "${DIST}/Image.gz" "${DIST}/sm8250-xiaomi-elish-boe-abl.dtb" \
  > "${DIST}/Image.gz-dtb-boe-abl"

sha256sum "${DIST}"/* > "${DIST}/SHA256SUMS.txt"
echo "Built elish 6.18.32 artifacts in ${DIST}"
