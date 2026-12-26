// SPDX-FileCopyrightText: 2026 The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
// Drop-in for libarcsoft_bodyslim.so: passes everything on to ArcSoft's library, but switches the live effect off while
// more than one person is in view. ArcSoft slims one of them in the viewfinder and nobody in the photo.
// The app shows a hint while camera.bodyslim.group holds a recent time: the camera node never reports the count itself.
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/system_properties.h>
#include <android/log.h>
#define L(...) __android_log_print(ANDROID_LOG_INFO, "BODYSLIM", __VA_ARGS__)
#define REAL "libarcsoft_bodysliO.so"
typedef struct { uint32_t fmt; int32_t w, h; uint8_t *p[4]; int32_t s[4]; } Img;
typedef long (*Proc)(void *, Img *, Img *, int *);
typedef long (*Par)(void *, float *);
typedef int (*Make)(int, void **);
enum { HEAD = 2, SLOTS = 22, PAR = HEAD + 8, PROC = HEAD + 10, BACK = 15 }; // BACK: frames with one person before the effect returns
static void *vt[SLOTS]; static Proc proc; static Par par;
static float want[6]; static int off, single; // one viewfinder at a time
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;

static void *real(const char *s) {
  static void *h; if (!h && !(h = dlopen(REAL, RTLD_NOW))) L("%s", dlerror());
  return h ? dlsym(h, s) : 0;
}
static long set(void *t) { float zero[6] = {0}; return par(t, off ? zero : want); }
static void tell(void) { // once per second, so the hint also ends when the camera closes
  static long last; struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); if (t.tv_sec == last) return;
  last = t.tv_sec; char s[24]; snprintf(s, sizeof s, "%ld", last); __system_property_set("camera.bodyslim.group", s);
}
static long onPar(void *t, float *f) {
  pthread_mutex_lock(&mx); memcpy(want, f, sizeof want); long r = set(t); pthread_mutex_unlock(&mx); return r;
}
static long onProc(void *t, Img *in, Img *out, int *cnt) {
  int n = 0, *c = cnt ? cnt : &n;
  long r = proc(t, in, out, c);
  pthread_mutex_lock(&mx);
  int was = off;
  if (*c > 1) off = 1, single = 0; else if (off && ++single >= BACK) off = 0;
  if (off != was) set(t), L("live effect %s, %d people", off ? "off" : "on", *c);
  static const float zero[6]; if (off && memcmp(want, zero, sizeof want)) tell();
  pthread_mutex_unlock(&mx); return r;
}
__attribute__((visibility("default"))) int Create_BodySlim_Image_Algorithm(int a, void **o) {
  Make m = (Make)real("Create_BodySlim_Image_Algorithm"); return m ? m(a, o) : 1;
}
__attribute__((visibility("default"))) int Create_BodySlim_Video_Algorithm(int a, void **o) {
  Make m = (Make)real("Create_BodySlim_Video_Algorithm"); int r = m ? m(a, o) : 1;
  if (r || !*o) return r;
  pthread_mutex_lock(&mx); off = single = 0;
  void ***ob = (void ***)*o;
  if (!proc) { memcpy(vt, *ob - HEAD, sizeof vt); proc = (Proc)vt[PROC]; par = (Par)vt[PAR]; vt[PROC] = onProc; vt[PAR] = onPar; }
  *ob = vt + HEAD; pthread_mutex_unlock(&mx); return r;
}
