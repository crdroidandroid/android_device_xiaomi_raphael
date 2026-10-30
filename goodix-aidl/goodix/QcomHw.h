/*
 * Qualcomm hardware behind the Goodix core: /dev/goodix_fp, QSEECom, DMA-BUF
 * heaps and the CDSP HVX proxy.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>

#include <string>

#include "Hw.h"

namespace goodix {

// Device implementation of Hw. Buffers come from our kernel's /dev/ion
// (ion-compat NEW_ALLOC) first, with /dev/dma_heap as the forward-looking
// alternative. This is the kernel ABI we ship, not the msm-5.4 libion ABI.
class QcomHw : public Hw {
  public:
    explicit QcomHw(std::string systemHeap = "/dev/dma_heap/system",
                    std::string spssHeap = "/dev/dma_heap/qcom,spss");
    ~QcomHw() override;

    // /dev/goodix_fp
    int openDevice() override;
    int ioctl(unsigned long request, void* arg = nullptr) override;

    // gfraph TA + keymaster HMAC + carveout
    int taStart() override;
    int keymasterHmac(uint8_t reply[256]) override;
    int carveoutInit() override;
    int taSend(uint8_t* payload, uint32_t len) override;
    void taStop() override;

    // CDSP feature extraction through the closed HVX proxy stub
    int dspInit() override;
    int dspSetHighClock() override;
    int dspSetNormalClock() override;
    void dspClearNotify() override;
    int dspSendCmd(uint32_t proxyCmd) override;
    int dspWaitNotify(int timeoutMs) override;

  private:
    struct Buf {
        int fd = -1;
        uint8_t* map = nullptr;
        size_t len = 0;
    };

    int allocDma(const std::string& heap, size_t len, bool map, Buf* out);
    int allocIon(uint32_t heapMask, uint32_t flags, size_t len, bool map, Buf* out);
    void release(Buf* buf);
    int syncBuf(const Buf& buf, bool start);
    int loadQsee();
    int loadHvx();
    void unloadHvx();

    std::string mSystemHeap;
    std::string mSpssHeap;

    int mDevFd = -1;
    Buf mPayload;
    Buf mCarveout;
    bool mDspReady = false;

    void* mQseeLib = nullptr;
    void* mQseeHandle = nullptr;
    void* mHvxLib = nullptr;
    void* mDspSem = nullptr;
    uint32_t mSequence = 0;

    using StartAppFn = int (*)(void**, const char*, const char*, uint32_t);
    using ShutdownAppFn = int (*)(void**);
    using SendModifiedCmdFn = int (*)(void*, void*, uint32_t, void*, uint32_t, void*);
    using SendCmdFn = int (*)(void*, void*, uint32_t, void*, uint32_t);

    StartAppFn mStartApp = nullptr;
    ShutdownAppFn mShutdownApp = nullptr;
    SendModifiedCmdFn mSendModifiedCmd = nullptr;
    SendCmdFn mSendCmd = nullptr;

    using DspInitFn = int (*)(int, int);
    using DspDeinitFn = int (*)(void);
    using GetSemFn = void* (*)(void);
    using SetHighFn = int (*)(uint32_t, uint32_t, uint32_t);
    using SetNormalFn = int (*)(void);
    using SendToDspFn = int (*)(uint32_t);

    DspInitFn mDspInit = nullptr;
    DspDeinitFn mDspDeinit = nullptr;
    SetHighFn mDspSetHigh = nullptr;
    SetNormalFn mDspSetNormal = nullptr;
    SendToDspFn mDspSend = nullptr;
};

}  // namespace goodix
