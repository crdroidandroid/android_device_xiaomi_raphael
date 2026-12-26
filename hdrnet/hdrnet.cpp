// hdrnet <weights.bin> <w> <h> <threads> <repeats> <out|-> <normal> <dark>
// <bright>  : three NV12 frames -> NV12 picture (Y only in: Y only out), same
// steps as common.py + finish(4,3,.3,.3,3)
// Different from the PC version on purpose (speed): own alignment, moved-things
// test and fine-contrast weights at quarter size, wide blur at half size.
// Added to the PC version: brightness curve and colour, both measured from
// ArcSoft's results (values 70,-70,5,50):
//   curve : median brightness follows the normal frame's (MX -> MY, older
//   scenes at six light levels), darkest 1 % is pulled down towards the normal
//   frame's, never lifted
//   colour: ArcSoft = 1.1 x the normal frame's colour x (brightness
//   change)^.65; the dark and bright frames fill in where they are cleaner
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>
using namespace std;
using V = vector<float>;
typedef _Float16 hf;
static int T = 4;
static void par(int n, const function<void(int)> &f) {
  atomic<int> i{0};
  auto w = [&] {
    for (int j; (j = i++) < n;)
      f(j);
  };
  vector<thread> t;
  for (int k = 1; k < T; k++)
    t.emplace_back(w);
  w();
  for (auto &x : t)
    x.join();
}
static double now() {
  return chrono::duration<double, milli>(
             chrono::steady_clock::now().time_since_epoch())
      .count();
}
static float DARK, BRIGHT, LUT[256];
static V WT;
struct Img {
  int w = 0, h = 0;
  V p;
  void set(int a, int b) {
    w = a;
    h = b;
    p.resize((size_t)a * b);
  }
  float *r(int y) { return &p[(size_t)y * w]; }
  const float *r(int y) const { return &p[(size_t)y * w]; }
};
static void blur(const Img &a, Img &o, float s) {
  int r = max(1, (int)ceil(3 * s));
  V k(r + 1);
  float z = 0;
  for (int i = 0; i <= r; i++) {
    k[i] = exp(-i * i / (2 * s * s));
    z += i ? 2 * k[i] : k[i];
  }
  for (auto &x : k)
    x /= z;
  o.set(a.w, a.h);
  const int B = 32;
  par((a.h + B - 1) / B, [&](int b) {
    V t(a.w + 2 * r);
    for (int y = b * B; y < min(a.h, b * B + B); y++) {
      float *d = &t[r];
      const float *m = a.r(y);
      for (int x = 0; x < a.w; x++)
        d[x] = k[0] * m[x];
      for (int i = 1; i <= r; i++) {
        const float *p = a.r(max(0, y - i)), *q = a.r(min(a.h - 1, y + i));
        float c = k[i];
        for (int x = 0; x < a.w; x++)
          d[x] += c * (p[x] + q[x]);
      }
      for (int i = 1; i <= r; i++) {
        d[-i] = d[0];
        d[a.w - 1 + i] = d[a.w - 1];
      }
      float *e = o.r(y);
      for (int x = 0; x < a.w; x++)
        e[x] = k[0] * d[x];
      for (int i = 1; i <= r; i++) {
        float c = k[i];
        for (int x = 0; x < a.w; x++)
          e[x] += c * (d[x - i] + d[x + i]);
      }
    }
  });
}
static void half(const Img &a, Img &o) {
  o.set(a.w / 2, a.h / 2);
  for (int y = 0; y < o.h; y++) {
    const float *p = a.r(2 * y), *q = a.r(2 * y + 1);
    float *d = o.r(y);
    for (int x = 0; x < o.w; x++)
      d[x] = .25f * (p[2 * x] + p[2 * x + 1] + q[2 * x] + q[2 * x + 1]);
  }
}
static inline float bil(const Img &a, float x, float y) {
  x = min(max(x, 0.f), a.w - 1.001f);
  y = min(max(y, 0.f), a.h - 1.001f);
  int i = x, j = y;
  x -= i;
  y -= j;
  const float *p = a.r(j) + i, *q = p + a.w;
  return (p[0] * (1 - x) + p[1] * x) * (1 - y) +
         (q[0] * (1 - x) + q[1] * x) * y;
}
static const float MX[] = {0,  6,  14,  25,  33,  50, 60,
                           75, 90, 105, 120, 135, 150},
                   MY[] = {15,  25,  38,  50,  60,  82, 95,
                           108, 113, 120, 132, 140, 145};
static void curve(float n1, float n50, float a, float m,
                  float *o) { // o: 4096 levels of 1/16. Smooth rising curve
                              // (Fritsch-Carlson) through black, median and
                              // white
  int i = 0;
  while (i < 11 && n50 > MX[i + 1])
    i++;
  float M = MY[i] +
            (MY[i + 1] - MY[i]) * min(1.f, (n50 - MX[i]) / (MX[i + 1] - MX[i])),
        B = min(a, min(max(n1 + 3, 20.f), 45.f));
  m = max(m, a + 8);
  M = max(M, B + 6);
  float x[4] = {0, a, m, 255}, y[4] = {0, B, M, 255}, h[3], d[3], t[4];
  for (int k = 0; k < 3; k++) {
    h[k] = max(x[k + 1] - x[k], .5f);
    d[k] = (y[k + 1] - y[k]) / h[k];
  }
  t[0] = d[0];
  t[3] = d[2];
  for (int k = 1; k < 3; k++) {
    float u = 2 * h[k] + h[k - 1], v = h[k] + 2 * h[k - 1];
    t[k] = d[k - 1] * d[k] > 0 ? (u + v) / (u / d[k - 1] + v / d[k]) : 0;
  }
  for (int j = 0, k = 0; j < 4096; j++) {
    float X = min(j / 16.f, 255.f);
    while (k < 2 && X > x[k + 1])
      k++;
    float u = min(max((X - x[k]) / h[k], 0.f), 1.f), v = 1 - u;
    o[j] = y[k] * (1 + 2 * u) * v * v + t[k] * h[k] * u * v * v +
           y[k + 1] * u * u * (3 - 2 * u) - t[k + 1] * h[k] * u * u * v;
  }
}
struct Mo {
  float t = 0, dx = 0, dy = 0;
}; // turn about the picture centre, then shift; in pixels of the size it is
   // used at. point in normal frame -> point in the other frame
