#!/usr/bin/env bash
# 在 build/ 下构建用户态服务和硬件接口。
set -euo pipefail

# 统一使用仓库相对路径，避免编译器把本机工作目录写入断言和日志。
cd "$(dirname "$0")/.."

resolve_ndk_dir() {
  if [ -n "${ANDROID_NDK_HOME:-}" ] && [ -d "${ANDROID_NDK_HOME}" ]; then
    echo "${ANDROID_NDK_HOME}"
    return 0
  fi
  local sdk_root
  for sdk_root in "${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" "${HOME}/Library/Android/sdk" "${HOME}/Android/Sdk"; do
    if [ -n "${sdk_root}" ] && [ -d "${sdk_root}/ndk" ]; then
      local latest
      latest="$(ls -1d "${sdk_root}/ndk/"* 2>/dev/null | sort -V | tail -n 1 || true)"
      if [ -n "${latest}" ] && [ -d "${latest}" ]; then
        echo "${latest}"
        return 0
      fi
    fi
  done
  echo "错误: 未找到 Android NDK，请导出 ANDROID_NDK_HOME（需 r27/r28+ 支持 API 35）" >&2
  exit 1
}

NDK_DIR="$(resolve_ndk_dir)"
PREBUILT_DIR="$(ls -d "${NDK_DIR}/toolchains/llvm/prebuilt/"* | head -n 1)"
BIN_DIR="${PREBUILT_DIR}/bin"

CLANG64="${BIN_DIR}/aarch64-linux-android35-clang"
CLANGXX64="${BIN_DIR}/aarch64-linux-android35-clang++"
CLANG32="${BIN_DIR}/armv7a-linux-androideabi35-clang"
AR="${BIN_DIR}/llvm-ar"

SYSROOT_LIBS=build/android-sysroot
GFX_OUT=build/graphics
AIDL_BUILD=build/aidl-objs

mkdir -p "${GFX_OUT}/lib64" "${GFX_OUT}/lib32" "${AIDL_BUILD}"

