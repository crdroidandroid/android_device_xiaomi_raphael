// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>
#include <mutex>
#include <vector>

#include <aidl/android/hardware/biometrics/fingerprint/BnFingerprint.h>

#include "goodix/Core.h"
#include "goodix/QcomHw.h"
#include "service/Watchers.h"

namespace raphael {

class Session;

class Fingerprint : public aidl::android::hardware::biometrics::fingerprint::BnFingerprint {
  public:
    Fingerprint();
    ~Fingerprint() override;

    bool ok() const { return mInitOk; }

    ndk::ScopedAStatus getSensorProps(
        std::vector<aidl::android::hardware::biometrics::fingerprint::SensorProps>* out) override;
    ndk::ScopedAStatus createSession(
        int32_t sensorId, int32_t userId,
        const std::shared_ptr<
            aidl::android::hardware::biometrics::fingerprint::ISessionCallback>& cb,
        std::shared_ptr<aidl::android::hardware::biometrics::fingerprint::ISession>* out) override;

  private:
    goodix::QcomHw mHw;
    goodix::Core mCore;
    std::unique_ptr<goodix::UiWatcher> mUiWatcher;
    bool mInitOk = false;
    std::mutex mLock;
    std::shared_ptr<Session> mSession;
};

}  // namespace raphael
