// libarcsoft_high_dynamic_range.so for the camera: HDRnet for the rear
// three-frame merge, ArcSoft's own library (renamed, ORIG) for everything else.
// ArcSoft runs instead whenever something is not as tested: other sizes, other
// settings (front camera), other frame order, frames that do not line up, any
// error.
// setprop debug.camera.hdrnet 0 = always ArcSoft. Log tag HDRNET.
#define SHIM
#include "hdrnet.cpp"
#include <android/log.h>
#include <dlfcn.h>
#include <map>
#include <memory>
#include <mutex>
#include <sched.h>
#include <string>
#include <sys/system_properties.h>
#ifndef MINMATCH
#define MINMATCH                                                               \
  .9f // frames of one photo: .955 and up, of different scenes: .15 and below
#endif
#ifndef ORIG
#define ORIG "libarcsoft_high_dynamic_rangO.so"
#endif
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "HDRNET", __VA_ARGS__)
#define API extern "C" __attribute__((visibility("default")))
alignas(16) static const unsigned char hdrnet_w[] = {
#include "hdrnet_weights.inc" // weights.bin as text (xxd -i)
};
struct Off {
  unsigned fmt;
  int w, h, pad;
  uint8_t *p[4];
  int pitch[4];
};
struct In {
  int n, pad;
  Off f[3];
};
static_assert(sizeof(Off) == 64 && sizeof(In) == 200);
static long none() { return -1; }
extern "C" {
__attribute__((visibility("hidden"))) void *hdr_fn[8];
} // all of ArcSoft's functions; filled when the library loads
enum { INIT, UNINIT, PRE, PROC, DEF, VER, CALLB, DETECT };
__attribute__((constructor)) static void load() {
  static const char *n[] = {"Init",        "Uninit",          "PreProcess",
                            "Process",     "GetDefaultParam", "GetVersion",
                            "SetCallback", "ParameterDetect"};
  void *L = dlopen(ORIG, RTLD_NOW);
  if (!L)
    LOG("no " ORIG ": %s", dlerror());
  for (int i = 0; i < 8; i++) {
    hdr_fn[i] = L ? dlsym(L, (string("ARC_HDR_") + n[i]).c_str()) : nullptr;
    if (!hdr_fn[i])
      hdr_fn[i] = (void *)none;
  }
}
#define O(i, ret, ...) auto f = (ret(*)(__VA_ARGS__))hdr_fn[i]
#define JUMP(name, i)                                                          \
  extern "C"                                                                   \
      __attribute__((visibility("default"), naked)) void ARC_HDR_##name() {    \
    asm("adrp x16, hdr_fn+8*" #i "\n ldr x16,[x16,:lo12:hdr_fn+8*" #i          \
        "]\n br x16");                                                         \
  } // straight on, whatever the arguments are
JUMP(GetDefaultParam, 4)
JUMP(GetVersion, 5) JUMP(SetCallback, 6)
    JUMP(ParameterDetect, 7) static mutex mx,
    run_mx;
