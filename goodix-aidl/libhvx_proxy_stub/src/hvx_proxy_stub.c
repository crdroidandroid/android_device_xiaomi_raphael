#include <android/log.h>
#include <semaphore.h>
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default")))
#define TAG "[GF_HAL][gf_proxy_main]"
#define URI "file:///libproxy_skel.so?proxy_skel_handle_invoke&_modver=1.0&_dom=cdsp"

typedef uint64_t remote_handle64;
typedef struct {
    void *pv;
    size_t nLen;
} remote_buf;
typedef union {
    remote_buf buf;
    uint64_t handle;
} remote_arg;

extern int remote_handle64_open(const char *uri, remote_handle64 *handle);
extern int remote_handle64_close(remote_handle64 handle);
extern int remote_handle64_invoke(remote_handle64 handle, uint32_t scalars, remote_arg *args);
extern int remote_register_dma_handle_attr(int fd, int length, uint32_t attr);
extern int remote_register_dma_handle(int fd, int length);
extern const uintptr_t proxy_slim[7];

#if defined(__ANDROID__)
__asm__(".symver remote_handle64_open,remote_handle64_open@SDSPRPC");
__asm__(".symver remote_handle64_close,remote_handle64_close@SDSPRPC");
__asm__(".symver remote_handle64_invoke,remote_handle64_invoke@SDSPRPC");
__asm__(".symver remote_register_dma_handle,remote_register_dma_handle@SDSPRPC");
__asm__(".symver remote_register_dma_handle_attr,remote_register_dma_handle_attr@SDSPRPC");
#endif

static remote_handle64 g_handle;
static sem_t g_sem;
static int32_t g_dsp_result;

EXPORT int proxy_mapunmap_phys(remote_handle64 handle, uint32_t operation,
                               int fd, uint32_t offset, uint32_t length);

static int map_ion_buffer(int fd, int length)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter",
                        "gf_proxy_map_ion_buf");
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] fd:%d, size:%d",
                        "gf_proxy_map_ion_buf", fd, length);
    int ret = remote_register_dma_handle_attr(fd, length, 0x10);
    if (ret != 0) {
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] Error!!:remote_register_dma_handle_attr for fd:%d failed, returned nErr:%d\n",
                            "gf_proxy_map_ion_buf", fd, ret);
        return ret;
    }
    ret = proxy_mapunmap_phys(g_handle, 5, fd, 0, (uint32_t)length);
    if (ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] Error!!:send physbuffer for fd:%d and size:%d failed, returned nErr:%d",
                            "gf_proxy_map_ion_buf", fd, length, ret);
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter",
                        "gf_proxy_map_ion_buf");
    return ret;
}

EXPORT int proxy_open(const char *uri, remote_handle64 *handle)
{
    return remote_handle64_open(uri, handle);
}

EXPORT int proxy_close(remote_handle64 handle)
{
    return remote_handle64_close(handle);
}

EXPORT int proxy_init(remote_handle64 handle)
{
    return remote_handle64_invoke(handle, UINT32_C(0x02000000), NULL);
}

EXPORT int proxy_deinit(remote_handle64 handle)
{
    return remote_handle64_invoke(handle, UINT32_C(0x05000000), NULL);
}

EXPORT int proxy_send_command(remote_handle64 handle, uint32_t command)
{
    remote_arg arg = {.buf = {&command, sizeof(command)}};
    return remote_handle64_invoke(handle, UINT32_C(0x03010000), &arg);
}

EXPORT int proxy_hap_disable_clocks(remote_handle64 handle)
{
    return remote_handle64_invoke(handle, UINT32_C(0x06000000), NULL);
}

EXPORT int proxy_hap_set_clocks(remote_handle64 handle, uint32_t a,
                                uint32_t b, uint32_t c)
{
    uint32_t clocks[3] = {a, b, c};
    remote_arg arg = {.buf = {clocks, sizeof(clocks)}};
    return remote_handle64_invoke(handle, UINT32_C(0x07010000), &arg);
}

