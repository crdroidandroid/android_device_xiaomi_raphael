# Pure AIDL V4 Goodix fingerprint service

This directory contains the device-tree build of the OSS Goodix UDFPS stack.
It replaces the stock `hardware/xiaomi` AIDL wrapper and the proprietary
`fingerprint.goodix_fod.default.so`, `libgf_hal.so`, `libarm_proxy_skel.so`
and `libhvx_proxy_stub.so`.

## Build targets

- `android.hardware.biometrics.fingerprint-service.raphael` — AIDL V4 service.
  Installed as `/vendor/bin/hw/android.hardware.biometrics.fingerprint-service.raphael`
  with its own rc and VINTF fragment; the init service keeps the stock name
  `vendor.fingerprint-default`.
- `libhvx_proxy_stub` — OSS CDSP proxy (loaded by the service with `dlopen`).
- `libarm_proxy_skel` — OSS CDSP reverse callback module.

The service registers `android.hardware.biometrics.fingerprint.IFingerprint/default`
directly. It does not use `fingerprint_device_t`, `extCmd`, `libgf_hal.so` or
the legacy module.

## Device-tree integration

- `device/xiaomi/raphael/device.mk` adds the three packages.
- `device/xiaomi/raphael/device.mk` sets `TARGET_PROVIDES_FINGERPRINT_HAL`, so
  `device/xiaomi/sm8150-common/msmnile.mk` does not build the stock
  `android.hardware.biometrics.fingerprint-service.xiaomi` or `libudfpshandler`.
- `vendor/xiaomi/raphael/proprietary-files.txt` no longer extracts the four
  proprietary fingerprint libraries. Regenerate `raphael-vendor.mk` and
  `proprietary_vendor_xiaomi_raphael/Android.bp` with the usual
  `extract-files.py` flow after changing that file.
- The AIDL service links the vendor prebuilt `libcdsprpc` for the OSS proxy
  library and the V4 NDK AIDL libraries.
- The init rc adds `task_profiles ProcessCapacityHigh MaxPerformance`.

## Notes

- The service is 64-bit only.
- `libhvx_proxy_stub` and `libarm_proxy_skel` are built from source; the
  vendor `libcdsprpc.so` remains a closed prebuilt.
- The Goodix `gfraph` trusted application and `keymaster64` remain closed
  firmware, as before.
