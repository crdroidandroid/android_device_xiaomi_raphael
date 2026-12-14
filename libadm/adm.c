/*
 * OSS reimplementation of Qualcomm's libadm ("ADM library v2.7"), the
 * audio data manager the CAF audio HAL dlopens for ULL/NOIRQ "realtime"
 * streams. Behaviour follows the shipped 32-bit blob (nabu/raphael
 * vendor/lib/libadm.so, sha256 6c84f1f8...), same exports and properties.
 *
 * What it does:
 *  - legacy focus (streams without set_config): the HAL mutex-serialises
 *    capture and playback; when both are registered they alternate.
 *  - realtime playback (after set_config): after each write, sleep until the
 *    wall-clock time of the audio written so far, but never long enough to
 *    drain the DSP buffer below vendor.audio.adm.buffering.ms.
 *  - realtime capture: on start/reroute wait for >=2 ms of data, then drop
 *    the backlog (appl_ptr = hw_ptr); phase-align reads to playback writes;
 *    then pace reads at the requested period.
 *  - is_noirq_avail: lists the *NOIRQ* PCMs in /proc/asound/pcm.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#define LOG_TAG "qc_adm"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <cutils/trace.h>
#include <log/log.h>
#include <system/audio.h>
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>

#define NS_PER_S 1000000000LL

struct adm_stream {
    audio_io_handle_t handle;
    struct pcm *pcm;          /* set by adm_set_config: "realtime" stream */
    struct pcm_config cfg;
    struct timespec start;    /* first paced read/write */
    bool started;
    int64_t total_ns;         /* audio duration handed to read/write */
    bool rerouted;
    struct timespec reroute_ts;
    int64_t reroute_ns;       /* time lost to routing changes */
    unsigned int buffering;   /* frames, from vendor.audio.adm.buffering.ms */
};

struct noirq_dev {
    struct noirq_dev *next;
    int card, dev;
    bool dir[2];              /* [0] playback, [1] capture */
};

struct adm {
    pthread_mutex_t lock;     /* also held between legacy request/abandon */
    pthread_cond_t cond;
    audio_io_handle_t owner;  /* legacy focus owner */
    uint8_t state;            /* bit0 input registered, bit1 output */
    bool in_drain;            /* first legacy input focus waits drain_ms */

    struct adm_stream in, out;
    int64_t in_prefill_ns;
    bool in_reprefill;
    long out_last_ns;         /* ns of the write being paced */

    /* playback -> capture phase sync */
    pthread_mutex_t phase_lock;
    pthread_cond_t phase_cond;
    bool phase_synced, in_resync;
    struct timespec last_write;
    int64_t period_sum_ns, period_cnt;

    /* rate-limited "sleep clipped" log */
    struct timespec log_window;
    unsigned int log_cnt, log_max, log_skipped;

    void *perf_lib;
    int (*perf_acq)(int, int, int *, int);
    int (*perf_rel)(int);
    bool perf_held;

    bool debug, noadm, noirq_parsed;
    int drain_ms, buffering_ms;
    struct noirq_dev *noirq;
};

static bool g_trace;
static int g_perf_handle;

#define TRACE_BEGIN(n) do { if (g_trace) ATRACE_BEGIN(n); } while (0)
#define TRACE_END()    do { if (g_trace) ATRACE_END(); } while (0)

static int64_t ts_ns(const struct timespec *t)
{
    return t->tv_sec * NS_PER_S + t->tv_nsec;
}

static int64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return ts_ns(&t);
}

static void sleep_for(int64_t ns)
{
    if (ns <= 0)
        return;
    if (ns > NS_PER_S / 2)
        ns = NS_PER_S / 2;
    struct timespec req = { 0, (long)ns }, rem = { 0, 0 };
    int ret;
    while ((ret = clock_nanosleep(CLOCK_MONOTONIC, 0, &req, &rem)) == EINTR)
        req = rem;
    if (ret)
        ALOGE("sleep_for returned with err %d", ret);
}

/* Read hw_ptr/appl_ptr without changing anything. */
static int sync_ptr(struct pcm *pcm, struct snd_pcm_sync_ptr *sp)
{
    memset(sp, 0, sizeof(*sp));
    sp->flags = SNDRV_PCM_SYNC_PTR_HWSYNC | SNDRV_PCM_SYNC_PTR_APPL |
                SNDRV_PCM_SYNC_PTR_AVAIL_MIN;
    if (pcm_ioctl(pcm, SNDRV_PCM_IOCTL_SYNC_PTR, sp) < 0) {
        ALOGE("Failed sync ptr w/ err %s", strerror(errno));
        return -errno;
    }
    return 0;
}

