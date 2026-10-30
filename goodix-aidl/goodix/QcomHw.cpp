// SPDX-License-Identifier: Apache-2.0
#include "QcomHw.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <dlfcn.h>

#include "Log.h"

#define TAG "QcomHw"

namespace goodix {
namespace {

// QSEECom's 32-bit ion-info ABI. Only the first two entries are used:
// [0] patches the payload physical address, [1] the carveout physical address.
struct QseeIonFdData {
    int32_t fd;
    uint32_t cmd_buf_offset;
};

struct QseeIonFdInfo {
    QseeIonFdData data[4];
};
static_assert(sizeof(QseeIonFdData) == 8, "QSEECom ion fd entry is 8 bytes");
static_assert(sizeof(QseeIonFdInfo) == 32, "QSEECom ion fd info is 32 bytes");

// SPEC 3.1: 0x40-byte send == response header.
struct QseeHeader {
    uint32_t payload_pa;
    uint32_t payload_len;
    uint32_t sequence;
    uint32_t reserved0;
    uint64_t timestamp_ms;
    uint32_t reserved1;
    uint32_t ta_status;
    uint32_t carveout_pa;
    uint32_t carveout_len;
    uint8_t pad[24];
} __attribute__((packed));

static_assert(sizeof(QseeHeader) == 0x40, "QSEECom header must stay 0x40 bytes");

constexpr uint32_t kPayloadLen = 2 * 1024 * 1024;  // SPEC 10.1
constexpr uint32_t kCarveoutLen = 4 * 1024 * 1024; // SPEC 3.2

// msm-5.4 heap ids as exported by our 6.12 ion-compat driver.
constexpr uint32_t kIonQsecomHeap = 1u << 7;      // payload / TA heap
constexpr uint32_t kIonLegacyQsecomHeap = 1u << 27;
constexpr uint32_t kIonSpssHeap = 1u << 14;
constexpr uint32_t kIonFlagCpCdsp = 0x20000000;

// The modern ION ABI implemented by drivers/dma-buf/ion-compat in our kernel.
struct IonNewAllocationData {
    uint64_t len;
    uint32_t heap_id_mask;
    uint32_t flags;
    uint32_t fd;
    uint32_t unused;
};
#define ION_IOC_MAGIC 'I'
#define ION_IOC_NEW_ALLOC _IOWR(ION_IOC_MAGIC, 0, struct IonNewAllocationData)

}  // namespace

QcomHw::QcomHw(std::string systemHeap, std::string spssHeap)
    : mSystemHeap(std::move(systemHeap)), mSpssHeap(std::move(spssHeap)) {
    if (const char* env = getenv("GOODIX_PAYLOAD_HEAP"); env && *env) {
        mSystemHeap = env;
    } else if (const char* env = getenv("GOODIX_SYSTEM_HEAP"); env && *env) {
        mSystemHeap = env;
    }
    if (const char* env = getenv("GOODIX_SPSS_HEAP"); env && *env) mSpssHeap = env;
    loadQsee();
}

QcomHw::~QcomHw() {
    taStop();
    unloadHvx();
    if (mDevFd >= 0) {
        close(mDevFd);
        mDevFd = -1;
    }
    if (mQseeLib) {
        dlclose(mQseeLib);
        mQseeLib = nullptr;
    }
}

int QcomHw::loadQsee() {
    if (mQseeLib) return 0;
    mQseeLib = dlopen("libQSEEComAPI.so", RTLD_NOW | RTLD_LOCAL);
    if (!mQseeLib) {
        GFLOG(ERROR, "dlopen libQSEEComAPI.so failed: %s", dlerror());
        return -1;
    }
    mStartApp = reinterpret_cast<StartAppFn>(dlsym(mQseeLib, "QSEECom_start_app"));
    mShutdownApp = reinterpret_cast<ShutdownAppFn>(dlsym(mQseeLib, "QSEECom_shutdown_app"));
    mSendModifiedCmd =
        reinterpret_cast<SendModifiedCmdFn>(dlsym(mQseeLib, "QSEECom_send_modified_cmd"));
    mSendCmd = reinterpret_cast<SendCmdFn>(dlsym(mQseeLib, "QSEECom_send_cmd"));
    if (!mStartApp || !mShutdownApp || !mSendModifiedCmd || !mSendCmd) {
        GFLOG(ERROR, "libQSEEComAPI.so is missing a required symbol");
        dlclose(mQseeLib);
        mQseeLib = nullptr;
        return -1;
    }
    return 0;
}

int QcomHw::loadHvx() {
    if (mHvxLib) return 0;
    mHvxLib = dlopen("libhvx_proxy_stub.so", RTLD_NOW | RTLD_LOCAL);
    if (!mHvxLib) {
        GFLOG(ERROR, "dlopen libhvx_proxy_stub.so failed: %s", dlerror());
        return -1;
    }
    mDspInit = reinterpret_cast<DspInitFn>(dlsym(mHvxLib, "gf_proxy_dsp_init"));
    mDspDeinit = reinterpret_cast<DspDeinitFn>(dlsym(mHvxLib, "gf_proxy_dsp_deinit"));
    mDspSetHigh = reinterpret_cast<SetHighFn>(dlsym(mHvxLib, "gf_proxy_set_high_dsp_freq"));
    mDspSetNormal = reinterpret_cast<SetNormalFn>(dlsym(mHvxLib, "gf_proxy_set_normal_dsp_freq"));
    mDspSend = reinterpret_cast<SendToDspFn>(dlsym(mHvxLib, "gf_proxy_send_cmd_to_dsp"));
    auto getSem = reinterpret_cast<GetSemFn>(dlsym(mHvxLib, "gf_proxy_get_sem"));
    mDspSem = getSem ? getSem() : nullptr;
    if (!mDspInit || !mDspDeinit || !mDspSetHigh || !mDspSetNormal || !mDspSend || !mDspSem) {
        GFLOG(ERROR, "libhvx_proxy_stub.so is missing a required symbol");
        unloadHvx();
        return -1;
    }
    return 0;
}

void QcomHw::unloadHvx() {
    if (mDspReady && mDspDeinit) mDspDeinit();
    mDspReady = false;
    mDspSem = nullptr;
    mDspInit = nullptr;
    mDspDeinit = nullptr;
    mDspSetHigh = nullptr;
    mDspSetNormal = nullptr;
    mDspSend = nullptr;
    if (mHvxLib) {
        dlclose(mHvxLib);
        mHvxLib = nullptr;
    }
}

int QcomHw::openDevice() {
    for (int attempt = 0; attempt < 10; ++attempt) {
        mDevFd = open("/dev/goodix_fp", O_RDWR | O_CLOEXEC);
        if (mDevFd >= 0) {
            GFLOG(INFO, "/dev/goodix_fp opened after %d attempt(s)", attempt + 1);
            return 0;
        }
        usleep(200 * 1000);
    }
    GFLOG(ERROR, "open /dev/goodix_fp failed: %s", strerror(errno));
    return -1;
}

int QcomHw::ioctl(unsigned long request, void* arg) {
    if (mDevFd < 0) return -1;
    return ::ioctl(mDevFd, request, arg);
}

int QcomHw::allocDma(const std::string& heap, size_t len, bool map, Buf* out) {
    // DMA-BUF heap nodes are read-only (0444); allocation goes through ioctl.
    int heapFd = open(heap.c_str(), O_RDONLY | O_CLOEXEC);
    if (heapFd < 0) {
        GFLOG(ERROR, "open %s failed: %s", heap.c_str(), strerror(errno));
        return -1;
    }

    dma_heap_allocation_data data = {};
    data.len = len;
    data.fd_flags = O_RDWR | O_CLOEXEC;
    data.heap_flags = 0;
    if (::ioctl(heapFd, DMA_HEAP_IOCTL_ALLOC, &data) != 0) {
        GFLOG(ERROR, "%s alloc %zu failed: %s", heap.c_str(), len, strerror(errno));
        close(heapFd);
        return -1;
    }
    close(heapFd);

    out->fd = static_cast<int>(data.fd);
    out->len = len;
    out->map = nullptr;
    if (map) {
        void* p = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, out->fd, 0);
        if (p == MAP_FAILED) {
            GFLOG(ERROR, "mmap %s buffer failed: %s", heap.c_str(), strerror(errno));
            close(out->fd);
            out->fd = -1;
            out->len = 0;
            return -1;
        }
        out->map = static_cast<uint8_t*>(p);
    }
    GFLOG(DEBUG, "%s: fd=%d len=%zu map=%p", heap.c_str(), out->fd, out->len,
          static_cast<void*>(out->map));
    return 0;
}

