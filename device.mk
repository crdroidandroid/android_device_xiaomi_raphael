#
# Copyright (C) 2021-2022 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#

TARGET_HAS_FM := true
TARGET_HAS_UDFPS := true
TARGET_IS_LEGACY := true

# Fingerprint service comes from goodix-aidl/ in this tree.
TARGET_PROVIDES_FINGERPRINT_HAL := true

# Dolby Codec2 decoders and spatial audio (hardware/dolby, wired up in
# sm8150-common's msmnile.mk). Has to be set before msmnile.mk is inherited.
TARGET_USES_DOLBY := true

# Inherit from sm8150-common
$(call inherit-product, device/xiaomi/sm8150-common/msmnile.mk)

# AAPT
PRODUCT_AAPT_CONFIG := normal
PRODUCT_AAPT_PREF_CONFIG := xxhdpi


# Audio
PRODUCT_PACKAGES += \
    audio.primary.msmnile \
    audio_amplifier.msmnile \
    libadm

# Audio configs
PRODUCT_COPY_FILES += \
    $(call find-copy-subdir-files,*,$(LOCAL_PATH)/audio/,$(TARGET_COPY_OUT_VENDOR)/etc)

# Fingerprint: pure AIDL V4 Goodix service + OSS HVX/ARM proxy libraries.
# Installed under the stock service name/path so the existing VINTF manifest
# and vendor.fingerprint-default init service keep working.
PRODUCT_PACKAGES += \
    android.hardware.biometrics.fingerprint-service.raphael \
    libhvx_proxy_stub \
    libarm_proxy_skel

# Boot animation
TARGET_SCREEN_HEIGHT := 2340
TARGET_SCREEN_WIDTH := 1080

# Camera
PRODUCT_PACKAGES += \
    com.raphael.node.nightmerge \
    libarcsoft_bodyslim \
    libarcsoft_high_dynamic_range \
    libfaceoss \
    libfacepp_oss \
    libmpbase_shim \
    libpiex_shim \
    megviifacepp_0_5_2_model

# Camera motor
PRODUCT_PACKAGES += \
    vendor.xiaomi.hardware.motor@1.0-service.xml

PRODUCT_PACKAGES += \
    vendor.xiaomi.hardware.motor@1.0.vendor

# Control groups
PRODUCT_COPY_FILES += \
    system/core/libprocessgroup/profiles/cgroups_30.json:$(TARGET_COPY_OUT_VENDOR)/etc/cgroups.json

# Init
$(call soong_config_set,xiaomi_msmnile,variant_lib,//$(LOCAL_PATH):libvariant_xiaomi_raphael)

# Overlays
DEVICE_PACKAGE_OVERLAYS += $(LOCAL_PATH)/overlay

PRODUCT_PACKAGES += \
    ApertureOverlayDevice \
    FrameworkResOverlayDevice \
    LineageSDKOverlayDevice \
    LineageSystemUIOverlayDevice \
    SettingsOverlayDevice \
    SystemUIOverlayDevice

# QDCM
PRODUCT_COPY_FILES += \
    $(call find-copy-subdir-files,*,$(LOCAL_PATH)/qdcm/,$(TARGET_COPY_OUT_VENDOR)/etc)

# Thermal
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/thermal_info_config.json:$(TARGET_COPY_OUT_VENDOR)/etc/thermal_info_config.json

# Display device config
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/displayconfig/display_id_4630946693002713985.xml:$(TARGET_COPY_OUT_PRODUCT)/etc/displayconfig/display_id_4630946693002713985.xml \
    $(LOCAL_PATH)/displayconfig/display_id_4630946831325442945.xml:$(TARGET_COPY_OUT_PRODUCT)/etc/displayconfig/display_id_4630946831325442945.xml

# Shipping API level
PRODUCT_SHIPPING_API_LEVEL := 28

# Release config: SystemUI flag overrides for cp2a (scene_container and
# dual_shade off). Appended so it comes after vendor/lineage's map.
PRODUCT_RELEASE_CONFIG_MAPS += $(LOCAL_PATH)/configs/release/release_config_map.textproto

# Drop Maps, Photos and Gmail from the image (see RemovePackages/Android.mk)
PRODUCT_PACKAGES += \
    RemovePackages

# Soong namespaces
PRODUCT_SOONG_NAMESPACES += \
    $(LOCAL_PATH)

# Inherit from vendor blobs
$(call inherit-product, vendor/xiaomi/raphael/raphael-vendor.mk)

# MIUI Camera (device/xiaomi/miuicamera + vendor/xiaomi/miuicamera)
$(call inherit-product-if-exists, device/xiaomi/miuicamera/device.mk)

# Sensor based screen-off gestures (hardware/xiaomi/sensors/v1), loaded through
# vendor/etc/sensors/hals.conf next to sensors.ssc:
# - sensors.udfps: org.lineageos.sensor.udfps, screen-off fingerprint unlock
# - sensors.single_tap: org.lineageos.sensor.single_tap, doze tap pulse
# - sensors.double_tap: org.lineageos.sensor.double_tap, double tap to wake
# They read the touch driver's goodix_ts.0 *_pressed nodes and arm the IC
# gesture modes through *_enabled only while SystemUI listens (6.1 kernel);
# on msm-5.4 sensors.udfps falls back to /sys/touchpanel/fp_state and the tap
# sensors are not listed.
PRODUCT_PACKAGES += \
    sensors.udfps \
    sensors.single_tap \
    sensors.double_tap
