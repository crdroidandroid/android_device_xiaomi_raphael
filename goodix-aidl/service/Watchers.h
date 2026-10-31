/*
 * Kernel event source for the Goodix core (SPEC 2 "Finger down / up", UdfpsHandler contract):
 *  - UiWatcher: follow the panel's fod_ui and keep /sys/touchpanel/fod_status armed
 *
 * Blocks in poll() until fod_ui changes or stop() signals its eventfd; the
 * HAL calls stop() before destroying the core so a service close cannot
 * leave a thread with a dangling pointer.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <functional>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace goodix {

inline int openFirst(std::initializer_list<const char*> paths, int flags) {
    for (const char* p : paths) {
        int fd = open(p, flags | O_CLOEXEC);
        if (fd >= 0) return fd;
    }
    return -1;
}

// Follows the panel's fod_ui (FOD dim layer on screen) and keeps the touch IC
// armed for FOD presses; the arm is re-asserted whenever fod_ui rises.
//
// fod_ui is opened synchronously in start(), so available() tells the HAL
// whether it has a kernel signal at all. resync() re-reads the current value
// (the HAL calls it on finger-down, when the dim layer may still be up from
// the previous press and no edge will come). Every report goes through
// mReportLock, so an older read can never be applied after a newer one.
class UiWatcher {
  public:
    explicit UiWatcher(std::function<void(bool)> onChange) : mOnChange(std::move(onChange)) {}
    ~UiWatcher() { stop(); }

    void start() {
        if (mThread.joinable()) return;
        mArmFd = openFirst({"/sys/touchpanel/fod_status",
                            "/sys/devices/virtual/touch/tp_dev/fod_status"},
                           O_WRONLY);
        arm();
        mUiFd = openUi();
        mProbeFd = openUi();
        mStopFd = eventfd(0, EFD_CLOEXEC);
        if (mUiFd < 0 || mProbeFd < 0 || mStopFd < 0) {
            closeFd(mUiFd);
            closeFd(mProbeFd);
            closeFd(mStopFd);
            return;
        }
        mThread = std::thread(&UiWatcher::run, this);
    }

    void stop() {
        if (mThread.joinable()) {
            uint64_t one = 1;
            (void)!write(mStopFd, &one, sizeof(one));
            mThread.join();
        }
        closeFd(mUiFd);
        closeFd(mProbeFd);
        closeFd(mStopFd);
        closeFd(mArmFd);
    }

    // True when fod_ui could be opened and is being followed.
    bool available() const { return mThread.joinable(); }

    // Report the current fod_ui value (finger-down).
    void resync() {
        if (!available()) return;
        std::lock_guard<std::mutex> lock(mReportLock);
        bool now = false;
        if (readBool(mProbeFd, &now)) mOnChange(now);
    }

  private:
    static int openUi() {
        return openFirst({"/sys/devices/platform/soc/soc:qcom,dsi-display-primary/fod_ui",
                          "/sys/devices/platform/soc/soc:qcom,dsi-display/fod_ui"},
                         O_RDONLY);
    }

    static void closeFd(int& fd) {
        if (fd >= 0) close(fd);
        fd = -1;
    }

    void arm() {
        if (mArmFd >= 0) (void)!write(mArmFd, "1", 1);
    }

    // sysfs: reading from offset 0 also re-arms poll() on this fd.
    static bool readBool(int fd, bool* out) {
        char c = '0';
        if (pread(fd, &c, 1, 0) != 1) return false;
        *out = c != '0';
        return true;
    }

    void run() {
        bool last = false;
        {
            std::lock_guard<std::mutex> lock(mReportLock);
            if (readBool(mUiFd, &last)) mOnChange(last);  // sysfs_notify only fires on changes
        }
        pollfd p[2] = {{mUiFd, POLLERR | POLLPRI, 0}, {mStopFd, POLLIN, 0}};
        for (;;) {
            int rc = poll(p, 2, -1);
            if (rc < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (p[1].revents) break;
            if (!p[0].revents) continue;
            std::lock_guard<std::mutex> lock(mReportLock);
            bool now = false;
            if (!readBool(mUiFd, &now)) continue;
            if (now && !last) arm();
            last = now;
            // Report every event, not only changes: a fall and rise that
            // coalesce into one wake-up must still mark the layer as lit.
            mOnChange(now);
        }
    }

    std::function<void(bool)> mOnChange;
    std::mutex mReportLock;
    int mArmFd = -1;
    int mUiFd = -1;
    int mProbeFd = -1;
    int mStopFd = -1;
    std::thread mThread;
};

}  // namespace goodix
