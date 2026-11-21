// SPDX-License-Identifier: Apache-2.0
#include "Core.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <chrono>
#include <utility>

#include "Log.h"

#define TAG "Core"

namespace goodix {
namespace {

constexpr int kUiReadyTimeoutMs = 1500;
constexpr int kDspTimeoutMs = 200;

// TA commands go to the kernel log as well as logcat: logcat's main buffer
// rotates within hours on this ROM, and a command that never returns from
// TrustZone must still be identifiable afterwards (pstore keeps the kernel
// log across a forced reset). Failed or slow commands are logged.
void kmsg(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void kmsg(const char* fmt, ...) {
    static int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    char buf[160];
    int n = snprintf(buf, sizeof(buf), "<6>goodix_fp: ");
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    if (n > 0) (void)!write(fd, buf, n < (int)sizeof(buf) ? n : sizeof(buf) - 1);
}

}  // namespace

Core::Core(Hw& hw) : mHw(hw) {
    mWorker = std::thread(&Core::workerLoop, this);
}

Core::~Core() {
    {
        std::lock_guard<std::mutex> lock(mLock);
        mStop = true;
        ++mGeneration;
    }
    mCv.notify_all();
    if (mWorker.joinable()) mWorker.join();
}

void Core::setListener(const std::shared_ptr<Listener>& listener) {
    std::lock_guard<std::mutex> lock(mLock);
    mListener = listener;
    mListenerId = listener.get();
}

bool Core::detachListener(const Listener* id) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mListenerId != id) return false;
    mListener.reset();
    mListenerId = nullptr;
    return true;
}

std::shared_ptr<Listener> Core::listener() {
    std::lock_guard<std::mutex> lock(mLock);
    return mListener.lock();
}

void Core::endOperation(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mLock);
    if (generation == mGeneration) mMode = Mode::kIdle;
}

int Core::init() {
    if (mHw.openDevice() < 0) return err::kDeviceOpen;

    if (mHw.ioctl(ioc::kEnablePower) < 0) return err::kTeeUnavailable;
    if (mHw.ioctl(ioc::kReset) < 0) return err::kTeeUnavailable;

    int rc = mHw.taStart();
    if (rc != 0) return rc;

    uint8_t hmac[256] = {};
    rc = mHw.keymasterHmac(hmac);
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }

    Payload setHmac(cmd::kSetHmacKey);
    setHmac.put(0x1c, hmac, sizeof(hmac));
    rc = invoke(setHmac);
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }

    rc = mHw.carveoutInit();
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }

    rc = wake();
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }

    // DSP bring-up is optional: authenticate falls back to the CPU algo
    // command (1001/2) when the proxy or the DSP is unavailable.
    mDspValid = false;
    if (mHw.dspInit() == 0) {
        // gf_proxy_dsp_init() can post its notification before it returns;
        // do not drain the semaphore here or the handshake is lost.
        if (mHw.dspWaitNotify(1000) == 0) {
            mHw.dspSetHighClock();
            mHw.dspSendCmd(4);
            mHw.dspSetNormalClock();
            mDspValid = true;
        } else {
            GFLOG(WARN, "DSP init notification timed out; using CPU authentication");
        }
    } else {
        GFLOG(WARN, "DSP proxy init failed; using CPU authentication");
    }

    rc = retryOn0x458(cmd::kSensorInit, nullptr);
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }

    rc = retryOn0x458(cmd::kDetect, nullptr);
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }

    uint8_t route = 0;
    mHw.ioctl(ioc::kInit, &route);
    mHw.ioctl(ioc::kEnableIrq);

    Payload config(cmd::kGetConfig);
    rc = invoke(config);
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }
    config.get(0x20, mConfig.data(), kConfigLen);
    mSensorReady = true;

    mHw.ioctl(ioc::kDisableIrq);
    mHw.ioctl(ioc::kEnablePower);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));

    Payload algo(cmd::kAlgoInit);
    algo.put32(0x24, 1);
    rc = invoke(algo);
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }

    rc = sleepSensor();
    if (rc != 0) {
        mHw.taStop();
        return rc;
    }
    GFLOG(INFO, "initialized (max captures=%u, kpi=%u, ui gate=%u)",
          cfg32(kCfgMaxCaptures), cfg8(kCfgKpiDump), cfg8(kCfgCheckUiReady));
    return 0;
}

