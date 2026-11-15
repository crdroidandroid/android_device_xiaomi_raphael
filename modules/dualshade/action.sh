#!/system/bin/sh
# Action button: turn the dual shade off (clears the overrides) and disable
# the module, so it stays off after the reboot.
MODDIR=${0%/*}
for f in com.android.systemui.scene_container com.android.systemui.dual_shade; do
    aflags unset "$f" >/dev/null 2>&1 && echo "- Cleared $f"
done
touch "$MODDIR/disable"
echo "- Module disabled. Reboot to get the single shade back."
echo "- Re-enable the module in the manager and reboot to turn it on again."