/* appl_ptr = hw_ptr + frames: drop backlog (capture) or keep only
 * `frames` queued (playback). */
static int adjust_app_ptr(struct pcm *pcm, long frames)
{
    struct snd_pcm_sync_ptr sp;
    int ret = sync_ptr(pcm, &sp);
    if (ret)
        return ret;
    long appl = (long)sp.s.status.hw_ptr + frames;
    if (appl < 0) {
        ALOGE("adjust_app_ptr with frames %ld, new_appl_ptr < 0 .. expected?", frames);
        return -1;
    }
    sp.flags = SNDRV_PCM_SYNC_PTR_AVAIL_MIN;  /* write appl_ptr */
    sp.c.control.appl_ptr = appl;
    if (pcm_ioctl(pcm, SNDRV_PCM_IOCTL_SYNC_PTR, &sp) < 0) {
        ALOGD("Failed to set sync ptr w/ err %s", strerror(errno));
        return -errno;
    }
    unsigned int avail;
    struct timespec ts;
    pcm_get_htimestamp(pcm, &avail, &ts);
    return 0;
}

/* Warn when the app pointer crossed the DSP pointer (xrun-in-waiting). */
static void margin_check(struct pcm *pcm, bool capture, const char *fn)
{
    struct snd_pcm_sync_ptr sp;
    if (sync_ptr(pcm, &sp))
        return;
    long diff = capture ? (long)(sp.s.status.hw_ptr - sp.c.control.appl_ptr)
                        : (long)(sp.c.control.appl_ptr - sp.s.status.hw_ptr);
    if (diff < 0)
        ALOGW("margin check: %s(%s) failed diff %ld", fn, capture ? "c" : "p", diff);
}

static bool platform_supported(void)
{
    static const char *const prefixes[] = {
        "msm", "sdm", "sdc", "qsd", "apq", "qcs", "sm", "talos", "trinket",
        "kona", "holi", "shima", "atoll", "bengal", "lito", "lahaina",
    };
    char plat[PROPERTY_VALUE_MAX];
    property_get("ro.board.platform", plat, "");
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++)
        if (!strncmp(plat, prefixes[i], strlen(prefixes[i])))
            return true;
    return false;
}

static void perf_init(struct adm *a)
{
    char lib[PROPERTY_VALUE_MAX];
    /* the blob defaults noperf to 1: no perf lock unless set to 0 */
    if (property_get_int32("vendor.audio.adm.debug.noperf", 1) >= 1 ||
        property_get("ro.vendor.extension_library", lib, NULL) <= 0)
        return;
    a->perf_lib = dlopen(lib, RTLD_NOW);
    if (!a->perf_lib) {
        ALOGW("perf library not found");
        return;
    }
    a->perf_acq = (int (*)(int, int, int *, int))dlsym(a->perf_lib, "perf_lock_acq");
    a->perf_rel = (int (*)(int))dlsym(a->perf_lib, "perf_lock_rel");
    if (!a->perf_acq || !a->perf_rel) {
        dlclose(a->perf_lib);
        a->perf_lib = NULL;
    }
}

void *adm_init(void)
{
    if (!platform_supported())
        return NULL;
    struct adm *a = calloc(1, sizeof(*a));
    if (!a)
        return NULL;

    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_mutex_init(&a->lock, NULL);
    pthread_cond_init(&a->cond, NULL);
    pthread_mutex_init(&a->phase_lock, NULL);
    pthread_cond_init(&a->phase_cond, &ca);

    a->phase_synced = true;
    perf_init(a);
    a->drain_ms = property_get_int32("vendor.audio.adm.playback.drain.msec", 8);
    if (a->drain_ms <= 0)
        a->drain_ms = 8;
    else if (a->drain_ms > 16)
        a->drain_ms = 16;
    a->debug = property_get_bool("vendor.audio.adm.enable.debug.logs", false);
    g_trace = property_get_bool("vendor.audio.adm.enable.traces", false);
    a->noadm = property_get_bool("vendor.audio.adm.debug.noadm", false);
    a->buffering_ms = property_get_int32("vendor.audio.adm.buffering.ms", 1);
    if (a->buffering_ms < 0)
        a->buffering_ms = 0;
    if (a->buffering_ms > 3) {
        ALOGW("buffering.ms %d clamped to 3", a->buffering_ms);
        a->buffering_ms = 3;
    }
    ALOGI("ADM library v2.7 loaded (oss)");
    return a;
}

