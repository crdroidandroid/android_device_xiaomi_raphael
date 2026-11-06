// SPDX-License-Identifier: Apache-2.0
#include "Session.h"

#include <android/binder_ibinder.h>
#include <endian.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <aidl/android/hardware/biometrics/common/BnCancellationSignal.h>

#include "goodix/Log.h"
#include "goodix/PowerBoost.h"

using aidl::android::hardware::biometrics::common::ICancellationSignal;
using aidl::android::hardware::biometrics::common::OperationContext;
using aidl::android::hardware::biometrics::fingerprint::AcquiredInfo;
using aidl::android::hardware::biometrics::fingerprint::Error;
using aidl::android::hardware::biometrics::fingerprint::PointerContext;
using aidl::android::hardware::keymaster::HardwareAuthToken;
using aidl::android::hardware::keymaster::HardwareAuthenticatorType;

namespace raphael {
namespace {

class CancellationSignal
    : public aidl::android::hardware::biometrics::common::BnCancellationSignal {
  public:
    explicit CancellationSignal(std::weak_ptr<Session> session) : mSession(std::move(session)) {}

    ndk::ScopedAStatus cancel() override {
        auto session = mSession.lock();
        return session ? session->cancel() : ndk::ScopedAStatus::ok();
    }

  private:
    std::weak_ptr<Session> mSession;
};

goodix::HwAuthToken toHwAuthToken(const HardwareAuthToken& in) {
    goodix::HwAuthToken out = {};
    out.version = 0;
    out.challenge = in.challenge;
    out.user_id = in.userId;
    out.authenticator_id = in.authenticatorId;
    out.authenticator_type =
        htobe32(static_cast<uint32_t>(in.authenticatorType));
    out.timestamp = htobe64(in.timestamp.milliSeconds);
    memcpy(out.hmac, in.mac.data(), std::min<size_t>(in.mac.size(), sizeof(out.hmac)));
    return out;
}

HardwareAuthToken toAidlAuthToken(const goodix::HwAuthToken& in) {
    HardwareAuthToken out = {};
    out.challenge = in.challenge;
    out.userId = in.user_id;
    out.authenticatorId = in.authenticator_id;
    out.authenticatorType =
        static_cast<HardwareAuthenticatorType>(be32toh(in.authenticator_type));
    out.timestamp.milliSeconds = be64toh(in.timestamp);
    out.mac.assign(in.hmac, in.hmac + sizeof(in.hmac));
    return out;
}

// The cookie is a heap weak_ptr, freed by the unlinked callback, so a death
// notification racing with Session destruction cannot touch freed memory.
using SessionRef = std::weak_ptr<Session>;

void clientDied(void* cookie) {
    if (auto session = static_cast<SessionRef*>(cookie)->lock()) session->onClientDeath();
}

void clientUnlinked(void* cookie) {
    delete static_cast<SessionRef*>(cookie);
}

}  // namespace

Session::Session(goodix::Core& core, int32_t userId,
                 std::shared_ptr<
                     aidl::android::hardware::biometrics::fingerprint::ISessionCallback>
                     cb)
    : mCore(core), mUserId(userId), mCb(std::move(cb)) {
    mDeathRecipient = AIBinder_DeathRecipient_new(clientDied);
    if (mDeathRecipient) AIBinder_DeathRecipient_setOnUnlinked(mDeathRecipient, clientUnlinked);
    GFLOG(INFO, "AIDL session created user=%d", userId);
    mCore.setActiveGroup(userId, "/data/vendor_de/" + std::to_string(userId) + "/fpdata/");
}

Session::~Session() {
    releaseDeathRecipient();
    if (mCore.detachListener(this)) mCore.setSessionActive(false);
}

void Session::releaseDeathRecipient() {
    AIBinder_DeathRecipient* recipient = mDeathRecipient.exchange(nullptr);
    if (!recipient) return;
    if (mLinkedBinder) AIBinder_unlinkToDeath(mLinkedBinder, recipient, mLinkCookie);
    AIBinder_DeathRecipient_delete(recipient);
}

ndk::ScopedAStatus Session::generateChallenge() {
    uint64_t challenge = mCore.preEnroll();
    mCb->onChallengeGenerated(static_cast<int64_t>(challenge));
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::revokeChallenge(int64_t challenge) {
    mCore.postEnroll();
    mCb->onChallengeRevoked(challenge);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::enroll(const HardwareAuthToken& hat,
                                   std::shared_ptr<ICancellationSignal>* out) {
    int32_t vendorCode = 0;
    int rc = mCore.enroll(toHwAuthToken(hat), mUserId, 60);
    if (rc != 0) {
        mCb->onError(mapError(rc, &vendorCode), vendorCode);
    } else {
        mCore.setSessionActive(true);
    }
    *out = ndk::SharedRefBase::make<CancellationSignal>(ref<Session>());
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::authenticate(int64_t operationId,
                                         std::shared_ptr<ICancellationSignal>* out) {
    int32_t vendorCode = 0;
    int rc = mCore.authenticate(operationId, mUserId);
    if (rc != 0) {
        mCb->onError(mapError(rc, &vendorCode), vendorCode);
    } else {
        // Keyguard keeps authentication armed for as long as the phone is
        // locked, screen off included. An awake sensor keeps TZ's SPI/QUP
        // clocks on and the SoC out of CX collapse (deep sleep) for that
        // whole time. Leave it asleep: authPress() wakes it on each press
        // (~20 ms) and puts it back to sleep afterwards.
        mCore.setSessionActive(false);
    }
    *out = ndk::SharedRefBase::make<CancellationSignal>(ref<Session>());
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::detectInteraction(
    std::shared_ptr<ICancellationSignal>* out) {
    mCb->onError(Error::UNABLE_TO_PROCESS, 0);
    *out = ndk::SharedRefBase::make<CancellationSignal>(ref<Session>());
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::enumerateEnrollments() {
    int error = 0;
    std::vector<uint32_t> fids = mCore.enumerate(mUserId, &error);
    if (error != 0) {
        int32_t vendorCode = 0;
        mCb->onError(mapError(error, &vendorCode), vendorCode);
        return ndk::ScopedAStatus::ok();
    }

    std::vector<int32_t> ids;
    ids.reserve(fids.size());
    for (uint32_t fid : fids) ids.push_back(static_cast<int32_t>(fid));
    mCb->onEnrollmentsEnumerated(ids);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::removeEnrollments(
    const std::vector<int32_t>& enrollmentIds) {
    std::vector<int32_t> removed;
    int firstError = 0;
    for (int32_t fid : enrollmentIds) {
        int error = 0;
        std::vector<uint32_t> result = mCore.remove(mUserId, fid, &error);
        if (error != 0) {
            if (firstError == 0) firstError = error;
            continue;
        }
        for (uint32_t id : result) removed.push_back(static_cast<int32_t>(id));
    }
    // Exactly one terminal callback per request.
    if (firstError != 0) {
        int32_t vendorCode = 0;
        mCb->onError(mapError(firstError, &vendorCode), vendorCode);
    } else {
        mCb->onEnrollmentsRemoved(removed);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::getAuthenticatorId() {
    mCb->onAuthenticatorIdRetrieved(static_cast<int64_t>(mCore.authenticatorId()));
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::invalidateAuthenticatorId() {
    mCb->onAuthenticatorIdInvalidated(static_cast<int64_t>(mCore.authenticatorId()));
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::resetLockout(const HardwareAuthToken& /*hat*/) {
    mCb->onLockoutCleared();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::close() {
    if (mClosed.exchange(true)) return ndk::ScopedAStatus::ok();

    mCore.detachListener(this);
    mCore.cancel();
    mCore.setSessionActive(false);
    mCb->onSessionClosed();
    releaseDeathRecipient();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::onPointerDown(int32_t /*pointerId*/, int32_t /*x*/,
                                          int32_t /*y*/, float /*minor*/,
                                          float /*major*/) {
    GFLOG(INFO, "AIDL pointer down");
    goodix::boostForFingerprint();
    mCore.setPointerInteractive(true);
    mCore.fingerDown();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::onPointerUp(int32_t /*pointerId*/) {
    mCore.fingerUp();
    mCore.setUiReady(false);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::onUiReady() {
    // Informational only: the kernel fod_ui watcher is the authoritative
    // "panel is actually lit" signal used by the capture gate.
    GFLOG(INFO, "AIDL ui ready");
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::authenticateWithContext(
    int64_t operationId, const OperationContext& /*context*/,
    std::shared_ptr<ICancellationSignal>* out) {
    return authenticate(operationId, out);
}

ndk::ScopedAStatus Session::enrollWithContext(
    const HardwareAuthToken& hat, const OperationContext& /*context*/,
    std::shared_ptr<ICancellationSignal>* out) {
    return enroll(hat, out);
}

ndk::ScopedAStatus Session::detectInteractionWithContext(
    const OperationContext& /*context*/, std::shared_ptr<ICancellationSignal>* out) {
    return detectInteraction(out);
}

ndk::ScopedAStatus Session::onPointerDownWithContext(const PointerContext& context) {
    GFLOG(INFO, "AIDL pointer down aod=%d", context.isAod ? 1 : 0);
    goodix::boostForFingerprint();
    mCore.setPointerInteractive(!context.isAod);
    mCore.fingerDown();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::onPointerUpWithContext(const PointerContext& context) {
    return onPointerUp(context.pointerId);
}

ndk::ScopedAStatus Session::onContextChanged(const OperationContext& /*context*/) {
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::onPointerCancelWithContext(const PointerContext& context) {
    return onPointerUp(context.pointerId);
}

ndk::ScopedAStatus Session::setIgnoreDisplayTouches(bool /*shouldIgnore*/) {
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::cancel() {
    if (mClosed) return ndk::ScopedAStatus::ok();
    mCore.cancel();
    mCore.setSessionActive(false);
    return ndk::ScopedAStatus::ok();
}

binder_status_t Session::linkToDeath(AIBinder* binder) {
    AIBinder_DeathRecipient* recipient = mDeathRecipient;
    if (!recipient) return STATUS_UNKNOWN_ERROR;
    auto* cookie = new SessionRef(ref<Session>());
    binder_status_t status = AIBinder_linkToDeath(binder, recipient, cookie);
    if (status == STATUS_OK) {
        mLinkedBinder = binder;
        mLinkCookie = cookie;
    }  // on failure the cookie leaks (16 B) rather than risk a double free
    return status;
}

void Session::onClientDeath() {
    (void)close();
}

void Session::onAcquired(int32_t info) {
    if (mClosed) return;
    int32_t vendorCode = 0;
    AcquiredInfo result = mapAcquired(info, &vendorCode);
    // Vendor acquired messages (HBM ready, saved layer) are handled by the
    // display path; forwarding them makes the framework tear down UDFPS UI.
    if (result != AcquiredInfo::VENDOR) mCb->onAcquired(result, vendorCode);
}

void Session::onEnrollProgress(uint32_t fid, uint32_t remaining) {
    if (mClosed) return;
    mCb->onEnrollmentProgress(static_cast<int32_t>(fid), static_cast<int32_t>(remaining));
}

void Session::onAuthenticated(uint32_t fid, const goodix::HwAuthToken& hat) {
    if (mClosed) return;
    GFLOG(INFO, "AIDL auth success fid=%u", fid);
    mCb->onAuthenticationSucceeded(static_cast<int32_t>(fid), toAidlAuthToken(hat));
}

void Session::onAuthFailed() {
    if (mClosed) return;
    mCb->onAuthenticationFailed();
}

void Session::onError(int32_t error) {
    if (mClosed) return;
    int32_t vendorCode = 0;
    mCb->onError(mapError(error, &vendorCode), vendorCode);
}

Error Session::mapError(int32_t error, int32_t* vendorCode) {
    *vendorCode = 0;
    switch (error) {
        case 1:
            return Error::HW_UNAVAILABLE;
        case 2:
            return Error::UNABLE_TO_PROCESS;
        case 3:
            return Error::TIMEOUT;
        case 4:
            return Error::NO_SPACE;
        case 5:
            return Error::CANCELED;
        case 6:
            return Error::UNABLE_TO_REMOVE;
        default:
            if (error >= 1000) {
                *vendorCode = error - 1000;
                return Error::VENDOR;
            }
            return Error::UNABLE_TO_PROCESS;
    }
}

AcquiredInfo Session::mapAcquired(int32_t info, int32_t* vendorCode) {
    *vendorCode = 0;
    switch (info) {
        case 0:
            return AcquiredInfo::GOOD;
        case 1:
            return AcquiredInfo::PARTIAL;
        case 2:
            return AcquiredInfo::INSUFFICIENT;
        case 3:
            return AcquiredInfo::SENSOR_DIRTY;
        case 4:
            return AcquiredInfo::TOO_SLOW;
        case 5:
            return AcquiredInfo::TOO_FAST;
        case 6:
            return AcquiredInfo::START;
        default:
            if (info >= 1000) {
                *vendorCode = info - 1000;
                return AcquiredInfo::VENDOR;
            }
            return AcquiredInfo::UNKNOWN;
    }
}

}  // namespace raphael
