#!/system/bin/sh
# Runs early in the boot after removal, before aconfigd; clear the overrides
# once the system is up.
(
    until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep 2; done
    for f in com.android.systemui.scene_container com.android.systemui.dual_shade; do
        aflags unset "$f" >/dev/null 2>&1
    done
) &