static bool solve(double A[5][6]) {
  for (int i = 0; i < 5; i++) {
    int p = i;
    for (int j = i + 1; j < 5; j++)
      if (fabs(A[j][i]) > fabs(A[p][i]))
        p = j;
    if (fabs(A[p][i]) < 1e-12)
      return false;
    swap(A[p], A[i]);
    for (int j = 0; j < 5; j++)
      if (j != i) {
        double f = A[j][i] / A[i][i];
        for (int k = i; k < 6; k++)
          A[j][k] -= f * A[i][k];
      }
  }
  for (int i = 0; i < 5; i++)
    A[i][5] /= A[i][i];
  return true;
}
static bool gn(const Img &a, const Img &b, Mo &m, int step, int it) {
  float cx = (a.w - 1) * .5f, cy = (a.h - 1) * .5f;
  float g = 1, o = 0;
  for (; it--;) {
    double S[5][6] = {};
    float ct = cos(m.t), st = sin(m.t);
    int nb = 8;
    vector<array<double, 25>> sum(nb);
    par(nb, [&](int k) {
      double s[25] = {};
      for (int y = 4 + ((a.h - 8) * k / nb); y < 4 + (a.h - 8) * (k + 1) / nb;
           y += step)
        for (int x = 4; x < a.w - 4; x += step) {
          float u = x - cx, v = y - cy, X = ct * u - st * v + cx + m.dx,
                Y = st * u + ct * v + cy + m.dy;
          if (X < 2 || Y < 2 || X > a.w - 3 || Y > a.h - 3)
            continue;
          float q = bil(b, X, Y),
                gx = .5f * (bil(b, X + 1, Y) - bil(b, X - 1, Y)) * g,
                gy = .5f * (bil(b, X, Y + 1) - bil(b, X, Y - 1)) * g;
          float J[5] = {gx * (-st * u - ct * v) + gy * (ct * u - st * v), gx,
                        gy, q, 1},
                e = a.r(y)[x] - (g * q + o);
          int n = 0;
          for (int i = 0; i < 5; i++) {
            for (int j = i; j < 5; j++)
              s[n++] += J[i] * J[j];
            s[15 + i] += J[i] * e;
          }
        }
      copy(s, s + 25, sum[k].begin());
    });
    double s[25] = {};
    for (auto &k : sum)
      for (int i = 0; i < 25; i++)
        s[i] += k[i];
    int n = 0;
    for (int i = 0; i < 5; i++) {
      for (int j = i; j < 5; j++)
        S[i][j] = S[j][i] = s[n++];
      S[i][5] = s[15 + i];
    }
    if (!solve(S))
      return false;
    m.t += S[0][5];
    m.dx += S[1][5];
    m.dy += S[2][5];
    g += S[3][5];
    o += S[4][5];
    if (fabs(S[1][5]) + fabs(S[2][5]) < .004 && fabs(S[0][5]) * a.w < .01)
      break;
  }
  return isfinite(m.dx + m.dy + m.t) && fabs(m.t) < .1 &&
         fabs(m.dx) + fabs(m.dy) < a.w * .1f;
}
static Mo align(const Img &A, const Img &B) { // quarter-size log light
  Img a[4], b[4];
  blur(A, a[0], 1.5);
  blur(B, b[0], 1.5);
  for (int i = 1; i < 4; i++) {
    half(a[i - 1], a[i]);
    half(b[i - 1], b[i]);
  }
  const Img &p = a[3], &q = b[3];
  float best = -2;
  Mo m;
  const int R = 6;
  for (int dy = -R; dy <= R; dy++)
    for (int dx = -R; dx <= R; dx++) {
      double s = 0, t = 0, ss = 0, tt = 0, st = 0;
      int n = 0;
      for (int y = R; y < p.h - R; y++) {
        const float *u = p.r(y) + R, *v = q.r(y + dy) + R + dx;
        for (int x = 0; x < p.w - 2 * R; x++) {
          s += u[x];
          t += v[x];
          ss += u[x] * u[x];
          tt += v[x] * v[x];
          st += u[x] * v[x];
        }
        n += p.w - 2 * R;
      }
      float c = (st - s * t / n) /
                sqrt(max(1e-9, (ss - s * s / n) * (tt - t * t / n)));
      if (c > best) {
        best = c;
        m.dx = dx;
        m.dy = dy;
      }
    }
  for (int i = 3; i >= 0; i--) {
    Mo k = m;
    if (i < 3) {
      k.dx *= 2;
      k.dy *= 2;
      m = k;
    }
    if (i != 2 && gn(a[i], b[i], k, i ? 1 : 2, i ? 12 : 8))
      m = k;
  }
  return m;
}
static float ncc(const Img &a, const Img &b, const Mo &m) {
  double s = 0, t = 0, ss = 0, tt = 0, st = 0;
  long n = 0;
  float c = cos(m.t), z = sin(m.t), cx = (a.w - 1) * .5f, cy = (a.h - 1) * .5f;
  for (int y = 8; y < a.h - 8; y += 4)
    for (int x = 8; x < a.w - 8; x += 4) {
      float X = c * (x - cx) - z * (y - cy) + cx + m.dx,
            Y = z * (x - cx) + c * (y - cy) + cy + m.dy;
      if (X < 1 || Y < 1 || X > a.w - 2 || Y > a.h - 2)
        continue;
      float u = a.r(y)[x], v = bil(b, X, Y);
      s += u;
      t += v;
      ss += u * u;
      tt += v * v;
      st += u * v;
      n++;
    }
  if (n < 1000)
    return 0;
  double A = ss / n - s / n * s / n, B = tt / n - t / n * t / n;
  if (A < 1e-4 && B < 1e-4)
    return 1;
  return (st / n - s / n * t / n) / sqrt(max(1e-12, A * B));
} // both flat: nothing to line up
static void light4(const uint8_t *f, int W, int H, const float *L, Img &o) {
  o.set(W / 4, H / 4);
  par(o.h / 16 + 1, [&](int k) {
    for (int y = k * 16; y < min(o.h, k * 16 + 16); y++) {
      float *d = o.r(y);
      fill(d, d + o.w, 0.f);
      for (int j = 0; j < 4; j++) {
        const uint8_t *p = f + (size_t)(4 * y + j) * W;
        for (int x = 0; x < o.w; x++, p += 4)
          d[x] += L[p[0]] + L[p[1]] + L[p[2]] + L[p[3]];
      }
      for (int x = 0; x < o.w; x++)
        d[x] *= 1 / 16.f;
    }
  });
}
static void logc(const Img &a, Img &o, float k, float lo, float hi) {
  o.set(a.w, a.h);
  par(a.h / 32 + 1, [&](int b) {
    for (int y = b * 32; y < min(a.h, b * 32 + 32); y++) {
      const float *p = a.r(y);
      float *d = o.r(y);
      for (int x = 0; x < a.w; x++)
        d[x] = log2f(min(max(p[x] * k, lo), hi));
    }
  });
}
static void
warp(const uint8_t *f, int W, int H, const Mo &m, int y,
     uint8_t *o) { // one row; whole-pixel step and fraction held for 16 pixels
  float c = cos(m.t), s = sin(m.t), cx = (W - 1) * .5f, cy = (H - 1) * .5f;
  for (int x = 0; x < W; x += 16) {
    float u = x + 7.5f - cx, v = y - cy;
    int X = lrintf((c * u - s * v + cx + m.dx - 7.5f) * 32),
        Y = lrintf((s * u + c * v + cy + m.dy) * 32), i = X >> 5, j = Y >> 5;
    uint16_t fx = X & 31, fy = Y & 31;
    int j0 = min(max(j, 0), H - 1), j1 = min(max(j + 1, 0), H - 1);
    const uint8_t *p = f + (size_t)j0 * W, *q = f + (size_t)j1 * W;
    uint8_t t[2][17];
    if (i < 0 || i + 17 > W) {
      for (int k = 0; k < 17; k++) {
        int z = min(max(i + k, 0), W - 1);
        t[0][k] = p[z];
        t[1][k] = q[z];
      }
      p = t[0];
      q = t[1];
    } else {
      p += i;
      q += i;
    }
    uint16_t w0 = (32 - fx) * (32 - fy), w1 = fx * (32 - fy),
             w2 = (32 - fx) * fy, w3 = fx * fy;
    uint8_t r[16];
    for (int k = 0; k < 16; k++)
      r[k] =
          (p[k] * w0 + p[k + 1] * w1 + q[k] * w2 + q[k + 1] * w3 + 512) >> 10;
    memcpy(o + x, r, min(16, W - x));
  }
}
static void warpc(const uint8_t *f, int W, int H, const Mo &m, int y,
                  uint8_t *o) { // same for one row of the colour plane; W, H in
                                // colour pixels, m in full-size ones
  float c = cos(m.t), s = sin(m.t), cx = (W - 1) * .5f, cy = (H - 1) * .5f;
  for (int x = 0; x < W; x += 8) {
    float u = x + 3.5f - cx, v = y - cy;
    int X = lrintf((c * u - s * v + cx + m.dx / 2 - 3.5f) * 32),
        Y = lrintf((s * u + c * v + cy + m.dy / 2) * 32), i = X >> 5,
        j = Y >> 5, fx = X & 31, fy = Y & 31;
    const uint8_t *p = f + (size_t)min(max(j, 0), H - 1) * W * 2,
                  *q = f + (size_t)min(max(j + 1, 0), H - 1) * W * 2;
    int w0 = (32 - fx) * (32 - fy), w1 = fx * (32 - fy), w2 = (32 - fx) * fy,
        w3 = fx * fy;
    for (int k = 0; k < 8 && x + k < W; k++) {
      int a = 2 * min(max(i + k, 0), W - 1),
          b = 2 * min(max(i + k + 1, 0), W - 1);
      for (int z = 0; z < 2; z++)
        o[2 * (x + k) + z] = (p[a + z] * w0 + p[b + z] * w1 + q[a + z] * w2 +
                              q[b + z] * w3 + 512) >>
                             10;
    }
  }
}
// ---- network, channels last
static void conv(const V &a, int w, int h, int c, V &o, int n, int st,
                 const float *&W, bool relu) {
  const float *k = W, *bi = W + 9 * c * n;
  W = bi + n;
  int ow = (w + st - 1) / st, oh = (h + st - 1) / st;
  o.assign((size_t)ow * oh * n, 0);
  V kt((size_t)9 * c * n);
  for (int i = 0; i < n; i++)
    for (int j = 0; j < c; j++)
      for (int q = 0; q < 9; q++)
        kt[((size_t)q * c + j) * n + i] = k[((size_t)i * c + j) * 9 + q];
  par(oh, [&](int y) {
    for (int x = 0; x < ow; x++) {
      float *d = &o[((size_t)y * ow + x) * n];
      for (int i = 0; i < n; i++)
        d[i] = bi[i];
      for (int q = 0; q < 9; q++) {
        int Y = y * st + q / 3 - 1, X = x * st + q % 3 - 1;
        if (Y < 0 || X < 0 || Y >= h || X >= w)
          continue;
        const float *s = &a[((size_t)Y * w + X) * c];
        for (int j = 0; j < c; j++) {
          const float v = s[j], *m = &kt[((size_t)q * c + j) * n];
          for (int i = 0; i < n; i++)
            d[i] += v * m[i];
        }
      }
      if (relu)
        for (int i = 0; i < n; i++)
          d[i] = max(d[i], 0.f);
    }
  });
}
static V dense(const V &a, int n, const float *&W) {
  int c = a.size();
  V o(n);
  for (int i = 0; i < n; i++) {
    float s = W[(size_t)c * n + i];
    for (int j = 0; j < c; j++)
      s += a[j] * W[(size_t)i * c + j];
    o[i] = s;
  }
  W += (size_t)(c + 1) * n;
  return o;
}
struct Net {
  V g;
  float k[12], a[12];
}; // g[y][x][z][3]
static float X01(float l) { return min(max((l + 7) / 14, 0.f), 1.2f); }
static Net net(const V &low) {
  Net N;
  const float *W = &WT[0];
  memcpy(N.k, W, 48);
  memcpy(N.a, W + 12, 48);
  W += 24;
  V a(65536), b;
  for (int i = 0; i < 65536; i++)
    a[i] = X01(log2f(max(low[i], 1 / 512.f))) * 2 - 1;
  conv(a, 256, 256, 1, b, 16, 2, W, 1);
  conv(b, 128, 128, 16, a, 32, 2, W, 1);
  conv(a, 64, 64, 32, b, 48, 2, W, 1);
  conv(b, 32, 32, 48, a, 64, 2, W, 1);
  V l, t;
  conv(a, 16, 16, 64, t, 64, 1, W, 1);
  conv(t, 16, 16, 64, l, 64, 1, W, 0);
  conv(a, 16, 16, 64, t, 64, 2, W, 1);
  conv(t, 8, 8, 64, b, 64, 2, W, 1);
  V m(64, 0.f);
  for (int i = 0; i < 1024; i++)
    m[i % 64] += b[i] / 16;
  m = dense(m, 64, W);
  for (auto &x : m)
    x = max(x, 0.f);
  m = dense(m, 64, W);
  for (int i = 0; i < 16384; i++)
    l[i] = max(l[i] + m[i % 64], 0.f);
  N.g.resize(256 * 24);
  for (int i = 0; i < 256; i++)
    for (int c = 0; c < 24; c++) {
      float s = W[24 * 64 + c];
      for (int j = 0; j < 64; j++)
        s += l[i * 64 + j] * W[c * 64 + j];
      N.g[i * 24 + (c % 8) * 3 + c / 8] = s;
    }
  return N;
}
static void up(const Img &a, int s, int y, int w,
               float *o) { // one row of a small picture at s times its size,
                           // bilinear, same centres as an area reduction
  float v = min(max((y + .5f) / s - .5f, 0.f), a.h - 1.f);
  int j = min((int)v, a.h - 2);
  v -= j;
  const float *p = a.r(j), *q = a.r(j + 1);
  thread_local V t;
  t.resize(a.w + 2);
  for (int x = 0; x < a.w; x++)
    t[x + 1] = p[x] * (1 - v) + q[x] * v;
  t[0] = t[1];
  t[a.w + 1] = t[a.w];
  for (int k = 0; k < s; k++) {
    float f = (k + .5f) / s - .5f;
    int e = f < 0 ? 0 : 1;
    float g = f < 0 ? f + 1 : f;
    for (int x = 0; x * s + k < w; x++) {
      int z = min(x + e, a.w);
      o[x * s + k] = t[z] * (1 - g) + t[z + 1] * g;
    }
  }
}
static double tm_[8];
static const char *tn[] = {"light", "align", "merge",   "network",
                           "tone",  "blur",  "weights", "output"};
