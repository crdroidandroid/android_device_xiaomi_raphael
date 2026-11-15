# Installed from the KernelSU / Magisk manager while Android is running, so
# aconfigd is up and aflags can set the overrides right away.
FLAGS="com.android.systemui.scene_container com.android.systemui.dual_shade"

for f in $FLAGS; do
    # aflags list: <package>.<flag> <value> <staged|-> <provenance> <permission> <container>
    perm=$(aflags list 2>/dev/null | awk -v f="$f" '$1 == f { print $5 }')
    if [ "$perm" != "read-write" ]; then
        ui_print "! $f is not a read-write flag on this build."
        abort "! This ROM build can't override it; update to a build with read-write flags."
    fi
done

for f in $FLAGS; do
    aflags enable "$f" >/dev/null 2>&1
    # aflags exits 0 even when no aconfigd socket took the override, so check
    # that it is staged (or already active) before claiming success.
    # Active: "<flag> enabled - local ..."; staged: "<flag> disabled (->enabled) ...".
    st=$(aflags list 2>/dev/null | awk -v f="$f" '$1 == f { print $2 " " $3 }')
    if [ "${st%% *}" = enabled ] || [ "${st#* }" = "(->enabled)" ]; then
        ui_print "- Enabled $f (from next boot)"
    else
        ui_print "! $f did not get staged: the ROM's aconfigd socket is not running."
        abort "! Update to a ROM build with RELEASE_ENABLE_SYSTEM_ACONFIGD_SOCKET."
    fi
done
ui_print "- Reboot to get the dual shade."
ui_print "- Remove the module (or tap Action) and reboot to go back."
