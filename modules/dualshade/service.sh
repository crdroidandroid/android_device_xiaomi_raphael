#!/system/bin/sh
# Keep the overrides in place while the module is enabled (aflags keeps them
# across reboots, but a factory reset or "unset" elsewhere would drop them).
MODDIR=${0%/*}
FLAGS="com.android.systemui.scene_container com.android.systemui.dual_shade"
until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep 2; done
for f in $FLAGS; do
    val=$(aflags list 2>/dev/null | awk -v f="$f" '$1 == f { print $2 }')
    [ "$val" = enabled ] || aflags enable "$f" >/dev/null 2>&1
done
