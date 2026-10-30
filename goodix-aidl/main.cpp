/*
 * Pure AIDL V4 fingerprint service for raphael.
 *
 * Unlike the legacy-module shim, this binary registers
 * android.hardware.biometrics.fingerprint.IFingerprint/default directly and
 * talks to the Goodix Core without fingerprint_device_t.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <android/binder_status.h>

#include <memory>
#include <string>

#include "Fingerprint.h"

int main() {
    // One binder thread: pointer, cancel and session calls stay serialized.
    // Capture runs on Core's worker, so it does not block this thread.
    ABinderProcess_setThreadPoolMaxThreadCount(0);

    auto fingerprint = ndk::SharedRefBase::make<raphael::Fingerprint>();
    // Exit so init restarts us instead of serving a dead sensor until reboot.
    if (!fingerprint->ok()) return 1;
    const std::string instance =
        std::string(aidl::android::hardware::biometrics::fingerprint::IFingerprint::descriptor) +
        "/default";
    binder_status_t status =
        AServiceManager_addService(fingerprint->asBinder().get(), instance.c_str());
    if (status != STATUS_OK) return 1;

    ABinderProcess_joinThreadPool();
    return 0;
}