int Core::invoke(Payload& payload) {
    std::lock_guard<std::mutex> lock(mTaLock);
    payload.clearReinit();
    const uint32_t target = payload.target(), id = payload.id();
    // Only failed or slow commands go to the kernel log; logging every start
    // and end added dozens of lines per unlock. A command that never returns
    // still shows up as the HAL (and so the unlock) hanging.
    auto t0 = std::chrono::steady_clock::now();
    int rc = mHw.taSend(payload.data(), payload.size());
    long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0).count();
    if (rc != 0 || ms >= 1000)
        kmsg("ta %u/%u end rc=%d result=%d %ldms\n", target, id, rc,
             rc == 0 ? payload.result() : 0, ms);
    if (rc != 0) return rc;
    if (payload.reinitRequested()) {
        // The stock HAL re-runs the whole init on this flag. Keep the command
        // failure visible instead of recursing into init from a worker press.
        GFLOG(WARN, "TA requested a HAL re-init");
        // Forget the sensor state so the next press sends WAKE (and RESET
        // if the TA asks for it) instead of capturing on a stale state.
        mSensor = SensorState::kUnknown;
    }
    return payload.result();
}

int Core::reset() {
    int rc = mHw.ioctl(ioc::kReset);
    if (rc < 0) return err::kTeeUnavailable;
    if (mSensorReady) {
        Payload done(cmd::kResetDone);
        rc = invoke(done);
        if (rc != 0) return rc;
    }
    mSensor = SensorState::kUnknown;
    return 0;
}

int Core::wake() {
    if (mSensor == SensorState::kAwake) return 0;
    Payload p(cmd::kWake);
    int rc = invoke(p);
    if (rc != 0) return rc;
    if (p.get8(0x1c) != 0) {
        rc = reset();
        if (rc != 0) return rc;
    }
    mSensor = SensorState::kAwake;
    return 0;
}

int Core::sleepSensor() {
    if (mSensor == SensorState::kAsleep) return 0;
    Payload p(cmd::kSleep);
    int rc = invoke(p);
    if (rc == 0) mSensor = SensorState::kAsleep;
    return rc;
}

int Core::retryOn0x458(const Cmd& c, Payload* out) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        Payload p(c);
        int rc = invoke(p);
        if (rc != err::kSensorRetry) {
            if (out) *out = std::move(p);
            return rc;
        }
        if (attempt == 2) return rc;
        int rr = reset();
        if (rr != 0) return rr;
    }
    return err::kSensorRetry;
}

int Core::setActiveGroup(uint32_t gid, const std::string& path) {
    if (path.size() >= 256) return err::kGeneric;
    Payload p(cmd::kSetActiveGroup);
    p.put32(0x1c, gid);
    p.put(0x20, path.c_str(), static_cast<uint32_t>(path.size() + 1));
    int rc = invoke(p);
    GFLOG(INFO, "setActiveGroup gid=%u path=%s rc=0x%x", gid, path.c_str(), rc);
    return rc;
}

uint64_t Core::preEnroll() {
    Payload p(cmd::kPreEnroll);
    int rc = invoke(p);
    uint64_t challenge = rc == 0 ? p.get64(0x20) : 0;
    GFLOG(INFO, "preEnroll rc=0x%x challenge=0x%llx", rc,
          static_cast<unsigned long long>(challenge));
    return challenge;
}

int Core::postEnroll() {
    Payload p(cmd::kPostEnroll);
    int rc = invoke(p);
    GFLOG(INFO, "postEnroll rc=0x%x", rc);
    return rc;
}

uint64_t Core::authenticatorId() {
    Payload p(cmd::kGetAuthId);
    if (invoke(p) != 0) return 0;
    return p.get64(0x20);
}

