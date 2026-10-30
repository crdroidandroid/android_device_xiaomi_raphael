/*
 * Kernel event source for the Goodix core (SPEC 2 "Finger down / up", UdfpsHandler contract):
 *  - UiWatcher: follow the panel's fod_ui and keep /sys/touchpanel/fod_status armed
 *
 * Runs until stop() is called; the HAL calls stop() before destroying the
 * core so a service close cannot leave a thread with a dangling pointer.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <initializer_list>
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

// Keeps the touch IC armed for FOD presses; it is re-asserted whenever fod_ui rises.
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
        mStop = false;
        mThread = std::thread(&UiWatcher::run, this);
    }

    void stop() {
        mStop = true;
        if (mThread.joinable()) mThread.join();
        if (mArmFd >= 0) {
            close(mArmFd);
            mArmFd = -1;
        }
    }

  private:
    void arm() {
        if (mArmFd >= 0) (void)!write(mArmFd, "1", 1);
    }

    static bool readBool(int fd) {
        char c = '0';
        return lseek(fd, 0, SEEK_SET) == 0 && read(fd, &c, 1) == 1 && c != '0';
    }

    void run() {
        int fd = openFirst({"/sys/devices/platform/soc/soc:qcom,dsi-display-primary/fod_ui",
                            "/sys/devices/platform/soc/soc:qcom,dsi-display/fod_ui"},
                           O_RDONLY);
        if (fd < 0) return;

        bool last = readBool(fd);  // sysfs_notify only fires on changes
        mOnChange(last);
        pollfd p{fd, POLLERR | POLLPRI, 0};
        while (!mStop) {
            int rc = poll(&p, 1, 200);
            if (rc < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (rc == 0) continue;
            bool now = readBool(fd);
            if (now == last) continue;
            last = now;
            if (now) arm();
            mOnChange(now);
        }
        close(fd);
    }

    std::function<void(bool)> mOnChange;
    std::atomic<bool> mStop{false};
    int mArmFd = -1;
    std::thread mThread;
};

}  // namespace goodix
