/*
 * Goodix optical UDFPS core for raphael: init, enroll, authenticate and template
 * management on the gfraph TA (SPEC 10). One worker thread runs finger presses.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Hw.h"
#include "Protocol.h"

namespace goodix {

// Legacy fingerprint.h codes, translated to AIDL by the session.
enum LegacyError : int32_t {
    kErrHwUnavailable = 1,
    kErrUnableToProcess = 2,
    kErrTimeout = 3,
    kErrCanceled = 5,
};
enum LegacyAcquired : int32_t {
    kAcqGood = 0,
    kAcqPartial = 1,
    kAcqDirty = 3,
    kAcqTooFast = 5,
    kAcqVendorBase = 1000,
};

class Listener {
  public:
    virtual ~Listener() = default;
    virtual void onAcquired(int32_t info) = 0;
    virtual void onEnrollProgress(uint32_t fid, uint32_t remaining) = 0;
    virtual void onAuthenticated(uint32_t fid, const HwAuthToken& hat) = 0;
    virtual void onAuthFailed() = 0;
    virtual void onError(int32_t error) = 0;
};

class Core {
  public:
    explicit Core(Hw& hw);
    ~Core();

    int init();
    void setListener(const std::shared_ptr<Listener>& listener);
    // Drops the listener only if `id` is still the registered one; returns
    // whether it was, so a stale session cannot clobber its successor.
    bool detachListener(const Listener* id);

    int setActiveGroup(uint32_t gid, const std::string& path);
    uint64_t preEnroll();
    int postEnroll();
    uint64_t authenticatorId();
    int enroll(const HwAuthToken& hat, uint32_t gid, uint32_t timeoutSec);
    int authenticate(uint64_t operationId, uint32_t gid);
    int cancel();
    std::vector<uint32_t> enumerate(uint32_t gid, int* err);
    std::vector<uint32_t> remove(uint32_t gid, uint32_t fid, int* err);

    // Finger and panel state (framework pointer events, fod_ui).
    void fingerDown();
    void fingerUp();
    void setUiReady(bool ready);
    void setPointerInteractive(bool interactive);
    // Kernel fod_ui is followed: resync() reports its current value through
    // setUiReady() and is called on every finger-down. Without a source the
    // core falls back to a fixed delay before capturing. Set before use.
    void setUiSource(std::function<void()> resync) { mUiResync = std::move(resync); }

    // Keep the sensor awake for the duration of an enroll/auth session
    // (removes the WAKE/RESET_DONE sequence from every press).
    void setSessionActive(bool active);

    // Blocks until no press is queued or running (tests, shutdown).
    void waitIdle();

  private:
    enum class Mode { kIdle, kEnroll, kAuth };
    enum class SensorState { kUnknown, kAsleep, kAwake };

    int invoke(Payload& p);
    int reset();
    int wake();
    int sleepSensor();
    int retryOn0x458(const Cmd& c, Payload* out);

    void workerLoop();
    void runPress(Mode mode, uint64_t generation);
    void enrollPress(uint64_t generation);
    void authPress(uint64_t generation);
    int waitUiReady(uint64_t generation);
    int capture(uint32_t mode, uint32_t retry, uint64_t generation);
    int authImage(Payload& auth);
    void kpiDump();
    void reportAuthError(int r, uint64_t generation);
    bool aborted(uint64_t generation);
    std::shared_ptr<Listener> listener();
    // Operation is over (success or terminal error): stop accepting presses.
    void endOperation(uint64_t generation);
    bool fingerIsUp();
    bool uiReady();
    uint32_t cfg32(uint32_t off) const;
    uint8_t cfg8(uint32_t off) const { return mConfig[off]; }

    Hw& mHw;
    // Weak so a callback in flight keeps the session alive instead of racing
    // with its destruction; mListenerId identifies the owner for detach.
    std::weak_ptr<Listener> mListener;
    const Listener* mListenerId = nullptr;

    std::mutex mTaLock;  // one TA command at a time
    std::atomic<SensorState> mSensor{SensorState::kUnknown};
    bool mSensorReady = false;  // GET_CONFIG done: resets are followed by RESET_DONE
    bool mDspValid = false;
    std::atomic<bool> mKeepAwake{false};
    std::atomic<bool> mPointerInteractive{true};
    std::array<uint8_t, kConfigLen> mConfig{};
    std::function<void()> mUiResync;

    std::mutex mLock;  // guards everything below
    std::condition_variable mCv;
    Mode mMode = Mode::kIdle;
    uint64_t mGeneration = 0;  // bumped on every start/cancel; stale presses drop their results
    uint32_t mGid = 0;
    bool mFingerDown = false;
    bool mFingerUp = false;
    bool mUiReady = false;
    bool mPressPending = false;
    bool mPressBusy = false;
    bool mStop = false;
    uint32_t mEnrollTimeoutSec = 0;
    std::chrono::steady_clock::time_point mEnrollDeadline;
    std::thread mWorker;
};

}  // namespace goodix
