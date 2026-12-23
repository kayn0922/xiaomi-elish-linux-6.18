#!/usr/bin/env bash
# 临时引导使用独立目录，避免把尚未验证的人脸适配写入指纹版和 dist。
set -euo pipefail
cd "$(dirname "$0")/.."
: "${ELISH_MODULE_SIGNING_KEY:?请指定当前内核的仓库外模块签名密钥}"
ndk=${ANDROID_NDK_HOME:-$HOME/Library/Android/sdk/ndk/28.2.13676358}
toolchain="$ndk/toolchains/llvm/prebuilt/darwin-x86_64/bin"
if [[ ${ELISH_MIFACE:-0} == 1 ]]; then
    result=build/miface
    mkdir -p "$result"
else
    result=${ELISH_QTEE_DIR:-build/qtee}
    mkdir -p "$result"
    "$toolchain/aarch64-linux-android30-clang" -Wall -Wextra -Werror -O2 -fPIC -shared \
        -Wl,-soname,libion.so src/qtee/qseecom/ion_dma_heap.c -o "$result/libion.so"
fi
docker run --rm -v "${VOLUME_NAME:-elish-6.18.32}:/work:ro" \
    -v "$PWD/src/qtee:/adapter:ro" -v "$PWD/$result:/result" \
    -e ELISH_MIFACE="${ELISH_MIFACE:-0}" \
    -v "$ELISH_MODULE_SIGNING_KEY:/run/module.pem:ro" \
    "${IMAGE_NAME:-elish-kernel-builder:arm64}" bash -ec '
    ln -sf /bin/false /usr/bin/python3
    out=/work/out-6.18.32
    cmp "$out/certs/signing_key.x509" <(openssl x509 -in /run/module.pem -outform der)
    drivers=(qseecom)
    cp -R /adapter/qseecom /tmp/
    if [[ $ELISH_MIFACE != 1 ]]; then
        drivers+=(fpc)
        cp -R /adapter/fpc /tmp/
        # 插件的局部标签由 __local_fixups__ 解析，无需在运行中的主树导出符号。
        dtc -I dts -O dtb -o /tmp/fpc/elish-fpc.dtbo /tmp/fpc/elish-fpc.dtso
    fi
    for dir in "${drivers[@]}"; do
        make -C /work/linux-6.18.32 -j4 O="$out" ARCH=arm64 M=/tmp/$dir KCFLAGS=-Werror modules
        module=/tmp/$dir/elish_$dir.ko
        strip --strip-debug "$module"
        "$out/scripts/sign-file" sha256 /run/module.pem "$out/certs/signing_key.x509" "$module"
        cp "$module" /result/
    done
'