echo "==> AIDL 静态库"
if [ ! -f "${AIDL_BUILD}/libelish618_aidl.a" ] || [ "${FORCE_AIDL:-0}" = "1" ]; then
  AIDL_SRCS=()
  while IFS= read -r -d '' cpp_file; do
    AIDL_SRCS+=("${cpp_file}")
  done < <(find src/aidl/cpp -name "*.cpp" -print0)

  rm -f "${AIDL_BUILD}"/*.o "${AIDL_BUILD}/libelish618_aidl.a"
  idx=0
  for src in "${AIDL_SRCS[@]}"; do
    idx=$((idx + 1))
    "${CLANGXX64}" -std=c++20 -O2 -fPIC \
      -Isrc/aidl/include \
      -c "${src}" -o "${AIDL_BUILD}/aidl_${idx}.o"
  done
  "${AR}" rcs "${AIDL_BUILD}/libelish618_aidl.a" "${AIDL_BUILD}"/aidl_*.o
fi

echo "==> 图形映射、音频 HAL 和 GLES 兼容层"
# Mapper 与音频 HAL 同时供 32 位和 64 位进程使用。
for abi in lib64 lib32; do
  if [[ $abi == lib64 ]]; then
    cc="$CLANG64"
  else
    cc="$CLANG32"
  fi
  "$cc" -O2 -fPIC -shared -Wl,-soname,mapper.elish618.so \
    src/graphics/elish618_mapper.c \
    -llog -ldl -lc -o "${GFX_OUT}/$abi/mapper.elish618.so"
  "$cc" -O2 -fPIC -shared -Wall -Wextra -Werror \
    -Isrc/audio -Wl,-soname,audio.primary.kona.so \
    src/audio/*.c \
    -llog -lm -ldl -lc -o "${GFX_OUT}/$abi/audio.primary.kona.so"
done

python3 scripts/gen-gles-trampolines.py \
  src/graphics/gles2_exports.txt \
  build/gles_trampolines.S \
  build/gles_symtab.inc

for soname in libGLESv2.so libGLESv3.so; do
  "${CLANG64}" -O2 -fPIC -shared -Wall -Wextra -Werror \
    -I"build" \
    -Wl,-soname,"${soname}" \
    src/graphics/elish618_gles_shim.c \
    build/gles_trampolines.S \
    -llog -ldl -lc \
    -o "${GFX_OUT}/lib64/${soname}"
done

echo "==> 相机 HAL 和 JNI 兼容层"
"${CLANGXX64}" -std=c++20 -O2 -fPIC -shared -static-libstdc++ -Wall -Wextra -Werror \
  -I"src" \
  -Isrc/include \
  -Isrc/camera \
  -Wl,-soname,camera.qcom.so \
  src/camera/*.cpp \
  -L"${SYSROOT_LIBS}" \
  -lcamera_metadata -lcutils -llog -lm -ldl -lc \
  -o "${GFX_OUT}/lib64/camera.qcom.so"

"${CLANG64}" -O2 -fPIC -shared -Wall -Wextra -Werror \
  -Wl,-soname,libcameraopt_jni.so \
  src/camera/elish618_cameraopt_shim.c \
  -llog -ldl -lc \
  -o "${GFX_OUT}/lib64/libcameraopt_jni.so"

echo "==> 图形缓冲区分配服务"
"${CLANG64}" -O2 -fPIE -pie \
  src/graphics/elish618_allocator.c \
  -L"${SYSROOT_LIBS}" -Wl,--allow-shlib-undefined \
  -lbinder_ndk -llog -ldl -lc \
  -o "${GFX_OUT}/elish618_allocator"

echo "==> 主线温区只读上报服务"
"${CLANGXX64}" -std=c++20 -O2 -fPIE -pie -static-libstdc++ -Wl,-s \
  -Isrc/aidl/include src/thermal/elish618_thermal.cpp \
  -L"${SYSROOT_LIBS}" -Wl,--allow-shlib-undefined -lbinder_ndk -llog \
  -o "${GFX_OUT}/elish618_thermal"

echo "==> 息屏无线服务事件等待工具"
"${CLANG64}" -O2 -fPIE -pie -Wl,-s src/wifi/elish618_wait_wifi.c -o "${GFX_OUT}/elish618_wait_wifi"

echo "==> Composer3 显示服务"
"${CLANGXX64}" -std=c++20 -O2 -fPIE -pie -static-libstdc++ \
  -I"src" \
  -Isrc/composer3 \
  -Isrc/include \
  -Isrc/include/libdrm \
  -Isrc/aidl/include \
  src/composer3/*.cpp \
  "${AIDL_BUILD}/libelish618_aidl.a" \
  "${SYSROOT_LIBS}/libdrm.a" \
  -L"${SYSROOT_LIBS}" -Wl,--allow-shlib-undefined \
  -lbinder_ndk -llog -lm -ldl -lc \
  -o "${GFX_OUT}/elish618_composer3"

echo "==> 软件 Gatekeeper 和 GPU 内存统计"
"${CLANGXX64}" -std=c++20 -O2 -fPIE -pie -static-libstdc++ \
  -Isrc/gatekeeper \
  -Isrc/aidl/include \
  src/gatekeeper/*.cpp \
  "${AIDL_BUILD}/libelish618_aidl.a" \
  -L"${SYSROOT_LIBS}" -Wl,--allow-shlib-undefined \
  -lbinder_ndk -llog -lm -ldl -lc \
  -o "${GFX_OUT}/elish618_gatekeeper"

python3 scripts/patch-libhwui-blur.py \
  --emit-header-only build/hwui_blur_patch.inc

"${CLANG64}" -O2 -fPIE -pie \
  -I"build" \
  -Isrc/gpumem_bpf \
  src/gpumem_bpf/*.c \
  -ldl -lc \
  -o "${GFX_OUT}/elish618_gpumem_bpf"

echo "==> 蓝牙服务和传感器 FastRPC"
"${CLANG64}" -O2 -fPIE -pie \
  src/bluetooth/elish618_bluetooth.c \
  -L"${SYSROOT_LIBS}" -Wl,--allow-shlib-undefined \
  -lbinder_ndk -llog -ldl -lc \
  -o "${GFX_OUT}/elish618_bluetooth"

"${CLANG64}" -O2 -fPIE -pie \
  -Isrc/hexagonrpc/include \
  -Isrc/hexagonrpc/hexagonrpcd \
  src/hexagonrpc/libhexagonrpc/*.c \
  src/hexagonrpc/libhexagonrpc/interface/*.c \
  src/hexagonrpc/hexagonrpcd/apps_mem.c \
  src/hexagonrpc/hexagonrpcd/apps_std.c \
  src/hexagonrpc/hexagonrpcd/hexagonfs.c \
  src/hexagonrpc/hexagonrpcd/hexagonfs_mapped.c \
  src/hexagonrpc/hexagonrpcd/hexagonfs_plat_subtype_name.c \
  src/hexagonrpc/hexagonrpcd/hexagonfs_virt_dir.c \
  src/hexagonrpc/hexagonrpcd/iobuffer.c \
  src/hexagonrpc/hexagonrpcd/listener.c \
  src/hexagonrpc/hexagonrpcd/localctl.c \
  src/hexagonrpc/hexagonrpcd/rpcd.c \
  src/hexagonrpc/hexagonrpcd/rpcd_builder.c \
  src/hexagonrpc/hexagonrpcd/interface/*.c \
  -lc \
  -o "${GFX_OUT}/elish618_hexagonrpcd"

echo "==> 软件 KeyMint 和 Turnip 校验"
if [ -f "${GFX_OUT}/vulkan.adreno.so" ]; then
  python3 scripts/patch-turnip-linear-sysmem.py --target "${GFX_OUT}/vulkan.adreno.so"
fi
"${CLANG64}" -O2 -fPIE -nostartfiles \
  src/keymint/elish618_keymint.c \
  "${SYSROOT_LIBS}/android.hardware.security.keymint-V5-ndk.so" \
  "${SYSROOT_LIBS}/android.hardware.security.rkp-V3-ndk.so" \
  "${SYSROOT_LIBS}/android.hardware.security.sharedsecret-V1-ndk.so" \
  "${SYSROOT_LIBS}/android.hardware.security.secureclock-V1-ndk.so" \
  -L"${SYSROOT_LIBS}" -Wl,--export-dynamic -Wl,--allow-shlib-undefined -Wl,-e,_start \
  -lkeymint_fake_latest -lbinder_ndk -lc++ -lc -ldl \
  -o build/elish618_keymint

echo "==> 触控设置和软件人脸"
resolve_sdk_root() {
  local cand
  for cand in "${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" "$(cd "${NDK_DIR}/../.." 2>/dev/null && pwd)" "${HOME}/Library/Android/sdk" "${HOME}/Android/Sdk"; do
    if [ -n "${cand}" ] && [ -d "${cand}/platforms" ] && [ -d "${cand}/build-tools" ]; then
      echo "${cand}"
      return 0
    fi
  done
  echo "错误: 未找到 Android SDK (platforms / build-tools)" >&2
  exit 1
}

resolve_javac() {
  if command -v javac >/dev/null 2>&1 && javac -version >/dev/null 2>&1; then
    command -v javac
    return 0
  fi
  local jcand
  for jcand in "${JAVA_HOME:-}/bin/javac" "${HOME}/Library/Java/JavaVirtualMachines/"*/Contents/Home/bin/javac "/Library/Java/JavaVirtualMachines/"*/Contents/Home/bin/javac; do
    if [ -x "${jcand}" ]; then
      echo "${jcand}"
      return 0
    fi
  done
  echo "错误: 未找到可用的 JDK javac" >&2
  exit 1
}