void adm_deinit(void *h)
{
    struct adm *a = h;
    if (!a)
        return;
    for (struct noirq_dev *d = a->noirq, *n; d; d = n) {
        n = d->next;
        free(d);
    }
    if (a->perf_lib)
        dlclose(a->perf_lib);
    free(a);
}

void adm_register_output_stream(void *h, audio_io_handle_t handle,
                                audio_output_flags_t flags)
{
    struct adm *a = h;
    const unsigned int ull = AUDIO_OUTPUT_FLAG_FAST | AUDIO_OUTPUT_FLAG_RAW;
    if (!a || (flags & ull) != ull)
        return;
    if (a->debug)
        ALOGD("%s: handle %d flags %x", __func__, handle, flags);
    pthread_mutex_lock(&a->lock);
    a->owner = handle;
    a->out.handle = handle;
    a->state |= 2;
    if (a->perf_lib && !a->perf_held) {
        int args[] = { 0x101 };
        g_perf_handle = a->perf_acq(g_perf_handle, 0, args, 1);
        if (g_perf_handle > 0)
            a->perf_held = true;
        else
            ALOGW("Failed to acquire perf lock");
    }
    pthread_cond_signal(&a->cond);
    pthread_mutex_unlock(&a->lock);
}

void adm_register_input_stream(void *h, audio_io_handle_t handle,
                               audio_input_flags_t flags)
{
    struct adm *a = h;
    if (!a || !(flags & AUDIO_INPUT_FLAG_FAST))
        return;
    if (a->debug)
        ALOGD("%s: handle %d flags %x", __func__, handle, flags);
    pthread_mutex_lock(&a->lock);
    a->owner = handle;
    a->in_drain = true;
    a->in.handle = handle;
    a->state |= 1;
    pthread_cond_signal(&a->cond);
    pthread_mutex_unlock(&a->lock);
}

void adm_deregister_stream(void *h, audio_io_handle_t handle)
{
    struct adm *a = h;
    if (!a || (handle != a->in.handle && handle != a->out.handle))
        return;
    pthread_mutex_lock(&a->lock);
    if (handle == a->in.handle) {
        if (a->debug)
            ALOGD("%s: input stream (%d) de-registered", __func__, handle);
        memset(&a->in, 0, sizeof(a->in));
        a->in_prefill_ns = 0;
        a->in_reprefill = true;
        a->state &= ~1;
    } else {
        if (a->debug)
            ALOGD("%s: output stream (%d) de-registered", __func__, handle);
        memset(&a->out, 0, sizeof(a->out));
        a->out_last_ns = 0;
        a->state &= ~2;
        memset(&a->last_write, 0, sizeof(a->last_write));
        a->period_sum_ns = a->period_cnt = 0;
        if (a->perf_lib && a->perf_held) {
            if (a->perf_rel(g_perf_handle) == 0)
                a->perf_held = false;
            else
                ALOGW("Failed to release perf lock");
        }
    }
    pthread_cond_signal(&a->cond);
    pthread_mutex_unlock(&a->lock);
}

void adm_set_config(void *h, audio_io_handle_t handle, struct pcm *pcm,
                    struct pcm_config *cfg)
{
    struct adm *a = h;
    if (!a || (handle != a->in.handle && handle != a->out.handle))
        return;
    pthread_mutex_lock(&a->lock);
    unsigned int frames = (unsigned int)a->buffering_ms * cfg->rate / 1000;
    if (handle == a->in.handle) {
        a->in.pcm = pcm;
        a->in.cfg = *cfg;
        a->in.total_ns = 0;
        a->in.started = false;
        a->in_prefill_ns = 0;
        a->in_reprefill = true;
        a->in.buffering = frames;
    } else {
        a->out.pcm = pcm;
        a->out.cfg = *cfg;
        a->out.total_ns = 0;
        a->out.started = false;
        a->out_last_ns = 0;
        a->out.buffering = frames;
        memset(&a->last_write, 0, sizeof(a->last_write));
        a->period_sum_ns = a->period_cnt = 0;
        clock_gettime(CLOCK_MONOTONIC, &a->log_window);
        a->log_cnt = 0;
        a->log_max = 10;
        a->log_skipped = 0;
    }
    pthread_mutex_unlock(&a->lock);
}

