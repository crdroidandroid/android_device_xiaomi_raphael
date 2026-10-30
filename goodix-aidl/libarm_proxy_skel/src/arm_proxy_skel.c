#include <android/log.h>
#include <semaphore.h>
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default")))
#define GF_LOG_TAG "[GF_HAL][gf_arm_proxy_imp]"

typedef struct {
    void *pv;
    size_t nLen;
} remote_buf_contract;

typedef union {
    remote_buf_contract buf;
    uint64_t handle;
} remote_arg_contract;

extern sem_t *gf_proxy_get_sem(void);
extern void gf_proxy_set_dsp_result(int32_t result);

static const uint8_t zero_metadata[16];
static const uint64_t scalar_metadata[2] = {
    UINT64_C(0x000000080000000f), 0
};
static const struct {
    char strings[24];
    uint32_t mode;
    uint32_t reserved;
} string_metadata = {
    .strings = "command\0result\0notify",
    .mode = 4,
};

static const uintptr_t proxy_descriptor[8] = {
    (uintptr_t)&proxy_descriptor[1],
    UINT64_C(0x0000000800010000),
    UINT64_C(0x0000000200000000),
    2,
    (uintptr_t)&string_metadata.mode,
    4,
    (uintptr_t)&string_metadata.mode,
    0,
};

EXPORT const uintptr_t arm_proxy_slim[7] = {
    1,
    (uintptr_t)proxy_descriptor,
    0,
    0,
    (uintptr_t)zero_metadata,
    (uintptr_t)scalar_metadata,
    (uintptr_t)&string_metadata,
};

_Static_assert(sizeof(remote_arg_contract) == 16, "FastRPC remote_arg ABI");
_Static_assert(sizeof(arm_proxy_slim) == 56, "arm_proxy_slim ABI");

EXPORT int32_t arm_proxy_notify(int32_t command, int32_t result)
{
    __android_log_print(ANDROID_LOG_DEBUG, GF_LOG_TAG, "[%s] enter", "arm_proxy_notify");

    switch (command) {
    case 2:
    case 3:
    case 4:
        if (command != 4) {
            gf_proxy_set_dsp_result(result);
            sem_post(gf_proxy_get_sem());
        }
        __android_log_print(ANDROID_LOG_DEBUG, GF_LOG_TAG,
                            "[%s] Received notify from DSP cmd:0x%x result:0x%x, and post sem",
                            "arm_proxy_notify", command, result);
        break;
    case 5:
    case 6:
        if (result == 0) {
            gf_proxy_set_dsp_result(result);
            sem_post(gf_proxy_get_sem());
            break;
        }
        /* fall through */
    default:
        __android_log_print(ANDROID_LOG_ERROR, GF_LOG_TAG,
                            "[%s] Received notify from DSP cmd:0x%x result:0x%x is err, don't post sem",
                            "arm_proxy_notify", command, result);
        break;
    }

    __android_log_print(ANDROID_LOG_DEBUG, GF_LOG_TAG, "[%s] exit", "arm_proxy_notify");
    return 0;
}

EXPORT int32_t arm_proxy_skel_invoke(uint32_t scalars, remote_arg_contract *args)
{
    uint32_t argument_count = ((scalars >> 16) & 0xff) +
                              ((scalars >> 8) & 0xff) +
                              (scalars & 0x0f) +
                              ((scalars >> 4) & 0x0f);

    if (((scalars >> 24) & 0x1f) != 0)
        return (int32_t)UINT32_C(0x80000414);

    if (argument_count < 1 || args[0].buf.nLen < 8)
        return (int32_t)UINT32_C(0x8000040e);

    const int32_t *notification = args[0].buf.pv;
    return arm_proxy_notify(notification[0], notification[1]);
}