EXPORT int proxy_mapunmap_phys(remote_handle64 handle, uint32_t operation,
                               int fd, uint32_t offset, uint32_t length)
{
    int32_t op = (int32_t)operation;
    remote_arg args[2] = {
        {.buf = {&op, sizeof(op)}},
        {.handle = ((uint64_t)offset << 32) | (uint32_t)fd},
    };
    int ret = remote_register_dma_handle(fd, (int)length);
    if (ret != 0)
        return (int32_t)UINT32_C(0x8000040e);
    return remote_handle64_invoke(handle, UINT32_C(0x04010010), args);
}

EXPORT int proxy_skel_handle_invoke(remote_handle64 handle, uint32_t scalars,
                                    remote_arg *args)
{
    return remote_handle64_invoke(handle, scalars, args);
}

EXPORT int gf_proxy_open_handle(void)
{
    if (g_handle != 0)
        return 0;
    int ret = proxy_open(URI, &g_handle);
    if (ret != 0) {
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] open handle fail, ret:%d",
                            "gf_proxy_open_handle", ret);
    } else {
        __android_log_print(ANDROID_LOG_DEBUG, TAG,
                            "[%s] open handle:%lld success",
                            "gf_proxy_open_handle", (long long)g_handle);
    }
    return ret;
}

EXPORT int gf_proxy_close_handle(void)
{
    if (g_handle == 0)
        return 0;
    int ret = proxy_close(g_handle);
    if (ret == 0)
        __android_log_print(ANDROID_LOG_DEBUG, TAG,
                            "[%s] close handle:%lld success",
                            "gf_proxy_close_handle", (long long)g_handle);
    else
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] close handle:%lld fail, ret:%d",
                            "gf_proxy_close_handle", (long long)g_handle, ret);
    g_handle = 0;
    return ret;
}

EXPORT sem_t *gf_proxy_get_sem(void)
{
    return &g_sem;
}

EXPORT int32_t gf_proxy_get_dsp_result(void)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] dsp result:0x%x",
                        "gf_proxy_get_dsp_result", g_dsp_result);
    return g_dsp_result;
}

EXPORT void gf_proxy_set_dsp_result(int32_t result)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter",
                        "gf_proxy_set_dsp_result");
    g_dsp_result = result;
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit",
                        "gf_proxy_set_dsp_result");
}

EXPORT int gf_proxy_set_high_dsp_freq(uint32_t a, uint32_t b, uint32_t c)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter",
                        "gf_proxy_set_high_dsp_freq");
    int ret = proxy_hap_set_clocks(g_handle, a, b, c);
    if (ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] set high dsp frequency fail, ret:0x%x",
                            "gf_proxy_set_high_dsp_freq", ret);
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit",
                        "gf_proxy_set_high_dsp_freq");
    return ret;
}

EXPORT int gf_proxy_set_normal_dsp_freq(void)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter",
                        "gf_proxy_set_normal_dsp_freq");
    int ret = proxy_hap_disable_clocks(g_handle);
    if (ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] set normal dsp frequency, ret:0x%x",
                            "gf_proxy_set_normal_dsp_freq", ret);
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit",
                        "gf_proxy_set_normal_dsp_freq");
    return ret;
}

EXPORT int gf_proxy_send_cmd_to_dsp(uint32_t command)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter",
                        "gf_proxy_send_cmd_to_dsp");
    int retry = 0;
    int ret;
    do {
        ret = proxy_send_command(g_handle, command);
        if (ret == 0)
            break;
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] send_command failed for cmd type:%d, times:%d, ret:0x%x",
                            "gf_proxy_send_cmd_to_dsp", command, retry, ret);
    } while (retry++ == 0);
    if (ret == 0)
        __android_log_print(ANDROID_LOG_DEBUG, TAG,
                            "[%s] send_command success for cmd type:%d, times:%d",
                            "gf_proxy_send_cmd_to_dsp", command, retry);
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit",
                        "gf_proxy_send_cmd_to_dsp");
    return ret;
}

