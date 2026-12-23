#!/system/bin/sh
# MSLg 经 /tablet 保存时会把原件改名为备份，新的同名文件可能没有 MediaStore 记录。
# 仅监听主用户两个公共目录的写关闭和移入，不递归、不轮询，也不解析文件内容。
root=/storage/emulated/0
if [ "$#" = 0 ]; then
    for dir in "$root/Download" "$root/Documents"; do
        [ ! -d "$dir" ] || set -- "$@" "$dir:wm"
    done
    [ "$#" -gt 0 ] || exit 0
    exec /system/bin/inotifyd "$0" "$@"
fi

# inotifyd 分开传递目录与文件名，含空格或特殊字符的名字不能拼接为 shell 命令。
case "$3" in
    .*|'~'*|*/*) exit 0 ;;
    *.[dD][wW][gG]|*.[dD][xX][fF]) ;;
    *.[dD][oO][cC]|*.[dD][oO][cC][xX]) ;;
    *.[xX][lL][sS]|*.[xX][lL][sS][xX]) ;;
    *.[pP][pP][tT]|*.[pP][pP][tT][xX]) ;;
    *) exit 0 ;;
esac
[ -f "$2/$3" ] && [ ! -L "$2/$3" ] || exit 0
# init 已按 MSLg 生命周期启停此服务。普通 shell 组不能遍历其他 UID 的进程。
[ "$(getprop init.svc.mslgrootfs)" = running ] || exit 0
exec /system/bin/content call --uri content://media --method scan_file --arg "$2/$3" >/dev/null 2>&1