int Core::enroll(const HwAuthToken& hat, uint32_t gid, uint32_t timeoutSec) {
    Payload p(cmd::kEnroll);
    p.put32(0x1c, gid);
    // The stock HAL leaves the byte at +0x20 clear and starts the 69-byte
    // hw_auth_token_t at +0x21 (the TA rejects +0x20 as UNTRUSTED_ENROLL).
    p.put8(0x20, 0);
    p.put(0x21, &hat, sizeof(hat));
    int rc = invoke(p);
    GFLOG(INFO, "enroll start gid=%u timeout=%u rc=0x%x", gid, timeoutSec, rc);
    if (rc != 0) return rc;

    std::unique_lock<std::mutex> lock(mLock);
    mMode = Mode::kEnroll;
    mGid = gid;
    mEnrollTimeoutSec = timeoutSec;
    mEnrollDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSec);
    mFingerDown = false;
    mFingerUp = false;
    mPressPending = false;
    ++mGeneration;
    lock.unlock();
    mCv.notify_all();  // worker re-arms its wait for the enroll deadline
    return 0;
}

int Core::authenticate(uint64_t operationId, uint32_t gid) {
    Payload p(cmd::kAuthenticate);
    p.put32(0x1c, gid);
    p.put64(0x20, operationId);
    int rc = invoke(p);
    GFLOG(INFO, "authenticate start gid=%u op=0x%llx rc=0x%x", gid,
          static_cast<unsigned long long>(operationId), rc);
    if (rc != 0) return rc;

    std::lock_guard<std::mutex> lock(mLock);
    mMode = Mode::kAuth;
    mGid = gid;
    mFingerDown = false;
    mFingerUp = false;
    mPressPending = false;
    ++mGeneration;
    return 0;
}

int Core::cancel() {
    Payload p(cmd::kCancel);
    int rc = invoke(p);

    std::shared_ptr<Listener> l;
    bool active = false;
    {
        std::lock_guard<std::mutex> lock(mLock);
        active = mMode != Mode::kIdle;
        mMode = Mode::kIdle;
        mPressPending = false;
        mFingerDown = false;
        ++mGeneration;
        l = mListener.lock();
    }
    mCv.notify_all();
    if (active && l) l->onError(kErrCanceled);
    return rc;
}

std::vector<uint32_t> Core::enumerate(uint32_t gid, int* error) {
    if (error) *error = 0;
    Payload p(cmd::kEnumerate);
    int rc = invoke(p);
    if (rc != 0) {
        if (error) *error = rc;
        return {};
    }

    uint32_t gids[10] = {};
    uint32_t fids[10] = {};
    p.get(0x20, gids, sizeof(gids));
    p.get(0x48, fids, sizeof(fids));

    std::vector<uint32_t> result;
    for (size_t i = 0; i < 10; ++i) {
        if (fids[i] == 0) continue;
        if (gid != 0 && gids[i] != gid) continue;
        result.push_back(fids[i]);
    }
    return result;
}

std::vector<uint32_t> Core::remove(uint32_t gid, uint32_t fid, int* error) {
    if (error) *error = 0;
    Payload p(cmd::kRemove);
    p.put32(0x1c, gid);
    p.put32(0x20, fid);
    int rc = invoke(p);
    if (rc != 0) {
        if (error) *error = rc;
        return {};
    }

    uint32_t count = p.get32(0x24);
    if (count > 10) count = 10;
    std::vector<uint32_t> result;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t removed = p.get32(0x28 + i * 4);
        if (removed != 0) result.push_back(removed);
    }
    if (result.empty() && fid != 0) result.push_back(fid);
    return result;
}

void Core::fingerDown() {
    // The dim layer may still be up from the previous press (fod_ui stays 1
    // and no edge comes), so re-read it instead of waiting for a rise.
    if (mUiResync) mUiResync();
    {
        std::lock_guard<std::mutex> lock(mLock);
        mFingerDown = true;
        mFingerUp = false;
        if (mMode != Mode::kIdle) {
            mPressPending = true;
            if (mMode == Mode::kEnroll && mEnrollTimeoutSec != 0) {
                mEnrollDeadline =
                    std::chrono::steady_clock::now() + std::chrono::seconds(mEnrollTimeoutSec);
            }
        }
    }
    mCv.notify_all();
}

void Core::fingerUp() {
    {
        std::lock_guard<std::mutex> lock(mLock);
        mFingerDown = false;
        mFingerUp = true;
    }
    mCv.notify_all();
}

void Core::setUiReady(bool ready) {
    {
        std::lock_guard<std::mutex> lock(mLock);
        mUiReady = ready;
    }
    mCv.notify_all();
}

void Core::setPointerInteractive(bool interactive) {
    mPointerInteractive = interactive;
}