EXPORT int gf_proxy_dsp_init(int fd, int length)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter", "gf_proxy_dsp_init");
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter", "gf_proxy_sem_init");
    if (sem_init(&g_sem, 0, 0) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "[%s] init semaphore failed, ret=%d",
                            "gf_proxy_sem_init", -1);
        __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit", "gf_proxy_sem_init");
        __android_log_print(ANDROID_LOG_ERROR, TAG, "[%s] init sem fail, ret=%d",
                            "gf_proxy_dsp_init", -1);
        return -1;
    }
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit", "gf_proxy_sem_init");
    int ret = gf_proxy_open_handle();
    if (ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG, "[%s] failed to open handle, ret=%d",
                            "gf_proxy_dsp_init", ret);
    if (ret == 0) {
        ret = proxy_init(g_handle);
        if (ret != 0)
            __android_log_print(ANDROID_LOG_ERROR, TAG,
                                "[%s] failed to create Proxy PD, ret=%d",
                                "gf_proxy_dsp_init", ret);
    }
    if (ret == 0) {
        ret = map_ion_buffer(fd, length);
        if (ret != 0)
            __android_log_print(ANDROID_LOG_ERROR, TAG,
                                "[%s] failed to map ion buf, ret=%d",
                                "gf_proxy_dsp_init", ret);
    }
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit", "gf_proxy_dsp_init");
    return ret;
}

EXPORT int gf_proxy_dsp_reinit(int fd, int length)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter", "gf_proxy_dsp_reinit");
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter", "gf_proxy_sem_init");
    if (sem_init(&g_sem, 0, 0) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "[%s] init semaphore failed, ret=%d",
                            "gf_proxy_sem_init", -1);
        __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit", "gf_proxy_sem_init");
        __android_log_print(ANDROID_LOG_ERROR, TAG, "[%s] init sem fail, ret=%d",
                            "gf_proxy_dsp_reinit", -1);
        return -1;
    }
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit", "gf_proxy_sem_init");
    int deinit_ret = proxy_deinit(g_handle);
    if (deinit_ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] failed to deinit Proxy PD, ret=%d",
                            "gf_proxy_dsp_reinit", deinit_ret);
    gf_proxy_close_handle();
    int ret = gf_proxy_open_handle();
    if (ret != 0) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "[%s] failed to open handle, ret=%d",
                            "gf_proxy_dsp_reinit", ret);
        ret = gf_proxy_open_handle();
        if (ret != 0)
            __android_log_print(ANDROID_LOG_ERROR, TAG,
                                "[%s] failed to open handle, ret=%d",
                                "gf_proxy_dsp_reinit", ret);
    }
    if (ret == 0)
        ret = proxy_init(g_handle);
    if (ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] reinit to Proxy PD, ret=%d",
                            "gf_proxy_dsp_reinit", ret);
    if (ret == 0) {
        ret = map_ion_buffer(fd, length);
        if (ret != 0)
            __android_log_print(ANDROID_LOG_ERROR, TAG,
                                "[%s] failed to map ion buf, ret=%d",
                                "gf_proxy_dsp_reinit", ret);
    }
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit", "gf_proxy_dsp_reinit");
    return ret;
}

EXPORT int gf_proxy_dsp_deinit(void)
{
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] enter", "gf_proxy_dsp_deinit");
    sem_destroy(&g_sem);
    int ret = proxy_deinit(g_handle);
    if (ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] failed to deinit Proxy PD, ret=%d",
                            "gf_proxy_dsp_deinit", ret);
    ret = gf_proxy_close_handle();
    if (ret != 0)
        __android_log_print(ANDROID_LOG_ERROR, TAG,
                            "[%s] failed to close handle, ret=%d",
                            "gf_proxy_dsp_deinit", ret);
    __android_log_print(ANDROID_LOG_DEBUG, TAG, "[%s] exit", "gf_proxy_dsp_deinit");
    return ret;
}
