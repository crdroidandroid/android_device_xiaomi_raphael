#
# Copyright (C) 2021-2022 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#

# Inherit from sm8150-common
include device/xiaomi/sm8150-common/BoardConfigCommon.mk

DEVICE_PATH := device/xiaomi/raphael

# Assert
TARGET_OTA_ASSERT_DEVICE := raphael,raphaelin

# Audio
AUDIO_FEATURE_ENABLED_EXT_AMPLIFIER := true
AUDIO_FEATURE_ENABLED_A2DP_OFFLOAD := true
AUDIO_FEATURE_ENABLED_PCM_OFFLOAD := true
AUDIO_FEATURE_ENABLED_PCM_OFFLOAD_24 := true

# Display
TARGET_SCREEN_DENSITY := 440

# Kernel

# Partitions
# Room on product for NikGapps full (~2300 MiB); 2336 MiB leaves ~50 MiB
# free in the 6 GiB legacy super with the Adreno 797 vendor.
BOARD_PRODUCTIMAGE_PARTITION_RESERVED_SIZE := 2449473536
# No room left for Lineage's 90 MiB on system and system_ext
BOARD_SYSTEMIMAGE_PARTITION_RESERVED_SIZE :=
BOARD_SYSTEM_EXTIMAGE_PARTITION_RESERVED_SIZE :=

# Properties
TARGET_SYSTEM_PROP += $(DEVICE_PATH)/system.prop
TARGET_VENDOR_PROP += $(DEVICE_PATH)/vendor.prop

# Inherit from the proprietary version
include vendor/xiaomi/raphael/BoardConfigVendor.mk

# MIUI Camera board settings (sepolicy, props), if present
ifneq ($(wildcard device/xiaomi/miuicamera/BoardConfig.mk),)
include device/xiaomi/miuicamera/BoardConfig.mk
endif