// Our kernel's ion-compat driver implements the modern ION NEW_ALLOC ioctl.
// Calling it directly keeps us on the kernel ABI and avoids libion.so.
int QcomHw::allocIon(uint32_t heapMask, uint32_t flags, size_t len, bool map, Buf* out) {
    // The HAL sepolicy grants read/open/ioctl on ion_device, not write; the
    // allocation ioctl itself is all we need.
    int ionFd = open("/dev/ion", O_RDONLY | O_CLOEXEC);
    if (ionFd < 0) {
        GFLOG(DEBUG, "open /dev/ion failed: %s", strerror(errno));
        return -1;
    }

    IonNewAllocationData data = {};
    data.len = len;
    data.heap_id_mask = heapMask;
    data.flags = flags;
    if (::ioctl(ionFd, ION_IOC_NEW_ALLOC, &data) != 0) {
        GFLOG(DEBUG, "/dev/ion alloc mask=0x%x flags=0x%x len=%zu failed: %s", heapMask,
              flags, len, strerror(errno));
        close(ionFd);
        return -1;
    }
    close(ionFd);

    out->fd = static_cast<int>(data.fd);
    out->len = len;
    out->map = nullptr;
    if (map) {
        void* p = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, out->fd, 0);
        if (p == MAP_FAILED) {
            GFLOG(DEBUG, "/dev/ion mmap mask=0x%x failed: %s", heapMask, strerror(errno));
            close(out->fd);
            out->fd = -1;
            out->len = 0;
            return -1;
        }
        out->map = static_cast<uint8_t*>(p);
    }
    GFLOG(DEBUG, "/dev/ion: mask=0x%x flags=0x%x fd=%d len=%zu map=%p", heapMask, flags,
          out->fd, out->len, static_cast<void*>(out->map));
    return 0;
}