void Core::setSessionActive(bool active) {
    mKeepAwake = active;
    if (active) {
        (void)wake();
        return;
    }
    // A press still running owns the sensor until its STOP_CAPTURE: putting
    // the sensor to sleep in the middle of it (the session closes as soon as
    // onAuthenticated is delivered) left the TA asking for a re-init, and
    // every later press failed with 0x401. The worker puts it to sleep when
    // the press is done.
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (mPressBusy) return;
    }
    (void)sleepSensor();
}

void Core::waitIdle() {
    std::unique_lock<std::mutex> lock(mLock);
    mCv.wait(lock, [this] { return !mPressPending && !mPressBusy; });
}

void Core::workerLoop() {
    for (;;) {
        Mode mode = Mode::kIdle;
        uint64_t generation = 0;
        {
            std::unique_lock<std::mutex> lock(mLock);
            auto wake = [this] { return mStop || mPressPending; };
            // Sleep until a press, or the enroll deadline; no idle polling.
            if (mMode == Mode::kEnroll && mEnrollTimeoutSec != 0) {
                mCv.wait_until(lock, mEnrollDeadline, wake);
            } else {
                mCv.wait(lock, wake);
            }
            if (mStop) return;

            if (!mPressPending) {
                if (mMode == Mode::kEnroll && mEnrollTimeoutSec != 0 &&
                    std::chrono::steady_clock::now() >= mEnrollDeadline) {
                    mMode = Mode::kIdle;
                    ++mGeneration;
                    auto l = mListener.lock();
                    lock.unlock();
                    // Close the TA enroll and let the sensor sleep again.
                    Payload cancel(cmd::kCancel);
                    (void)invoke(cancel);
                    mKeepAwake = false;
                    (void)sleepSensor();
                    if (l) l->onError(kErrTimeout);
                }
                continue;
            }

            mPressPending = false;
            mPressBusy = true;
            mode = mMode;
            generation = mGeneration;
            if (!mFingerDown) mode = Mode::kIdle;
        }

        if (mode == Mode::kEnroll) {
            enrollPress(generation);
        } else if (mode == Mode::kAuth) {
            authPress(generation);
        }

        {
            std::lock_guard<std::mutex> lock(mLock);
            mPressBusy = false;
        }
        // The session may have closed while the press ran (see
        // setSessionActive); sleep the sensor now that it is free.
        if (!mKeepAwake) (void)sleepSensor();
        mCv.notify_all();
    }
}

bool Core::aborted(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mLock);
    return mStop || generation != mGeneration || mMode == Mode::kIdle;
}

bool Core::fingerIsUp() {
    std::lock_guard<std::mutex> lock(mLock);
    return mFingerUp;
}

bool Core::uiReady() {
    std::lock_guard<std::mutex> lock(mLock);
    return mUiReady;
}

int Core::waitUiReady(uint64_t generation) {
    if (cfg8(kCfgCheckUiReady) == 0) return 0;

    if (!mUiResync && !uiReady()) {
        // No fod_ui: give the panel FOD layer a fixed time instead. Interactive
        // needs ~30 ms; AOD/doze needs longer.
        const int earlyMs = mPointerInteractive ? 30 : 140;
        std::this_thread::sleep_for(std::chrono::milliseconds(earlyMs));
        setUiReady(true);
    }

    auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(kUiReadyTimeoutMs);
    std::unique_lock<std::mutex> lock(mLock);
    while (!mUiReady) {
        if (mStop || generation != mGeneration || mMode == Mode::kIdle) return err::kUiNotReady;
        if (mFingerUp) return err::kFingerUp;
        if (mCv.wait_until(lock, deadline) == std::cv_status::timeout) break;
    }
    if (mUiReady) return 0;
    return mFingerUp ? err::kFingerUp : err::kUiNotReady;
}

int Core::capture(uint32_t mode, uint32_t retry, uint64_t generation) {
    if (aborted(generation)) return err::kFingerUp;
    if (fingerIsUp()) return err::kFingerUp;
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (cfg8(kCfgCheckUiReady) != 0 && !mUiReady) return err::kCaptureUiNotReady;
    }

    Payload p(cmd::kCapture);
    p.put32(0x1c, retry);
    p.put32(0x20, mode);
    int rc = invoke(p);

    if (fingerIsUp()) return err::kFingerUp;
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (cfg8(kCfgCheckUiReady) != 0 && !mUiReady) return err::kCaptureUiNotReady;
    }
    return rc;
}