SDK_ROOT="$(resolve_sdk_root)"
JAVAC_BIN="$(resolve_javac)"
JAVA_HOME_DIR="$(cd "$(dirname "${JAVAC_BIN}")/.." && pwd)"
export JAVA_HOME="${JAVA_HOME_DIR}"

ANDROID_JAR="$(ls -1 "${SDK_ROOT}/platforms/"android-*/android.jar 2>/dev/null | sort -V | tail -n 1)"
D8_BIN="$(ls -1 "${SDK_ROOT}/build-tools/"*/d8 2>/dev/null | sort -V | tail -n 1)"
TOUCH_CLASSES_DIR=build/touch-classes

rm -rf "${TOUCH_CLASSES_DIR}" "${GFX_OUT}/elish618_touch_settings.jar"
mkdir -p "${TOUCH_CLASSES_DIR}"
"${JAVAC_BIN}" --release 17 -encoding UTF-8 \
  -classpath "${ANDROID_JAR}" \
  -d "${TOUCH_CLASSES_DIR}" \
  src/touch/ElishTouchSettings.java

CLASS_FILES=()
while IFS= read -r -d '' cf; do
  CLASS_FILES+=("${cf}")
done < <(find "${TOUCH_CLASSES_DIR}" -name "*.class" -print0)

"${D8_BIN}" --min-api 35 --lib "${ANDROID_JAR}" \
  --output "${GFX_OUT}/elish618_touch_settings.jar" \
  "${CLASS_FILES[@]}"

bash scripts/build-face.sh

chmod +x "${GFX_OUT}/elish618_allocator" \
         "${GFX_OUT}/elish618_composer3" \
         "${GFX_OUT}/elish618_gatekeeper" \
         "${GFX_OUT}/elish618_gpumem_bpf" \
         "${GFX_OUT}/elish618_bluetooth" \
         "${GFX_OUT}/elish618_hexagonrpcd" \
         build/elish618_keymint

echo "==> 用户态组件编译完成"