void QcomHw::release(Buf* buf) {
    if (buf->map) {
        munmap(buf->map, buf->len);
        buf->map = nullptr;
    }
    if (buf->fd >= 0) {
        close(buf->fd);
        buf->fd = -1;
    }
    buf->len = 0;
}

int QcomHw::syncBuf(const Buf& buf, bool start) {
    if (buf.fd < 0 || !buf.map) return 0;
    dma_buf_sync sync = {};
    sync.flags = (start ? DMA_BUF_SYNC_START : DMA_BUF_SYNC_END) | DMA_BUF_SYNC_RW;
    if (::ioctl(buf.fd, DMA_BUF_IOCTL_SYNC, &sync) != 0) {
        if (errno != ENOTTY) {
            GFLOG(DEBUG, "DMA_BUF_IOCTL_SYNC(%d) failed: %s", start, strerror(errno));
            return -1;
        }
    }
    return 0;
}

int QcomHw::taStart() {
    if (mQseeHandle) return 0;
    if (loadQsee() != 0) return 0x3f4;

    int rc = mStartApp(&mQseeHandle, "/vendor/firmware_mnt/image", "gfraph", 0x1000);
    if (rc != 0) {
        GFLOG(ERROR, "QSEECom_start_app(gfraph) failed: %d", rc);
        mQseeHandle = nullptr;
        return 0x3ea;
    }
    mSequence = 0;

    if (mPayload.fd < 0) {
        // SPEC 10.8: the 6.12 ion-compat aliases the old heap 27 to QSEECOM
        // (heap 7). Use our kernel's heap directly, with a DMA-BUF fallback.
        int rcAlloc = allocIon(kIonQsecomHeap, 0, kPayloadLen, true, &mPayload);
        if (rcAlloc != 0) {
            rcAlloc = allocIon(kIonLegacyQsecomHeap, 0, kPayloadLen, true, &mPayload);
        }
        if (rcAlloc != 0) {
            rcAlloc = allocDma(mSystemHeap, kPayloadLen, true, &mPayload);
        }
        if (rcAlloc != 0) {
            GFLOG(ERROR, "payload buffer allocation failed");
            mShutdownApp(&mQseeHandle);
            mQseeHandle = nullptr;
            return 0x3f4;
        }
    }
    GFLOG(INFO, "gfraph started, payload fd=%d", mPayload.fd);
    return 0;
}