static map<void *, In> jobs; // frames handed over per engine handle
API long ARC_HDR_Init(void **h, int a, int b) {
  O(INIT, long, void **, int, int);
  long r = f(h, a, b);
  if (!r && h) {
    lock_guard<mutex> l(mx);
    jobs.erase(*h);
  }
  return r;
}
API long ARC_HDR_Uninit(void **h) {
  O(UNINIT, long, void **);
  if (h) {
    lock_guard<mutex> l(mx);
    jobs.erase(*h);
  }
  return f(h);
}
API long ARC_HDR_PreProcess(void *h, In *in, float *ae, int i) {
  O(PRE, long, void *, In *, float *, int);
  if (in && i >= 0 && i < 3) {
    lock_guard<mutex> l(mx);
    In &j = jobs[h];
    j.n = in->n;
    j.f[i] = in->f[i];
    j.pad |= 1 << i;
  }
  return f(h, in, ae, i);
}
static bool flat(const Off &a) {
  return a.pitch[0] == a.w && a.pitch[1] == a.w &&
         a.p[1] == a.p[0] + (size_t)a.w * a.h;
}
static void rows(const Off &a, uint8_t *b, bool in) {
  for (int q = 0; q < 2; q++)
    for (int y = 0; y < (q ? a.h / 2 : a.h); y++) {
      uint8_t *u = a.p[q] + (size_t)y * a.pitch[q],
              *v = b + (size_t)(q ? a.h + y : y) * a.w;
      in ? memcpy(v, u, a.w) : memcpy(u, v, a.w);
    }
}
static const char *mine(const In &j, const int *P,
                        const Off &o) { // null = done, else why not
  char v[PROP_VALUE_MAX] = "";
  __system_property_get("debug.camera.hdrnet", v);
  if (v[0] == '0')
    return "switched off";
  if (j.n != 3 || j.pad != 7)
    return "not three frames";
  if (!P || P[0] != 70 || P[1] != -70 || P[2] != 5 || P[3] != 50)
    return "other settings";
  const int w = o.w, h = o.h;
  if (!((w == 4000 && h == 3000) || (w == 3264 && h == 2448) ||
        (w == 4208 && h == 3120)))
    return "other size";
  auto ok = [&](const Off &a) {
    return a.fmt == o.fmt && (a.fmt == 0x801 || a.fmt == 0x802) && a.w == w &&
           a.h == h && a.p[0] && a.p[1] && a.pitch[0] >= w && a.pitch[1] >= w;
  };
  if (!ok(o) || !ok(j.f[0]) || !ok(j.f[1]) || !ok(j.f[2]))
    return "other format";
  double m[3];
  for (int i = 0; i < 3; i++) {
    long s = 0, n = 0;
    for (int y = 0; y < h; y += 32)
      for (int x = 0; x < w; x += 32) {
        s += j.f[i].p[0][(size_t)y * j.f[i].pitch[0] + x];
        n++;
      }
    m[i] = (double)s / n;
  }
  if (!(m[1] < m[0] * .8 && m[2] > m[0] * 1.05))
    return "other frame order";
  lock_guard<mutex> l(run_mx);
  const char *e = nullptr;
  double t0 = now();
  float q = 0;
  thread([&] {
    cpu_set_t c;
    CPU_ZERO(&c);
    for (int i = 4; i < 8; i++)
      CPU_SET(i, &c);
    sched_setaffinity(0, sizeof c, &c); // little cores take 4 times as long
    try {
      if (WT.empty())
        weights((const float *)hdrnet_w);
      T = 4;
      vector<uint8_t> b[4];
      const uint8_t *f[3];
      const size_t N = (size_t)w * h * 3 / 2;
      for (int i = 0; i < 3; i++) {
        if (flat(j.f[i]))
          f[i] = j.f[i].p[0];
        else {
          b[i].resize(N);
          rows(j.f[i], b[i].data(), true);
          f[i] = b[i].data();
        }
      }
      uint8_t *out = o.p[0];
      if (!flat(o)) {
        b[3].resize(N);
        out = b[3].data();
      }
      fill(tm_, tm_ + 8, 0);
      auto S = make_unique<State>();
      q = run(*S, f, w, h, out, true, MINMATCH);
      if (q < MINMATCH)
        e = "frames do not line up";
      else if (out != o.p[0])
        rows(o, out, false);
    } catch (const exception &x) {
      e = "out of memory";
    }
  }).join();
  if (!e)
    LOG("%dx%d %.0f ms, match %.3f", w, h, now() - t0, q);
  return e;
}
API long ARC_HDR_Process(void *h, int *P, Off *o) {
  O(PROC, long, void *, int *, Off *);
  In j{};
  {
    lock_guard<mutex> l(mx);
    auto i = jobs.find(h);
    if (i != jobs.end()) {
      j = i->second;
      i->second.pad = 0;
    }
  }
  const char *e = "no picture";
  if (o) {
    try {
      e = mine(j, P, *o);
    } catch (const exception &) {
      e = "no thread";
    }
  }
  if (!e)
    return 0;
  double t = now();
  long r = f(h, P, o);
  LOG("ArcSoft (%s) %.0f ms, result %ld", e, now() - t, r);
  return r;
}