uint32_t Core::cfg32(uint32_t off) const {
    if (off + sizeof(uint32_t) > mConfig.size()) return 0;
    uint32_t value = 0;
    memcpy(&value, mConfig.data() + off, sizeof(value));
    return value;
}

void Core::kpiDump() {
    if (cfg8(kCfgKpiDump) == 0) return;
    Payload p(cmd::kKpiDump);
    (void)invoke(p);
}

void Core::reportAuthError(int rc, uint64_t generation) {
    auto listener = this->listener();
    if (!listener) return;

    if (rc == err::kFingerUp || rc == err::kCaptureUiNotReady) {
        listener->onAcquired(kAcqTooFast);
    } else if (rc == err::kPartial1 || rc == err::kPartial2) {
        listener->onAcquired(kAcqPartial);
    } else if (rc == err::kDirty1 || rc == err::kDirty2 || rc == err::kDirty3 ||
               rc == err::kDirty4) {
        listener->onAcquired(kAcqDirty);
    } else if (rc == err::kNotMatch || rc == err::kNotMatch2 || rc == err::kNotMatch3 ||
               rc == err::kNotMatch4 || rc == err::kAlgoRetry) {
        listener->onAuthFailed();
    } else {
        endOperation(generation);
        listener->onError(rc >= err::kGeneric ? kErrUnableToProcess : rc);
    }
}

void Core::authPress(uint64_t generation) {
    if (aborted(generation)) return;

    GFLOG(INFO, "auth press start");
    uint32_t gid = 0;
    {
        std::lock_guard<std::mutex> lock(mLock);
        gid = mGid;
    }

    int result = wake();
    if (result == 0) {
        if (mDspValid) mHw.dspSetHighClock();
        // Wait for the kernel fod_ui signal (a fixed delay only when fod_ui
        // is unavailable). A fixed early gate can start the capture before
        // the panel FOD layer is illuminated, which produced 0x3f3 on the
        // first press and forced a slow retry.
        result = waitUiReady(generation);
    }

    bool dspNormal = false;
    bool kpiDumped = false;
    Payload auth(cmd::kAuthStage1);
    uint32_t maxCaptures = cfg32(kCfgMaxCaptures);
    if (maxCaptures == 0) maxCaptures = 1;
    if (maxCaptures > 10) maxCaptures = 10;

    for (uint32_t retry = 0; result == 0 && retry < maxCaptures; ++retry) {
        if (retry == 0) {
            Payload expo(cmd::kSetExpoLevel);
            expo.put32(0x10, 1);
            result = invoke(expo);
            if (result != 0) break;
        }

        result = capture(2, retry, generation);
        if (result != 0) break;

        Payload logo(cmd::kGetLogoTimes);
        logo.put32(0x1c, 0xff);
        int logoRc = invoke(logo);
        if (logoRc == 0 && logo.get8(0x1c) == 1) {
            if (auto l = listener()) l->onAcquired(static_cast<int32_t>(kAcqVendorBase + 0x0a));
        }

        // One 0x84 payload persists across retries (SPEC 10.4).
        auth.setCmd(cmd::kAuthStage1);
        auth.clearResult();
        auth.put32(0x1c, retry);
        auth.put32(0x24, gid);
        auth.put32(0x3c, 0);
        auth.put32(0x58, 2);

        result = invoke(auth);
        if (result != 0) break;

        bool fast = auth.get32(0x1c) == 0;
        if (mDspValid) {
            mHw.dspClearNotify();
            int dspRc = mHw.dspSendCmd(2);
            if (dspRc != 0) {
                result = err::kDspUnavailable;
                break;
            }
        }

        if (fast) {
            auth.setCmd(cmd::kAuthHvxFast);
            auth.clearResult();
            result = invoke(auth);
            if (result == err::kNotMatch) {
                if (mDspValid && mHw.dspWaitNotify(kDspTimeoutMs) != 0) {
                    result = err::kDspTimeout;
                    break;
                }
                auth.setCmd(cmd::kAuthHvxFinal);
                auth.clearResult();
                result = invoke(auth);
            }
        } else {
            if (mDspValid && mHw.dspWaitNotify(kDspTimeoutMs) != 0) {
                result = err::kDspTimeout;
                break;
            }
            auth.setCmd(cmd::kAuthHvxFinal);
            auth.clearResult();
            result = invoke(auth);
        }

        if (result != 0) {
            if (result != err::kFingerUp && result != err::kCaptureUiNotReady) {
                kpiDump();
                kpiDumped = true;
            }
            if (result != err::kNotMatch && result != err::kAlgoRetry) break;
            if (retry + 1 >= maxCaptures) break;
            if (fingerIsUp()) break;
            if (cfg8(kCfgCheckUiReady) != 0) {
                std::lock_guard<std::mutex> lock(mLock);
                if (!mUiReady) break;
            }
            result = 0;
            continue;
        }

        // Report the match before the DSP clock change and KPI dump: the
        // framework can start the unlock while those commands run.
        HwAuthToken hat = {};
        auth.get(0x3c, &hat, sizeof(hat));
        endOperation(generation);
        if (auto l = listener()) l->onAuthenticated(auth.get32(0x30), hat);
        GFLOG(INFO, "auth match fid=%u", auth.get32(0x30));

        if (mDspValid) {
            mHw.dspSetNormalClock();
            dspNormal = true;
        }
        kpiDump();

        Payload finish(cmd::kAuthFinish);
        finish.put32(0x1c, auth.get32(0x1c));
        finish.put64(0x20, auth.get64(0x28));
        finish.put32(0x28, auth.get32(0x30));
        (void)invoke(finish);
        break;
    }

    if (mDspValid && !dspNormal) mHw.dspSetNormalClock();

    Payload stop(cmd::kStopCapture);
    (void)invoke(stop);
    if (!mKeepAwake) (void)sleepSensor();

    if (result != 0) {
        GFLOG(INFO, "auth press failed 0x%x", result);
        if (!kpiDumped) kpiDump();
        reportAuthError(result, generation);
    }
}

