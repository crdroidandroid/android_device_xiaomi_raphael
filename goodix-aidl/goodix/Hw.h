/*
 * Hardware/TEE boundary of the Goodix core. The device build uses QcomHw (QSEECom, ION,
 * /dev/goodix_fp, the closed libhvx_proxy_stub.so); host tests use a scripted fake.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>

namespace goodix {

class Hw {
  public:
    virtual ~Hw() = default;

    // /dev/goodix_fp
    virtual int openDevice() = 0;
    virtual int ioctl(unsigned long request, void* arg = nullptr) = 0;

    // gfraph TA. taSend returns the TEE status (0 ok), 0x3f4 or 0x41b; the payload is updated in place.
    virtual int taStart() = 0;
    virtual int keymasterHmac(uint8_t reply[256]) = 0;
    virtual int carveoutInit() = 0;
    virtual int taSend(uint8_t* payload, uint32_t len) = 0;
    virtual void taStop() = 0;

    // CDSP feature extraction through libhvx_proxy_stub.so (SPEC 7, 10.3).
    virtual int dspInit() = 0;  // load the stub, register the carveout
    virtual int dspSetHighClock() = 0;
    virtual int dspSetNormalClock() = 0;
    virtual void dspClearNotify() = 0;
    virtual int dspSendCmd(uint32_t proxyCmd) = 0;
    virtual int dspWaitNotify(int timeoutMs) = 0;  // 0 = notified
};

}  // namespace goodix