int QcomHw::keymasterHmac(uint8_t reply[256]) {
    if (!mSendCmd) return 0x3f4;

    void* handle = nullptr;
    int rc = mStartApp(&handle, "/vendor/firmware_mnt/image", "keymaster64", 0x1000);
    if (rc != 0) {
        GFLOG(ERROR, "QSEECom_start_app(keymaster64) failed: %d", rc);
        return 0x3f4;
    }

    struct {
        uint32_t command;
        uint32_t size;
    } request = {0x205, 2};
    memset(reply, 0, 256);
    rc = mSendCmd(handle, &request, sizeof(request), reply, 256);
    mShutdownApp(&handle);
    if (rc != 0) {
        GFLOG(ERROR, "keymaster HMAC command failed: %d", rc);
        return 0x3f4;
    }

    uint32_t status = 0;
    memcpy(&status, reply, sizeof(status));
    GFLOG(INFO, "keymaster HMAC status=0x%x first=%02x%02x%02x%02x", status, reply[0],
          reply[1], reply[2], reply[3]);
    if (status != 0) {
        GFLOG(ERROR, "keymaster HMAC status 0x%x", status);
        return static_cast<int>(status);
    }
    return 0;
}

int QcomHw::carveoutInit() {
    if (mCarveout.fd >= 0) return 0;

    // The fingerprint carveout is the msm-5.4 "spss" HYP_CMA region
    // (heap 14, ION_FLAG_CP_CDSP), which our 6.12 ion-compat driver
    // hyp-assigns to VMID_CP_CDSP. Try it first: that is the path the
    // current kernel actually exposes.
    if (allocIon(kIonSpssHeap, kIonFlagCpCdsp, kCarveoutLen, false, &mCarveout) == 0) {
        GFLOG(INFO, "carveout: /dev/ion heap 14 fd=%d len=%zu", mCarveout.fd,
              mCarveout.len);
        return 0;
    }

    // Forward-looking path: a dedicated CDSP DMA-BUF heap, if the kernel
    // later exports the same region that way. The name may differ per
    // revision; GOODIX_SPSS_HEAP overrides the first candidate.
    const std::string candidates[] = {
        mSpssHeap,
        "/dev/dma_heap/qcom,spss",
        "/dev/dma_heap/spss",
        "/dev/dma_heap/qcom,cdsp",
    };
    for (const std::string& heap : candidates) {
        if (allocDma(heap, kCarveoutLen, false, &mCarveout) == 0) {
            GFLOG(INFO, "carveout: %s fd=%d len=%zu", heap.c_str(), mCarveout.fd,
                  mCarveout.len);
            return 0;
        }
    }
    GFLOG(ERROR, "no CDSP carveout allocator found (ion heap 14 and DMA-BUF heaps failed)");
    return 0x3f4;
}