/* Legacy focus: returns holding a->lock; adm_abandon_focus releases it. */
void adm_request_focus(void *h, audio_io_handle_t handle)
{
    struct adm *a = h;
    if (!a || (handle != a->in.handle && handle != a->out.handle) || a->noadm)
        return;
    TRACE_BEGIN("wait_for_focus_lock");
    pthread_mutex_lock(&a->lock);
    TRACE_END();
    if (a->state != 3)
        return;
    if (handle == a->in.handle && a->in_drain && a->drain_ms) {
        usleep(a->drain_ms * 1000);
        if (a->state != 3)
            return;
    }
    while (a->owner && a->owner != handle) {
        TRACE_BEGIN("wait_for_focus_cond");
        pthread_cond_wait(&a->cond, &a->lock);
        TRACE_END();
        if (a->state != 3)
            return;
    }
}

static int request_in_focus(struct adm *a, long ns)
{
    struct adm_stream *s = &a->in;
    bool first = s->total_ns == 0;
    int ret = 0;

    /* wait until >=2 ms of capture data exists before dropping it */
    bool prefill = (first || a->in_reprefill) && a->in_prefill_ns < 1;
    if (first || a->in_reprefill)
        a->in_reprefill = false;
    if (prefill) {
        struct snd_pcm_sync_ptr sp;
        long avail = 0;
        TRACE_BEGIN("prefill");
        for (int budget = 999; budget >= 0; budget--) {
            if (sync_ptr(s->pcm, &sp)) {
                usleep(100000);
                budget /= 2;
                continue;
            }
            avail = (long)(sp.s.status.hw_ptr - sp.c.control.appl_ptr);
            if (avail >= (long)(s->cfg.rate * 2 / 1000))
                break;
            nanosleep(&(struct timespec){ 0, 100000 }, NULL);
        }
        TRACE_END();
        a->in_prefill_ns = s->cfg.rate ? (int64_t)avail * NS_PER_S / s->cfg.rate : 0;
    }

    /* align the read to the next playback write, shifted by half a period */
    if (a->state == 3 && (first || a->in_resync)) {
        char prop[PROPERTY_VALUE_MAX];
        int64_t shift, half, timeout;
        TRACE_BEGIN("wait_for_sync");
        pthread_mutex_lock(&a->phase_lock);
        /* the property name says ms but the value is ns */
        property_get("vendor.audio.adm.phaseshift.ms", prop, "2000000");
        shift = atoi(prop);
        if (a->period_cnt == 0) {
            half = 2000000;
            timeout = 8000000;
        } else {
            int64_t avg = a->period_sum_ns / a->period_cnt;
            half = avg / 2;
            timeout = avg * 2;
        }
        struct timespec dl;
        clock_gettime(CLOCK_MONOTONIC, &dl);
        dl.tv_nsec += timeout;
        while (dl.tv_nsec >= NS_PER_S) {
            dl.tv_sec++;
            dl.tv_nsec -= NS_PER_S;
        }
        a->phase_synced = false;
        a->in_resync = false;
        while (!a->phase_synced) {
            int err = pthread_cond_timedwait(&a->phase_cond, &a->phase_lock, &dl);
            if (err) {
                if (err == ETIMEDOUT)
                    ALOGE("Timeout waiting for phase sync");
                else
                    ALOGE("failed waiting for phase sync %d", err);
                break;
            }
        }
        pthread_mutex_unlock(&a->phase_lock);
        sleep_for(shift < 0 || shift > half ? half : shift);
        TRACE_END();
    }

    /* start or reroute: drop the backlog so reads return fresh audio */
    if (s->rerouted || first) {
        if (s->rerouted) {
            s->rerouted = false;
            s->reroute_ns += now_ns() - ts_ns(&s->reroute_ts);
        }
        ret = adjust_app_ptr(s->pcm, 0);
        a->in_prefill_ns = 0;
    }

    /* pace reads: sleep until the wall time of the audio read so far */
    int64_t sleep_ns = ns;
    if (!s->started && clock_gettime(CLOCK_MONOTONIC, &s->start) == 0)
        s->started = true;
    if (s->started) {
        s->total_ns += ns;
        sleep_ns = ts_ns(&s->start) + s->total_ns - a->in_prefill_ns +
                   s->reroute_ns - now_ns();
    }
    TRACE_BEGIN("in:sleep_ns");
    sleep_for(sleep_ns);
    TRACE_END();

    margin_check(s->pcm, true, "adm_request_focus_v2_1");
    return ret == -1 ? 0 : ret;
}