// Exposure step between two frames in EV. The wide camera takes -1.7/+0.7, the
// others -4.2/+1.4; the usual value stays unless the frames clearly differ.
static float step(const uint8_t *a, const uint8_t *b, int W, int H,
                  float usual) {
  const float lo = LUT[12], hi = LUT[235];
  V r;
  for (int y = 0; y + 8 <= H; y += 16)
    for (int x = 0; x + 8 <= W; x += 16) {
      float s = 0, t = 0;
      for (int j = 0; j < 8; j += 2) {
        const size_t o = (size_t)(y + j) * W + x;
        for (int i = 0; i < 8; i++) {
          s += LUT[a[o + i]];
          t += LUT[b[o + i]];
        }
      }
      s /= 32;
      t /= 32;
      if (s > lo && s < hi && t > lo && t < hi)
        r.push_back(log2f(t / s));
    }
  if (r.size() < (size_t)W * H / 256 / 100)
    return usual;
  nth_element(r.begin(), r.begin() + r.size() / 2, r.end());
  const float m = r[r.size() / 2];
  return fabsf(m - usual) > .5f ? m : usual;
}
struct State {
  Img E, q[3], r, vq[2], gq, F[2];
  vector<hf> l[2], uv;
};
static float run(State &S, const uint8_t *const f[3], int W, int H,
                 uint8_t *out, bool col, float minmatch = -2) {
  double t0 = now();
  int st = 0;
  auto lap = [&] {
    double t = now();
    tm_[st++] += t - t0;
    t0 = t;
  };
  float w0[256], n0[256], w1a[256], w1b[256], E1[256], w2[256], E2[256];
  const float D = exp2f(-step(f[0], f[1], W, H, -DARK)),
              B = exp2f(-step(f[0], f[2], W, H, BRIGHT));
  auto Tf = [](int v) { return min(max((245 - v) / 45.f, 0.f), 1.f); };
  for (int i = 0; i < 256; i++) {
    w0[i] = Tf(i);
    n0[i] = w0[i] * LUT[i];
    w1a[i] = min(i / 8.f, 1.f) / D + 1e-6f;
    w1b[i] = w1a[i] * .2f;
    E1[i] = LUT[i] * D;
    w2[i] = Tf(i) / B;
    E2[i] = LUT[i] * B;
  }
  float pw[256], kn[256], kd[256], kb[256];
  for (int i = 0; i < 256; i++) {
    float z = powf(max(i, 4), -.65f) * 1.1f;
    pw[i] = powf(i, .65f);
    kn[i] = z * (w0[i] + .02f);
    kd[i] = z * 1.26f;
    kb[i] = z * 1.1f * 2 * min(max((215 - i) / 30.f, 0.f), 1.f);
  }
  if (col)
    S.uv.resize((size_t)W * H / 2);
  light4(f[0], W, H, LUT, S.q[0]);
  light4(f[1], W, H, E1, S.q[1]);
  light4(f[2], W, H, E2, S.q[2]);
  lap();
  Mo m[3];
  float match[3] = {1, 1, 1};
  for (int i = 1; i < 3; i++) {
    float lo = i == 1 ? E1[12] : E2[8], hi = i == 1 ? LUT[235] : E2[235];
    hi = min(hi, LUT[235]);
    lo = min(lo, hi / 4);
    Img a, b;
    logc(S.q[0], a, 1, lo, hi);
    logc(S.q[i], b, 1, lo, hi);
    m[i] = align(a, b);
    match[i] = ncc(a, b, m[i]);
    m[i].dx *= 4;
    m[i].dy *= 4;
  }
  if (getenv("V"))
    fprintf(stderr, "steps -%.2f +%.2f\n", log2f(D), -log2f(B));
  if (getenv("V"))
    for (int i = 1; i < 3; i++)
      fprintf(stderr, "shift %.1f,%.1f turn %.4f match %.3f\n", m[i].dx,
              m[i].dy, m[i].t, match[i]);
  if (min(match[1], match[2]) < minmatch)
    return min(match[1], match[2]);
  {
    Img e;
    e.set(W / 4, H / 4);
    float c = cos(m[2].t), s = sin(m[2].t), cx = (e.w - 1) * .5f,
          cy = (e.h - 1) * .5f;
    par(e.h / 16 + 1, [&](int k) {
      for (int y = k * 16; y < min(e.h, k * 16 + 16); y++)
        for (int x = 0; x < e.w; x++)
          e.r(y)[x] =
              bil(S.q[2], c * (x - cx) - s * (y - cy) + cx + m[2].dx / 4,
                  s * (x - cx) + c * (y - cy) + cy + m[2].dy / 4);
    });
    Img a, b;
    blur(S.q[0], a, .5);
    blur(e, b, .5);
    S.r.set(e.w, e.h);
    par(e.h / 16 + 1, [&](int k) {
      for (int y = k * 16; y < min(e.h, k * 16 + 16); y++)
        for (int x = 0; x < e.w; x++)
          S.r.r(y)[x] = min(
              max(2 - fabsf(log2f(b.r(y)[x] / a.r(y)[x])) / .35f, 0.f), 1.f);
    });
  }
  lap();
  S.E.set(W, H);
  const int Bk = 32;
  int nb = (H + Bk - 1) / Bk;
  vector<V> lows(nb);
  vector<pair<double, long>> lg(nb);
  V xa(W);
  vector<int> xi(W);
  par(nb, [&](int k) {
    V g(W + 4), lo((size_t)256 * 8, 0.f);
    vector<uint8_t> d(W + 16), b(W + 16), d0(W + 16), b0(W + 16), cd(W + 16),
        cb(W + 16);
    int y0 = k * Bk, y1 = min(H, y0 + Bk), r0 = (long)y0 * 256 / H;
    double sl = 0;
    long nl = 0;
    for (int y = y0; y < y1; y++) {
      const uint8_t *n = f[0] + (size_t)y * W;
      warp(f[1], W, H, m[1], y, d.data());
      warp(f[2], W, H, m[2], y, b.data());
      up(S.r, 4, y, W, g.data());
      float *e = S.E.r(y);
      for (int x = 0; x < W; x++) {
        int i = n[x], j = d[x], q = b[x];
        float a = w0[i], u = i > 200 ? w1a[j] + (1 - a) : w1b[j],
              v = w2[q] * g[x];
        e[x] = (n0[i] + u * E1[j] + v * E2[q]) / (a + u + v);
      }
      if (!(y & 3))
        for (int x = 0; x < W; x += 4) {
          sl += log2f(max(e[x], 1 / 512.f));
          nl++;
        }
      if (col && (y & 1)) {
        const uint8_t *n1 = n - W,
                      *cn = f[0] + (size_t)W * H + (size_t)(y / 2) * W;
        warpc(f[1] + (size_t)W * H, W / 2, H / 2, m[1], y / 2, cd.data());
        warpc(f[2] + (size_t)W * H, W / 2, H / 2, m[2], y / 2, cb.data());
        hf *o = &S.uv[(size_t)(y / 2) * W];
        for (int x = 0; x < W; x += 2) {
          int a = (n1[x] + n1[x + 1] + n[x] + n[x + 1] + 2) >> 2,
              j = (d0[x] + d0[x + 1] + d[x] + d[x + 1] + 2) >> 2,
              q = (b0[x] + b0[x + 1] + b[x] + b[x + 1] + 2) >> 2;
          float wn = w0[a] + .02f, wd = 1 - w0[a],
                bb = 2 * min(max((215 - q) / 30.f, 0.f), 1.f) * g[x],
                z = 1 / (wn + wd + bb), A = kn[a] * z, D = kd[j] * wd * z,
                B = kb[q] * g[x] * z;
          o[x] =
              (hf)((cn[x] - 128) * A + (cd[x] - 128) * D + (cb[x] - 128) * B);
          o[x + 1] = (hf)((cn[x + 1] - 128) * A + (cd[x + 1] - 128) * D +
                          (cb[x + 1] - 128) * B);
        }
      }
      if (col) {
        swap(d, d0);
        swap(b, b0);
      }
      float ya = (float)y * 256 / H, yb = (float)(y + 1) * 256 / H;
      for (int j = (int)ya; j < min(256, (int)ceilf(yb)); j++) {
        float wy =
            (min(yb, j + 1.f) - max(ya, (float)j)) * H / 256 / ((float)H / 256);
        if (wy <= 0 || j - r0 > 7)
          continue;
        float *o = &lo[(size_t)(j - r0) * 256];
        const float sx = 256.f / W;
        for (int i = 0; i < 256; i++) {
          float xa = i / sx, xb = (i + 1) / sx;
          int a = xa, z = min(W, (int)ceilf(xb));
          float s = 0;
          for (int x = a; x < z; x++)
            s += e[x];
          s -= e[a] * (xa - a);
          if (z > xb)
            s -= e[z - 1] * (z - xb);
          o[i] += s * sx * wy;
        }
      }
    }
    lows[k] = std::move(lo);
    lg[k] = {sl, nl};
  });
  V low(65536, 0.f);
  double sl = 0;
  long nl = 0;
  for (int k = 0; k < nb; k++) {
    int r0 = (long)k * Bk * 256 / H;
    for (int j = 0; j < 8 && r0 + j < 256; j++)
      for (int i = 0; i < 256; i++)
        low[(r0 + j) * 256 + i] += lows[k][j * 256 + i];
    sl += lg[k].first;
    nl += lg[k].second;
  }
  float lm = sl / nl, nm = exp2f(-lm);
  for (auto &x : low)
    x *= nm;
  lap();
  Net N = net(low);
  lap();
  const int SH = 13, Q0 = (127 - 9) << 10, QN = 16 * 1024;
  V lx(QN * 4);
  for (int i = 0; i < QN; i++) {
    uint32_t u = (uint32_t)(i + Q0) << SH | 1 << (SH - 1);
    float L;
    memcpy(&L, &u, 4);
    float x = X01(log2f(L)), z = 0;
    for (int c = 0; c < 12; c++)
      z += max(x - N.k[c], 0.f) * fabsf(N.a[c]);
    z = min(max(z, 0.f), 1.f);
    lx[i * 4] = min(max(z * 8 - .5f, 0.f), 6.9999f);
    lx[i * 4 + 1] = x * 255;
    lx[i * 4 + 2] = powf(min(L, 64.f), 1 / 2.2f) * .45f * 255;
    lx[i * 4 + 3] = 0;
  }
  float cv[4096];
  {
    V a(65536), b;
    for (int y = 0; y < 256; y++)
      for (int x = 0; x < 256; x++) {
        auto G = [](int v, int &i) {
          float g = min(max((v + .5f) / 16 - .5f, 0.f), 14.9999f);
          i = g;
          return g - i;
        };
        int i, j;
        float gx = G(x, i), gy = G(y, j), v = low[y * 256 + x];
        int32_t u;
        memcpy(&u, &v, 4);
        const float *l = &lx[4 * min(max((u >> SH) - Q0, 0), QN - 1)];
        float z = l[0];
        int iz = z;
        z -= iz;
        float c[3];
        for (int q = 0; q < 3; q++) {
          auto P = [&](int J, int I) {
            const float *p = &N.g[(J * 16 + I) * 24 + iz * 3 + q];
            return p[0] * (1 - z) + p[3] * z;
          };
          c[q] = (P(j, i) * (1 - gx) + P(j, i + 1) * gx) * (1 - gy) +
                 (P(j + 1, i) * (1 - gx) + P(j + 1, i + 1) * gx) * gy;
        }
        a[y * 256 + x] =
            min(max(l[1] * c[0] + l[2] * c[1] + 255 * c[2], 0.f), 255.f);
      }
    for (int y = 0; y + 8 <= H; y += 16)
      for (int x = 0; x + 8 <= W; x += 16) {
        int s = 0;
        for (int j = 0; j < 8; j += 2) {
          const uint8_t *p = f[0] + (size_t)(y + j) * W + x;
          for (int i = 0; i < 8; i++)
            s += p[i];
        }
        b.push_back(s / 32.f);
      }
    auto pc = [](V &v, float p) {
      size_t k = v.size() * p;
      nth_element(v.begin(), v.begin() + k, v.end());
      return v[k];
    };
    float n5 = pc(b, .5f), n1 = pc(b, .01f), m5 = pc(a, .5f), m1 = pc(a, .01f);
    curve(n1, n5, m1, m5, cv);
    if (getenv("NOCURVE"))
      for (int i = 0; i < 4096; i++)
        cv[i] = i / 16.f;
    if (getenv("V"))
      fprintf(stderr, "normal %.0f %.0f ours %.0f %.0f -> %.0f %.0f\n", n1, n5,
              m1, m5, cv[(int)(m1 * 16)], cv[(int)(m5 * 16)]);
  }
  float st_[257];
  {
    fill(st_, st_ + 257, 1.f);
    for (int j = 64; j < 4080; j++) {
      float o = cv[j], q = (cv[min(j + 16, 4080)] - cv[j - 16]) /
                           ((min(j + 16, 4080) - j + 16) / 16.f) * (j / 16.f) /
                           max(o, 1.f);
      int i = min(255, (int)o);
      st_[i] = max(st_[i], q);
    }
  } // where the curve raises contrast (sl > 1), detail has to stand out sl^4
    // times more to be sharpened, else dark grain grows; easing the sharpening
    // itself cost light detail at 2x
  par(nb, [&](int k) {
    for (int y = k * Bk; y < min(H, k * Bk + Bk); y++) {
      float gy = min(max((y + .5f) / H * 16 - .5f, 0.f), 14.9999f);
      int j = gy;
      gy -= j;
      float R[16 * 24];
      for (int i = 0; i < 16 * 24; i++)
        R[i] = N.g[j * 384 + i] * (1 - gy) + N.g[(j + 1) * 384 + i] * gy;
      float *e = S.E.r(y);
      for (int x = 0; x < W; x++) {
        float gx = min(max((x + .5f) / W * 16 - .5f, 0.f), 14.9999f);
        int i = gx;
        gx -= i;
        float v = e[x] * nm;
        int32_t u;
        memcpy(&u, &v, 4);
        const float *l = &lx[4 * min(max((u >> SH) - Q0, 0), QN - 1)];
        float z = l[0];
        int iz = z;
        z -= iz;
        const float *p = R + i * 24 + iz * 3;
        float a = (1 - gx) * (1 - z), b = (1 - gx) * z, c = gx * (1 - z),
              d = gx * z;
        float o = l[1] * (a * p[0] + b * p[3] + c * p[24] + d * p[27]) +
                  l[2] * (a * p[1] + b * p[4] + c * p[25] + d * p[28]) +
                  255 * (a * p[2] + b * p[5] + c * p[26] + d * p[29]);
        e[x] = cv[(int)(min(max(o, 0.f), 255.f) * 16 + .5f)];
      }
    }
  });
  lap();
  S.l[0].resize((size_t)W * H);
  S.l[1].resize((size_t)W * H);
  S.vq[0].set(W / 4, H / 4);
  S.vq[1].set(W / 4, H / 4);
  S.gq.set(W / 4, H / 4);
  par(nb, [&](int k) {
    int y0 = k * Bk, y1 = min(H, y0 + Bk), a0 = max(0, y0 - 16),
        a1 = min(H, y1 + 16);
    Img g, h2, h3;
    g.set(W, a1 - a0);
    float K[5] = {.39905f, .24204f, .05401f, .00443f, 0};
    {
      float z = K[0] + 2 * (K[1] + K[2] + K[3]);
      for (auto &x : K)
        x /= z;
    }
    V t(W + 8);
    for (int y = a0; y < a1; y++) {
      float *d = &t[4];
      const float *p[7];
      for (int i = -3; i <= 3; i++)
        p[i + 3] = S.E.r(min(max(y + i, 0), H - 1));
      for (int x = 0; x < W; x++)
        d[x] = K[0] * p[3][x] + K[1] * (p[2][x] + p[4][x]) +
               K[2] * (p[1][x] + p[5][x]) + K[3] * (p[0][x] + p[6][x]);
      for (int i = 1; i < 4; i++) {
        d[-i] = d[0];
        d[W - 1 + i] = d[W - 1];
      }
      float *o = g.r(y - a0);
      for (int x = 0; x < W; x++)
        o[x] = K[0] * d[x] + K[1] * (d[x - 1] + d[x + 1]) +
               K[2] * (d[x - 2] + d[x + 2]) + K[3] * (d[x - 3] + d[x + 3]);
    }
    half(g, h2);
    {
      const float s = 1.36f;
      const int r = 4;
      float c[5], z = 0;
      for (int i = 0; i <= r; i++) {
        c[i] = exp(-i * i / (2 * s * s));
        z += i ? 2 * c[i] : c[i];
      }
      for (auto &x : c)
        x /= z;
      h3.set(h2.w, h2.h);
      V u(h2.w + 8);
      for (int y = 0; y < h2.h; y++) {
        float *d = &u[4];
        auto P = [&](int i) { return h2.r(min(max(y + i, 0), h2.h - 1)); };
        const float *p0 = P(0), *a = P(-1), *b = P(1), *e = P(-2), *f = P(2),
                    *m = P(-3), *n = P(3), *q = P(-4), *w = P(4);
        for (int x = 0; x < h2.w; x++)
          d[x] = c[0] * p0[x] + c[1] * (a[x] + b[x]) + c[2] * (e[x] + f[x]) +
                 c[3] * (m[x] + n[x]) + c[4] * (q[x] + w[x]);
        for (int i = 1; i < 5; i++) {
          d[-i] = d[0];
          d[h2.w - 1 + i] = d[h2.w - 1];
        }
        float *o = h3.r(y);
        for (int x = 0; x < h2.w; x++)
          o[x] = c[0] * d[x] + c[1] * (d[x - 1] + d[x + 1]) +
                 c[2] * (d[x - 2] + d[x + 2]) + c[3] * (d[x - 3] + d[x + 3]) +
                 c[4] * (d[x - 4] + d[x + 4]);
      }
    }
    V g3(W + 4), s1(W), s2(W), s3(W);
    for (int y = y0; y < y1; y++) {
      if (!(y & 3)) {
        fill(s1.begin(), s1.end(), 0.f);
        fill(s2.begin(), s2.end(), 0.f);
        fill(s3.begin(), s3.end(), 0.f);
      }
      up(h3, 2, y - a0, W, g3.data());
      const float *e = S.E.r(y), *p = g.r(y - a0);
      hf *a = &S.l[0][(size_t)y * W], *b = &S.l[1][(size_t)y * W];
      float *z = g3.data(), *u = s1.data(), *v = s2.data(), *w = s3.data();
      for (int x = 0; x < W; x++) {
        float i = e[x] - p[x], j = p[x] - z[x];
        a[x] = i;
        b[x] = j;
        u[x] += i * i;
        v[x] += j * j;
        w[x] += z[x];
      }
      if ((y & 3) == 3 && y / 4 < H / 4) {
        float *o1 = S.vq[0].r(y / 4), *o2 = S.vq[1].r(y / 4),
              *o3 = S.gq.r(y / 4);
        for (int x = 0; x < W / 4; x++) {
          o1[x] = (u[4 * x] + u[4 * x + 1] + u[4 * x + 2] + u[4 * x + 3]) / 16;
          o2[x] = (v[4 * x] + v[4 * x + 1] + v[4 * x + 2] + v[4 * x + 3]) / 16;
          o3[x] = (w[4 * x] + w[4 * x + 1] + w[4 * x + 2] + w[4 * x + 3]) / 16;
        }
      }
    }
  });
  lap();
  for (int c = 0; c < 2; c++) {
    Img v;
    blur(S.vq[c], v, .96f);
    vector<V> bin(16);
    for (int y = 0; y < v.h; y += 2)
      for (int x = 0; x < v.w; x += 2)
        bin[min(15, (int)(S.gq.r(y)[x] / 16))].push_back(v.r(y)[x]);
    float n[16];
    int ok[16], no = 0;
    for (int i = 0; i < 16; i++)
      if (bin[i].size() > 200) {
        size_t p = bin[i].size() * 15 / 100;
        nth_element(bin[i].begin(), bin[i].begin() + p, bin[i].end());
        n[i] = bin[i][p];
        ok[no++] = i;
      }
    if (!no) {
      n[0] = 0;
      ok[no++] = 0;
    }
    for (int i = 0, j = 0; i < 16; i++) {
      while (j + 1 < no && ok[j + 1] <= i)
        j++;
      if (i <= ok[0])
        n[i] = n[ok[0]];
      else if (ok[j] != i)
        n[i] = j + 1 < no
                   ? n[ok[j]] +
                         (n[ok[j + 1]] - n[ok[j]]) * (i - ok[j]) /
                             (ok[j + 1] - ok[j])
                   : n[ok[j]];
    }
    const float hi = c ? 3 : 4, lo = .3f;
    S.F[c].set(v.w, v.h);
    for (int y = 0; y < v.h; y++) {
      const float *p = v.r(y), *g = S.gq.r(y);
      float *o = S.F[c].r(y);
      for (int x = 0; x < v.w; x++) {
        float z = min(max(g[x] / 16 - .5f, 0.f), 14.9999f);
        int i = z;
        z -= i;
        float q = n[i] * (1 - z) + n[i + 1] * z, sl = st_[min(255, (int)g[x])],
              w = min(max(1 - 3 * sl * sl * sl * sl * q / (p[x] + 1e-6f), 0.f),
                      1.f);
        o[x] = hi * w + lo * (1 - w) / sl - 1;
      }
    }
  }
  lap();
  par(nb, [&](int k) {
    V a(W + 4), b(W + 4);
    for (int y = k * Bk; y < min(H, k * Bk + Bk); y++) {
      up(S.F[0], 4, y, W, a.data());
      up(S.F[1], 4, y, W, b.data());
      const float *e = S.E.r(y), *p = a.data(), *q = b.data();
      const hf *u = &S.l[0][(size_t)y * W], *v = &S.l[1][(size_t)y * W];
      uint8_t *o = out + (size_t)y * W;
      for (int x = 0; x < W; x++)
        o[x] = min(max(e[x] + u[x] * p[x] + v[x] * q[x] + .5f, 0.f), 255.f);
      if (col && (y & 1)) {
        const uint8_t *r = o - W;
        const hf *z = &S.uv[(size_t)(y / 2) * W];
        uint8_t *c = out + (size_t)W * H + (size_t)(y / 2) * W;
        for (int x = 0; x < W; x += 2) {
          float t = pw[(r[x] + r[x + 1] + o[x] + o[x + 1] + 2) >> 2];
          c[x] = min(max((float)z[x] * t + 128.5f, 0.f), 255.f);
          c[x + 1] = min(max((float)z[x + 1] * t + 128.5f, 0.f), 255.f);
        }
      }
    }
  });
  lap();
  return min(match[1], match[2]);
}
static const size_t NW = 258 + 24 + (9 * 16 + 16) + (9 * 16 * 32 + 32) +
                         (9 * 32 * 48 + 48) + (9 * 48 * 64 + 64) +
                         4 * (9 * 64 * 64 + 64) + 2 * (65 * 64) + 65 * 24;