int QcomHw::taSend(uint8_t* payload, uint32_t len) {
    if (!mQseeHandle || mPayload.fd < 0 || !mPayload.map) return 0x3f4;
    if (payload == nullptr || len > mPayload.len) return 0x3f4;

    syncBuf(mPayload, true);
    memcpy(mPayload.map, payload, len);
    syncBuf(mPayload, false);

    QseeHeader header = {};
    header.payload_len = len;
    header.sequence = ++mSequence;
    header.carveout_len = static_cast<uint32_t>(mCarveout.len);

    struct timeval tv = {};
    gettimeofday(&tv, nullptr);
    struct tm local = {};
    localtime_r(&tv.tv_sec, &local);
    header.timestamp_ms = (static_cast<uint64_t>(local.tm_hour) * 3600 +
                           static_cast<uint64_t>(local.tm_min) * 60 +
                           static_cast<uint64_t>(local.tm_sec)) *
                              1000 +
                          static_cast<uint64_t>(tv.tv_usec / 1000);

    QseeIonFdInfo ifd = {};
    ifd.data[0].fd = mPayload.fd;
    ifd.data[0].cmd_buf_offset = 0;
    ifd.data[1].fd = mCarveout.fd;
    ifd.data[1].cmd_buf_offset = 0x20;

    int rc = mSendModifiedCmd(mQseeHandle, &header, sizeof(header), &header, sizeof(header),
                              &ifd);
    if (rc != 0) {
        GFLOG(ERROR, "QSEECom_send_modified_cmd failed: %d", rc);
        return 0x41b;
    }

    syncBuf(mPayload, true);
    memcpy(payload, mPayload.map, len);
    syncBuf(mPayload, false);

    uint32_t target = 0;
    uint32_t command = 0;
    int32_t result = 0;
    memcpy(&target, payload + 4, sizeof(target));
    memcpy(&command, payload + 8, sizeof(command));
    memcpy(&result, payload + 0xc, sizeof(result));
    GFLOG(DEBUG, "ta %u/%u len=%u status=0x%x result=0x%x", target, command, len,
          header.ta_status, static_cast<uint32_t>(result));
    return static_cast<int>(header.ta_status);
}

void QcomHw::taStop() {
    if (mDspReady) {
        if (mDspDeinit) mDspDeinit();
        mDspReady = false;
    }
    if (mQseeHandle && mShutdownApp) {
        mShutdownApp(&mQseeHandle);
        mQseeHandle = nullptr;
    }
    release(&mPayload);
    release(&mCarveout);
    mSequence = 0;
}

int QcomHw::dspInit() {
    if (mCarveout.fd < 0) {
        GFLOG(ERROR, "dspInit without a carveout buffer");
        return -1;
    }
    if (loadHvx() != 0) return -1;
    int rc = mDspInit(mCarveout.fd, static_cast<int>(mCarveout.len));
    if (rc != 0) {
        GFLOG(ERROR, "gf_proxy_dsp_init failed: %d", rc);
        return rc;
    }
    mDspReady = true;
    return 0;
}

int QcomHw::dspSetHighClock() {
    if (!mDspSetHigh) return -1;
    return mDspSetHigh(0, 1000, 0);
}

int QcomHw::dspSetNormalClock() {
    if (!mDspSetNormal) return -1;
    return mDspSetNormal();
}

void QcomHw::dspClearNotify() {
    if (!mDspSem) return;
    auto* sem = static_cast<sem_t*>(mDspSem);
    while (sem_trywait(sem) == 0) {
    }
}

int QcomHw::dspSendCmd(uint32_t proxyCmd) {
    if (!mDspSend) return -1;
    return mDspSend(proxyCmd);
}

int QcomHw::dspWaitNotify(int timeoutMs) {
    if (!mDspSem) return -1;
    auto* sem = static_cast<sem_t*>(mDspSem);
    if (timeoutMs <= 0) return sem_trywait(sem) == 0 ? 0 : -1;

    struct timespec deadline = {};
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += timeoutMs / 1000;
    deadline.tv_nsec += static_cast<long>(timeoutMs % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }
    for (;;) {
        if (sem_timedwait(sem, &deadline) == 0) return 0;
        if (errno != EINTR) return -1;
    }
}

}  // namespace goodix
