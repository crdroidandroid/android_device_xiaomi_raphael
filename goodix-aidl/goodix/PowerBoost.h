// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <aidl/google/hardware/power/extension/pixel/IPowerExt.h>
#include <android/binder_manager.h>

#include <memory>
#include <mutex>

namespace goodix {

// Fires the "FP_BOOST" hint (powerhint.json: cpu_dma_latency, little/big min
// freq and LLCC floor for 500 ms) at the Power HAL extension, which the Lineage
// libperfmgr service attaches to IPower/default.
//
// Called on pointer-down, before the panel FOD layer is lit, so the boost covers
// the HBM wait and the start of the capture. IPowerExt::setBoost is oneway and
// checkService never waits for the HAL, so this does not block the binder thread.
// The extension proxy is cached; after a Power HAL restart the first call fails,
// so it reconnects and retries once.
inline void boostForFingerprint() {
    using aidl::google::hardware::power::extension::pixel::IPowerExt;
    static std::mutex lock;
    static std::shared_ptr<IPowerExt> ext;
    std::lock_guard<std::mutex> l(lock);
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!ext) {
            ndk::SpAIBinder power(
                AServiceManager_checkService("android.hardware.power.IPower/default"));
            AIBinder* extBinder = nullptr;
            if (power.get() && AIBinder_getExtension(power.get(), &extBinder) == STATUS_OK) {
                ext = IPowerExt::fromBinder(ndk::SpAIBinder(extBinder));
            }
        }
        // duration 0: the Duration in powerhint.json decides
        if (ext && ext->setBoost("FP_BOOST", 0).isOk()) return;
        ext.reset();
    }
}

}  // namespace goodix
