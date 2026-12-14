#
# Copyright (C) 2021-2022 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#

# Video runs on Codec2 only and android.hardware.media.omx is not in the
# VINTF manifest, so the OMX service base_vendor.mk adds for shipping API
# <= 33 can't register and only idles. Set here, not in device.mk: the
# product config includes this file's body before any inherited makefile,
# and base_vendor.mk (via full_base_telephony.mk) reads it.
TARGET_SUPPORTS_OMX_SERVICE := false

# CAS: base_vendor.mk adds the 32-bit HIDL cas@1.2 service for shipping API
# <= 33, and it overrides the 64-bit AIDL CAS apex (com.android.hardware.cas)
# that base_vendor.mk installs for every device. Drop the HIDL one so the apex
# installs. Same placement reason as above.
TARGET_REQUIRES_HIDL_CAS_HAL := false

# Inherit from those products. Most specific first.
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit_only.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base_telephony.mk)

# DerpFest
DERPFEST_BUILD_TYPE := Official
TARGET_SUPPORTS_BLUR := true
TARGET_FACE_UNLOCK_SUPPORTED := true
TARGET_SUPPORTS_QUICK_TAP := true
TARGET_INCLUDE_ACCORD := false
TARGET_CALL_RECORDING_SUPPORTED := true
WITH_GMS := true

# DerpFest only uncrypts an OTA (block map in /cache) when this is set; without
# it recovery is handed the /data path, which Lineage recovery can't mount on an
# encrypted device, and the install aborts.
PRODUCT_SYSTEM_PROPERTIES += \
    persist.sys.recovery_update=true

# Inherit some common Lineage stuff.
$(call inherit-product, vendor/lineage/config/common_full_phone.mk)

# Inherit from raphael device
$(call inherit-product, device/xiaomi/raphael/device.mk)

PRODUCT_NAME := lineage_raphael
PRODUCT_DEVICE := raphael
PRODUCT_MANUFACTURER := Xiaomi
PRODUCT_BRAND := Xiaomi
PRODUCT_MODEL := Mi 9T Pro

PRODUCT_GMS_CLIENTID_BASE := android-xiaomi

PRODUCT_BUILD_PROP_OVERRIDES += \
    BuildDesc="raphael-user 11 RKQ1.200826.002 V12.5.2.0.RFKMIXM release-keys" \
    BuildFingerprint=Xiaomi/raphael/raphael:11/RKQ1.200826.002/V12.5.2.0.RFKMIXM:user/release-keys
