/*
 * Goodix gfraph TA protocol for raphael (Mi 9T Pro / K20 Pro).
 * Written from oss/notes/fp-re/SPEC.md (sections 3 and 10); no vendor code.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>
#include <string.h>

#include <vector>

namespace goodix {

// Payload header (SPEC 3.3): +0 u8 reinit (out), +4 target, +8 command, +0xc result (out).
enum Target : uint32_t { kCore = 1000, kAlgo = 1001, kSensor = 1002 };

struct Cmd {
    Target target;
    uint32_t id;
    uint32_t len;
};

namespace cmd {
// target 1000
constexpr Cmd kSetActiveGroup{kCore, 0, 0x120};
constexpr Cmd kAuthenticate{kCore, 1, 0x28};
constexpr Cmd kPreEnroll{kCore, 2, 0x28};
constexpr Cmd kEnroll{kCore, 3, 0x6c};
constexpr Cmd kPostEnroll{kCore, 4, 0x1c};
constexpr Cmd kGetAuthId{kCore, 5, 0x28};
constexpr Cmd kRemove{kCore, 6, 0x78};
constexpr Cmd kEnumerate{kCore, 7, 0x70};
constexpr Cmd kCancel{kCore, 8, 0x1c};
constexpr Cmd kSaveTemplates{kCore, 9, 0x24};
constexpr Cmd kSetHmacKey{kCore, 10, 0x11c};
constexpr Cmd kAuthFinish{kCore, 12, 0x30};
// target 1001
constexpr Cmd kAlgoInit{kAlgo, 0, 0x28};
constexpr Cmd kEnrollImage{kAlgo, 1, 0x2c};
constexpr Cmd kAuthCpu{kAlgo, 2, 0x84};
constexpr Cmd kKpiDump{kAlgo, 4, 0xa0};
constexpr Cmd kAuthStage1{kAlgo, 5, 0x84};
constexpr Cmd kAuthHvxFast{kAlgo, 6, 0x84};
constexpr Cmd kAuthHvxFinal{kAlgo, 7, 0x84};
// target 1002
constexpr Cmd kSensorInit{kSensor, 0, 0x1c};
constexpr Cmd kDetect{kSensor, 1, 0x2c};
constexpr Cmd kGetConfig{kSensor, 2, 0x160};
constexpr Cmd kCapture{kSensor, 3, 0x28};
constexpr Cmd kGetLogoTimes{kSensor, 7, 0x20};
constexpr Cmd kSleep{kSensor, 8, 0x1c};
constexpr Cmd kWake{kSensor, 9, 0x20};
constexpr Cmd kStopCapture{kSensor, 11, 0x1c};
constexpr Cmd kResetDone{kSensor, 13, 0x1c};
constexpr Cmd kSetExpoLevel{kSensor, 14, 0x1c};
}  // namespace cmd

// Goodix result codes the HAL acts on (SPEC 10.4).
namespace err {
constexpr int kOk = 0;
constexpr int kGeneric = 0x3e8;
constexpr int kOpenTaFailed = 0x3ea;
constexpr int kNotMatch = 0x3f0;
constexpr int kBusy = 0x3f1;
constexpr int kAlgoRetry = 0x3f3;
constexpr int kTeeUnavailable = 0x3f4;
constexpr int kPartial1 = 0x3f5;
constexpr int kDirty1 = 0x3f6;
constexpr int kDeviceOpen = 0x3f8;
constexpr int kDuplicateArea = 0x417;
constexpr int kTaDead = 0x41b;
constexpr int kHwUnavailFirst = 0x421;
constexpr int kHwUnavailLast = 0x423;
constexpr int kPartial2 = 0x426;
constexpr int kFingerUp = 0x448;
constexpr int kDirty2 = 0x44f;
constexpr int kDirty3 = 0x452;
constexpr int kSensorRetry = 0x458;
constexpr int kNotMatch2 = 0x471;
constexpr int kNotMatch3 = 0x472;
constexpr int kNotMatch4 = 0x475;
constexpr int kUiNotReady = 0x477;
constexpr int kDspUnavailable = 0x47f;
constexpr int kDspTimeout = 0x480;
constexpr int kCaptureUiNotReady = 0x482;
constexpr int kDirty4 = 0x48e;
}  // namespace err

// Config block returned by GET_CONFIG (0x140 bytes, owned by the TA).
constexpr uint32_t kConfigLen = 0x140;
constexpr uint32_t kCfgMaxCaptures = 0x20;  // u32: captures per press
constexpr uint32_t kCfgKpiDump = 0x32;      // u8
constexpr uint32_t kCfgCheckUiReady = 0x33; // u8

// hw_auth_token_t as the TA reads and writes it: 69 bytes, packed, type and timestamp big-endian.
struct __attribute__((packed)) HwAuthToken {
    uint8_t version;
    uint64_t challenge;
    uint64_t user_id;
    uint64_t authenticator_id;
    uint32_t authenticator_type;
    uint64_t timestamp;
    uint8_t hmac[32];
};
static_assert(sizeof(HwAuthToken) == 69, "hw_auth_token_t is 69 bytes");

// One TA payload: zeroed buffer of the command's length with the header filled in.
class Payload {
  public:
    explicit Payload(const Cmd& c) : mBuf(c.len, 0) {
        put32(4, c.target);
        put32(8, c.id);
    }

    uint8_t* data() { return mBuf.data(); }
    const uint8_t* data() const { return mBuf.data(); }
    uint32_t size() const { return mBuf.size(); }

    uint32_t target() const { return get32(4); }
    uint32_t id() const { return get32(8); }
    int32_t result() const { return static_cast<int32_t>(get32(0xc)); }
    bool reinitRequested() const { return mBuf[0] != 0; }
    void clearReinit() { mBuf[0] = 0; }
    void clearResult() { put32(0xc, 0); }
    // Reuse one payload for the multi-step authenticate sequence (SPEC 10.4).
    void setCmd(const Cmd& c) {
        put32(4, c.target);
        put32(8, c.id);
    }

    void put8(uint32_t off, uint8_t v) { mBuf.at(off) = v; }
    void put32(uint32_t off, uint32_t v) { put(off, &v, 4); }
    void put64(uint32_t off, uint64_t v) { put(off, &v, 8); }
    void put(uint32_t off, const void* src, uint32_t n) {
        if (off + n <= mBuf.size()) memcpy(&mBuf[off], src, n);
    }
    uint8_t get8(uint32_t off) const { return mBuf.at(off); }
    uint16_t get16(uint32_t off) const { return get<uint16_t>(off); }
    uint32_t get32(uint32_t off) const { return get<uint32_t>(off); }
    uint64_t get64(uint32_t off) const { return get<uint64_t>(off); }
    void get(uint32_t off, void* dst, uint32_t n) const {
        if (off + n <= mBuf.size()) memcpy(dst, &mBuf[off], n);
    }

  private:
    template <typename T>
    T get(uint32_t off) const {
        T v{};
        get(off, &v, sizeof(T));
        return v;
    }
    std::vector<uint8_t> mBuf;
};

// /dev/goodix_fp ioctls (magic 'g', SPEC 6).
namespace ioc {
constexpr unsigned long kInit = 0x80016700;
constexpr unsigned long kReset = 0x6702;
constexpr unsigned long kEnableIrq = 0x6703;
constexpr unsigned long kDisableIrq = 0x6704;
constexpr unsigned long kEnableSpiClk = 0x40046705;
constexpr unsigned long kDisableSpiClk = 0x6706;
constexpr unsigned long kEnablePower = 0x6707;
}  // namespace ioc

}  // namespace goodix
