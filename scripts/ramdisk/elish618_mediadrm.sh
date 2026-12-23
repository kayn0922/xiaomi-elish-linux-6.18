#!/system/bin/sh
# OS4.0.6.0 的 UUID 快速查找会等待不存在的 AIDL Widevine。K81A 的
# V816 vendor 只有 HIDL 1.3，使用框架自带的 VINTF 枚举及 HIDL 回退。
# 只修正工厂发现，不改插件、授权、解密、设备标识或能力查询结果。
set -e

verify() {
    local sum
    sum=$(sha256sum "$1") && [ "${sum%% *}" = "$2" ]
}

prepare() {
    local source=/system/$1/libmediadrm.so copy=/dev/elish618_ov/$1-mediadrm.so
    verify "$source" "$2"
    cp "$source" "$copy"
    # 两种 ABI 均转入 makeDrmFactoriesAidlForUuid 的未命中路径，
    # 由 AServiceManager_forEachDeclaredInstance 决定要等待哪些实例。
    case "$1" in
        lib64) printf '\306\002\000\024' | dd of="$copy" bs=1 seek=$((0x55534)) conv=notrunc 2>/dev/null ;;
        lib)   printf '\000\277' | dd of="$copy" bs=1 seek=$((0x3cc5c)) conv=notrunc 2>/dev/null ;;
    esac
    verify "$copy" "$3"
    chmod 0644 "$copy"
    chcon u:object_r:system_lib_file:s0 "$copy"
}

[ "$(getprop ro.product.device)" = elish ]
[ "$(getprop ro.build.version.incremental)" = OS4.0.6.0.XPYCNXM ]
verify /vendor/etc/vintf/manifest/manifest_android.hardware.drm@1.3-service.widevine.xml \
    61cee1f6a061cf5348ca82f5326bd09cedda6bf2eea016c9ad3374f2cd03df7a
prepare lib64 5bb616aa8a8fdebbc39bf1d628ba60c86546517efdbb29bad89ab816305f661a \
    ebca8da78b30b1e1f4803e1300027b72db2ff48a24035cb0ad77fd42e575de2d
prepare lib b88f0e8a0a13e5f75d72e4fb0453796d28e5369b00d4ed2fd323867925f7affe \
    998f62779aaa62ff7d5f7198a452620802ba39cc578cc2bfefcb792443f72e60
mount -o bind /dev/elish618_ov/lib64-mediadrm.so /system/lib64/libmediadrm.so
if ! mount -o bind /dev/elish618_ov/lib-mediadrm.so /system/lib/libmediadrm.so; then
    umount /system/lib64/libmediadrm.so
    exit 1
fi