static int request_out_focus(struct adm *a, long ns)
{
    struct adm_stream *s = &a->out;
    bool rerouted = s->rerouted;
    bool first = ns > 0 && s->total_ns == 0;
    int ret = 0;

    a->out_last_ns = ns;
    if (rerouted) {
        s->rerouted = false;
        s->reroute_ns += now_ns() - ts_ns(&s->reroute_ts);
    }
    if (first) {
        /* let the DSP consume four periods before trimming the queue */
        struct snd_pcm_sync_ptr sp;
        for (int i = 0; i <= 100; i++) {
            if (!sync_ptr(s->pcm, &sp) &&
                sp.s.status.hw_ptr >= 4UL * s->cfg.period_size)
                break;
            sleep_for(100000);
        }
    }
    if (first || rerouted)
        ret = adjust_app_ptr(s->pcm, s->buffering);
    margin_check(s->pcm, false, "adm_request_focus_v2_1");
    return ret == -1 ? 0 : ret;
}

int adm_request_focus_v2_1(void *h, audio_io_handle_t handle, long ns)
{
    struct adm *a = h;
    if (!a)
        return 0;
    struct adm_stream *s = handle == a->in.handle ? &a->in :
                           handle == a->out.handle ? &a->out : NULL;
    if (!s)
        return 0;
    if (!s->pcm) {
        adm_request_focus(a, handle);
        return 0;
    }
    return s == &a->in ? request_in_focus(a, ns) : request_out_focus(a, ns);
}

void adm_request_focus_v2(void *h, audio_io_handle_t handle, long ns)
{
    adm_request_focus_v2_1(h, handle, ns);
}

static void abandon_out_realtime(struct adm *a)
{
    struct adm_stream *s = &a->out;
    int64_t ns = a->out_last_ns, sleep_ns = ns;
    struct timespec now;

    if (ns > 0 && !s->started && clock_gettime(CLOCK_MONOTONIC, &s->start) == 0)
        s->started = true;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        sleep_ns = ns * 95 / 100 - 16000;
    } else if (s->started) {
        s->total_ns += ns;
        sleep_ns = ts_ns(&s->start) - ts_ns(&now) + s->reroute_ns + s->total_ns;
        struct snd_pcm_sync_ptr sp;
        if (sleep_ns > 0 && !sync_ptr(s->pcm, &sp) && s->cfg.rate) {
            /* never sleep past the point where the queue falls to `buffering` */
            long queued = (long)(sp.c.control.appl_ptr - sp.s.status.hw_ptr);
            int64_t buffered_ns = (int64_t)(queued - (long)s->buffering) * NS_PER_S /
                                  s->cfg.rate;
            if (sleep_ns - buffered_ns > 500000) {
                if (now_ns() - ts_ns(&a->log_window) >= NS_PER_S) {
                    clock_gettime(CLOCK_MONOTONIC, &a->log_window);
                    a->log_cnt = 0;
                }
                if (a->log_cnt < a->log_max) {
                    a->log_cnt++;
                    ALOGD("ns %lld > expected_ns %lld (skipped %u)", (long long)sleep_ns,
                          (long long)buffered_ns, a->log_skipped);
                } else {
                    a->log_skipped++;
                }
                sleep_ns = buffered_ns;
            }
        }
    }
    TRACE_BEGIN("out:sleep_ns");
    sleep_for(sleep_ns);
    TRACE_END();

    /* wake a capture stream waiting for phase sync; track the write period */
    pthread_mutex_lock(&a->phase_lock);
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (!a->phase_synced) {
        ALOGV("phase_sync set");
        a->phase_synced = true;
        pthread_cond_signal(&a->phase_cond);
    }
    if (a->last_write.tv_sec || a->last_write.tv_nsec) {
        a->period_sum_ns += ts_ns(&now) - ts_ns(&a->last_write);
        a->period_cnt++;
    }
    a->last_write = now;
    pthread_mutex_unlock(&a->phase_lock);

    margin_check(s->pcm, false, "adm_abandon_focus");
}