void Core::enrollPress(uint64_t generation) {
    if (aborted(generation)) return;

    uint32_t gid = 0;
    {
        std::lock_guard<std::mutex> lock(mLock);
        gid = mGid;
    }

    int result = wake();
    if (result == 0) result = waitUiReady(generation);
    if (result == 0) {
        Payload expo(cmd::kSetExpoLevel);
        expo.put32(0x10, 1);
        result = invoke(expo);
    }
    if (result == 0) result = capture(1, 0, generation);

    if (result == 0) {
        Payload image(cmd::kEnrollImage);
        result = invoke(image);
        if (result == 0) {
            uint32_t fid = image.get32(0x20);
            uint16_t remaining = image.get16(0x28);
            if (remaining == 0) endOperation(generation);
            if (auto l = listener()) l->onEnrollProgress(fid, remaining);
            GFLOG(INFO, "enroll progress fid=%u remaining=%u", fid, remaining);
            if (remaining == 0) {
                Payload save(cmd::kSaveTemplates);
                save.put32(0x1c, gid);
                save.put32(0x20, fid);
                result = invoke(save);
            }
        }
    }

    if (!mKeepAwake) (void)sleepSensor();
    if (result == 0) return;

    // A rejected press is not the end of the enrollment: the TA refuses an
    // area it already has, a partial or dirty image, or a finger lifted too
    // early, and expects the next press. Report it and keep enrolling.
    auto l = listener();
    if (result == err::kDuplicateArea || result == err::kPartial1 || result == err::kPartial2) {
        GFLOG(INFO, "enroll press rejected 0x%x", result);
        if (l) l->onAcquired(kAcqPartial);
        return;
    }
    if (result == err::kDirty1 || result == err::kDirty2 || result == err::kDirty3 ||
        result == err::kDirty4) {
        GFLOG(INFO, "enroll press rejected 0x%x", result);
        if (l) l->onAcquired(kAcqDirty);
        return;
    }
    if (result == err::kFingerUp || result == err::kCaptureUiNotReady ||
        result == err::kAlgoRetry) {
        GFLOG(INFO, "enroll press rejected 0x%x", result);
        if (l) l->onAcquired(kAcqTooFast);
        return;
    }

    GFLOG(ERROR, "enroll press failed 0x%x", result);
    endOperation(generation);
    if (l) l->onError(result == err::kUiNotReady ? kErrTimeout : kErrUnableToProcess);
}

}  // namespace goodix
