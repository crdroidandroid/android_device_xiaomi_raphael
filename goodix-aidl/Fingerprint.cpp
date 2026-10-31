// SPDX-License-Identifier: Apache-2.0
#include "Fingerprint.h"

#include <android/binder_status.h>

#include <optional>

#include "Session.h"
#include "goodix/Log.h"

using aidl::android::hardware::biometrics::common::CommonProps;
using aidl::android::hardware::biometrics::common::ComponentInfo;
using aidl::android::hardware::biometrics::common::SensorStrength;
using aidl::android::hardware::biometrics::fingerprint::FingerprintSensorType;
using aidl::android::hardware::biometrics::fingerprint::SensorLocation;
using aidl::android::hardware::biometrics::fingerprint::SensorProps;
using aidl::android::hardware::biometrics::fingerprint::SensorShape;

namespace raphael {

Fingerprint::Fingerprint() : mCore(mHw) {
    int rc = mCore.init();
    if (rc == 0) {
        mInitOk = true;
        mUiWatcher = std::make_unique<goodix::UiWatcher>(
            [this](bool ready) { mCore.setUiReady(ready); });
        mUiWatcher->start();
        if (mUiWatcher->available()) {
            mCore.setUiSource([this] { mUiWatcher->resync(); });
        } else {
            GFLOG(ERROR, "fod_ui unavailable, using a fixed FOD layer delay");
        }
        GFLOG(INFO, "AIDL service init ok");
    } else {
        GFLOG(ERROR, "AIDL service init failed rc=0x%x", rc);
    }
}

Fingerprint::~Fingerprint() {
    if (mUiWatcher) mUiWatcher->stop();
}

ndk::ScopedAStatus Fingerprint::getSensorProps(std::vector<SensorProps>* out) {
    GFLOG(INFO, "AIDL getSensorProps");
    CommonProps common;
    common.sensorId = 0;
    common.sensorStrength = SensorStrength::STRONG;
    common.maxEnrollmentsPerUser = 5;
    common.componentInfo = {
        {"fingerprintSensor", "vendor/model/revision", "1.01", "00000001", ""},
        {"matchingAlgorithm", "", "", "", "vendor/version/revision"},
    };

    SensorLocation location;
    location.sensorLocationX = 540;
    location.sensorLocationY = 2026;
    location.sensorRadius = 95;
    location.display = "";
    location.sensorShape = SensorShape::CIRCLE;

    SensorProps props;
    props.commonProps = common;
    props.sensorType = FingerprintSensorType::UNDER_DISPLAY_OPTICAL;
    props.sensorLocations = {location};
    props.supportsNavigationGestures = false;
    props.supportsDetectInteraction = false;
    props.halHandlesDisplayTouches = false;
    // Let the framework drive UdfpsDisplayMode/HBM. The kernel still owns the
    // actual FOD layer; this makes the framework pre-warm the panel before
    // the finger arrives, which matters for AOD/screen-off latency.
    props.halControlsIllumination = false;
    props.touchDetectionParameters = std::nullopt;

    *out = {props};
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Fingerprint::createSession(
    int32_t /*sensorId*/, int32_t userId,
    const std::shared_ptr<
        aidl::android::hardware::biometrics::fingerprint::ISessionCallback>& cb,
    std::shared_ptr<aidl::android::hardware::biometrics::fingerprint::ISession>* out) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mSession && !mSession->isClosed()) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    }
    mSession.reset();

    auto session = ndk::SharedRefBase::make<Session>(mCore, userId, cb);
    mSession = session;
    mCore.setListener(session);
    *out = session;
    session->linkToDeath(cb->asBinder().get());
    return ndk::ScopedAStatus::ok();
}

}  // namespace raphael
