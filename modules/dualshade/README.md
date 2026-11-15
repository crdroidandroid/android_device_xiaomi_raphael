# Dual shade module (raphael)

The ROM builds SystemUI with `scene_container` and `dual_shade` disabled
(configs/release/aconfig/cp2a/com.android.systemui): the scene container
makes the shade less smooth on this device and races the fingerprint unlock
when the screen turns off. The flags are read-write, so they can be turned on
at runtime. This module does that with `aflags` (local overrides, applied on
the next boot):

- install: enables both flags, then reboot
- Action button: clears the overrides and disables the module, then reboot
- remove: clears the overrides on the next boot

Without the module the same thing works from a root shell:

    aflags enable com.android.systemui.scene_container
    aflags enable com.android.systemui.dual_shade
    # back: aflags unset <flag> for both

Build the zip: `cd modules/dualshade && zip -r ../raphael-dualshade-v1.zip . -x README.md`