static void weights(const float *p) {
  DARK = p[0];
  BRIGHT = p[1];
  memcpy(LUT, p + 2, 1024);
  WT.assign(p + 258, p + NW);
}
#ifndef SHIM
static vector<uint8_t> rd(const char *n, size_t s) {
  vector<uint8_t> v(s);
  FILE *f = fopen(n, "rb");
  if (!f || fread(v.data(), 1, s, f) != s) {
    fprintf(stderr, "cannot read %s\n", n);
    exit(1);
  }
  fclose(f);
  return v;
}
int main(int c, char **v) {
  if (c < 10) {
    fprintf(stderr, "see the first line of hdrnet.cpp\n");
    return 1;
  }
  int W = atoi(v[2]), H = atoi(v[3]);
  T = atoi(v[4]);
  int R = atoi(v[5]);
  auto w = rd(v[1], NW * 4);
  weights((float *)w.data());
  bool col = true;
  const size_t N1 = (size_t)W * H;
  for (int i = 0; i < 3; i++) {
    FILE *g = fopen(v[7 + i], "rb");
    if (g) {
      fseek(g, 0, SEEK_END);
      col &= (size_t)ftell(g) >= N1 * 3 / 2;
      fclose(g);
    }
  }
  const size_t N2 = col ? N1 * 3 / 2 : N1;
  vector<uint8_t> f[3], o(N2);
  for (int i = 0; i < 3; i++)
    f[i] = rd(v[7 + i], N2);
  const uint8_t *q[3] = {f[0].data(), f[1].data(), f[2].data()};
  State S;
  for (int i = 0; i < R; i++) {
    fill(tm_, tm_ + 8, 0);
    double t = now();
    run(S, q, W, H, o.data(), col);
    printf("%.0f ms:", now() - t);
    for (int j = 0; j < 8; j++)
      printf(" %s %.0f", tn[j], tm_[j]);
    puts("");
  }
  if (strcmp(v[6], "-")) {
    FILE *g = fopen(v[6], "wb");
    if (!g || fwrite(o.data(), 1, o.size(), g) != o.size()) {
      fprintf(stderr, "cannot write\n");
      return 1;
    }
    fclose(g);
  }
}
#endif