void adm_abandon_focus(void *h, audio_io_handle_t handle)
{
    struct adm *a = h;
    if (!a)
        return;
    if (handle == a->out.handle) {
        if (a->out.pcm) {
            abandon_out_realtime(a);
            return;
        }
    } else if (handle != a->in.handle || a->in.pcm) {
        return;  /* unknown stream, or realtime capture: nothing held */
    }
    if (a->noadm)
        return;  /* legacy request took no lock */
    /* legacy: hand focus to the other registered stream and drop the lock */
    if (handle == a->out.handle) {
        if (a->state & 1)
            a->owner = a->in.handle;
    } else {
        if (a->state & 2)
            a->owner = a->out.handle;
        a->in_drain = false;
    }
    pthread_cond_signal(&a->cond);
    pthread_mutex_unlock(&a->lock);
}

/* /proc/asound/pcm line: "00-17: MM_NOIRQ (*) :  : playback 1 : capture 1" */
static struct noirq_dev *parse_noirq_line(const char *line, int card)
{
    int c, d, n = 0;
    if (sscanf(line, "%d-%d:%n", &c, &d, &n) != 2 || c != card || d < 0)
        return NULL;
    const char *rest = line + n;
    while (*rest == ' ')
        rest++;
    size_t id_len = strcspn(rest, ":");
    if (!memmem(rest, id_len, "NOIRQ", 5))
        return NULL;
    struct noirq_dev *e = calloc(1, sizeof(*e));
    if (!e)
        return NULL;
    e->card = c;
    e->dev = d;
    e->dir[0] = strstr(rest + id_len, "playback") != NULL;
    e->dir[1] = strstr(rest + id_len, "capture") != NULL;
    return e;
}

static void parse_noirq(struct adm *a, FILE *f, int card)
{
    char *line = NULL;
    size_t cap = 0;
    while (getline(&line, &cap, f) != -1) {
        struct noirq_dev *e = parse_noirq_line(line, card);
        if (e) {
            e->next = a->noirq;
            a->noirq = e;
        }
    }
    free(line);
}

bool adm_is_noirq_avail(void *h, int card, int dev, int dir)
{
    struct adm *a = h;
    bool found = false;
    if (!a || dir < 0 || dir > 1)
        return false;
    pthread_mutex_lock(&a->lock);
    if (!a->noirq_parsed) {
        FILE *f = fopen("/proc/asound/pcm", "re");
        if (f) {
            parse_noirq(a, f, card);
            fclose(f);
        } else {
            ALOGE("failed to open /proc/asound/pcm w/ err %s", strerror(errno));
        }
        a->noirq_parsed = true;  /* shortcut: card fixed at first call, like the blob */
    }
    for (struct noirq_dev *e = a->noirq; e && !found; e = e->next)
        found = e->card == card && e->dev == dev && e->dir[dir];
    pthread_mutex_unlock(&a->lock);
    return found;
}

void adm_on_routing_change(void *h, audio_io_handle_t handle)
{
    struct adm *a = h;
    if (!a || (handle != a->in.handle && handle != a->out.handle))
        return;
    pthread_mutex_lock(&a->lock);
    struct adm_stream *s = handle == a->in.handle ? &a->in : &a->out;
    s->rerouted = true;
    clock_gettime(CLOCK_MONOTONIC, &s->reroute_ts);
    if (s == &a->in)
        a->in_resync = true;
    if (s->pcm)
        pcm_ioctl(s->pcm, SNDRV_PCM_IOCTL_RESET);
    pthread_mutex_unlock(&a->lock);
}

#ifdef ADM_SELFTEST
#include <assert.h>
int main(void)
{
    struct adm a = { 0 };
    const char *pcm =
        "00-13: MultiMedia5 (*) :  : playback 1 : capture 1\n"
        "00-14: Listen 1 Audio Service (*) :  : capture 1\n"
        "00-17: MM_NOIRQ (*) :  : playback 1 : capture 1\n"
        "00-33: MM_NOIRQ_2 (*) :  : playback 1\n"
        "01-17: MM_NOIRQ (*) :  : capture 1\n";
    FILE *f = fmemopen((void *)pcm, strlen(pcm), "r");
    parse_noirq(&a, f, 0);
    fclose(f);
    a.noirq_parsed = true;
    pthread_mutex_init(&a.lock, NULL);
    assert(adm_is_noirq_avail(&a, 0, 17, 0) && adm_is_noirq_avail(&a, 0, 17, 1));
    assert(adm_is_noirq_avail(&a, 0, 33, 0) && !adm_is_noirq_avail(&a, 0, 33, 1));
    assert(!adm_is_noirq_avail(&a, 0, 13, 0) && !adm_is_noirq_avail(&a, 1, 17, 1));
    puts("adm selftest ok");
    return 0;
}
#endif
