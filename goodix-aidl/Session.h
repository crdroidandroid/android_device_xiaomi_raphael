// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

#include <aidl/android/hardware/biometrics/common/ICancellationSignal.h>
#include <aidl/android/hardware/biometrics/common/OperationContext.h>
#include <aidl/android/hardware/biometrics/fingerprint/AcquiredInfo.h>
#include <aidl/android/hardware/biometrics/fingerprint/BnSession.h>
#include <aidl/android/hardware/biometrics/fingerprint/Error.h>
#include <aidl/android/hardware/biometrics/fingerprint/ISessionCallback.h>
#include <aidl/android/hardware/biometrics/fingerprint/PointerContext.h>
#include <aidl/android/hardware/keymaster/HardwareAuthToken.h>

#include "goodix/Core.h"

namespace raphael {

class Session : public aidl::android::hardware::biometrics::fingerprint::BnSession,
                public goodix::Listener {
  public:
    Session(goodix::Core& core, int32_t userId,
            std::shared_ptr<
                aidl::android::hardware::biometrics::fingerprint::ISessionCallback>
                cb);
    ~Session() override;

    ndk::ScopedAStatus generateChallenge() override;
    ndk::ScopedAStatus revokeChallenge(int64_t challenge) override;
    ndk::ScopedAStatus enroll(
        const aidl::android::hardware::keymaster::HardwareAuthToken& hat,
        std::shared_ptr<
            aidl::android::hardware::biometrics::common::ICancellationSignal>* out) override;
    ndk::ScopedAStatus authenticate(
        int64_t operationId,
        std::shared_ptr<
            aidl::android::hardware::biometrics::common::ICancellationSignal>* out) override;
    ndk::ScopedAStatus detectInteraction(
        std::shared_ptr<
            aidl::android::hardware::biometrics::common::ICancellationSignal>* out) override;
    ndk::ScopedAStatus enumerateEnrollments() override;
    ndk::ScopedAStatus removeEnrollments(const std::vector<int32_t>& enrollmentIds) override;
    ndk::ScopedAStatus getAuthenticatorId() override;
    ndk::ScopedAStatus invalidateAuthenticatorId() override;
    ndk::ScopedAStatus resetLockout(
        const aidl::android::hardware::keymaster::HardwareAuthToken& hat) override;
    ndk::ScopedAStatus close() override;
    ndk::ScopedAStatus onPointerDown(int32_t pointerId, int32_t x, int32_t y, float minor,
                                    float major) override;
    ndk::ScopedAStatus onPointerUp(int32_t pointerId) override;
    ndk::ScopedAStatus onUiReady() override;
    ndk::ScopedAStatus authenticateWithContext(
        int64_t operationId,
        const aidl::android::hardware::biometrics::common::OperationContext& context,
        std::shared_ptr<
            aidl::android::hardware::biometrics::common::ICancellationSignal>* out) override;
    ndk::ScopedAStatus enrollWithContext(
        const aidl::android::hardware::keymaster::HardwareAuthToken& hat,
        const aidl::android::hardware::biometrics::common::OperationContext& context,
        std::shared_ptr<
            aidl::android::hardware::biometrics::common::ICancellationSignal>* out) override;
    ndk::ScopedAStatus detectInteractionWithContext(
        const aidl::android::hardware::biometrics::common::OperationContext& context,
        std::shared_ptr<
            aidl::android::hardware::biometrics::common::ICancellationSignal>* out) override;
    ndk::ScopedAStatus onPointerDownWithContext(
        const aidl::android::hardware::biometrics::fingerprint::PointerContext& context) override;
    ndk::ScopedAStatus onPointerUpWithContext(
        const aidl::android::hardware::biometrics::fingerprint::PointerContext& context) override;
    ndk::ScopedAStatus onContextChanged(
        const aidl::android::hardware::biometrics::common::OperationContext& context) override;
    ndk::ScopedAStatus onPointerCancelWithContext(
        const aidl::android::hardware::biometrics::fingerprint::PointerContext& context) override;
    ndk::ScopedAStatus setIgnoreDisplayTouches(bool shouldIgnore) override;

    ndk::ScopedAStatus cancel();
    binder_status_t linkToDeath(AIBinder* binder);
    bool isClosed() const { return mClosed; }
    void onClientDeath();

    // goodix::Listener
    void onAcquired(int32_t info) override;
    void onEnrollProgress(uint32_t fid, uint32_t remaining) override;
    void onAuthenticated(uint32_t fid, const goodix::HwAuthToken& hat) override;
    void onAuthFailed() override;
    void onError(int32_t error) override;

  private:
    static aidl::android::hardware::biometrics::fingerprint::Error mapError(
        int32_t error, int32_t* vendorCode);
    static aidl::android::hardware::biometrics::fingerprint::AcquiredInfo mapAcquired(
        int32_t info, int32_t* vendorCode);

    goodix::Core& mCore;
    int32_t mUserId;
    std::shared_ptr<aidl::android::hardware::biometrics::fingerprint::ISessionCallback> mCb;
    void releaseDeathRecipient();

    std::atomic<AIBinder_DeathRecipient*> mDeathRecipient{nullptr};
    AIBinder* mLinkedBinder = nullptr;  // owned by mCb
    void* mLinkCookie = nullptr;
    std::atomic<bool> mClosed{false};
};

}  // namespace raphael
