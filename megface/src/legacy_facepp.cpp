// SPDX-License-Identifier: Apache-2.0
//
// libMegviiFacepp-0.5.2.so ABI replacement.
//
// The vendor library exports:
//   * mg_facepp          - 26-entry function table (208 bytes)
//   * FPP_GetRect        - _ZN12megvii_cloud6facepp11FPP_GetRect...
//   * FPP_GetLandmark    - _ZN12megvii_cloud6facepp15FPP_GetLandmark...
//   * FPP_GetFaceLandmark- _ZN12megvii_cloud6facepp19FPP_GetFaceLandmark...
//
// The camera HAL dlopen()s the library, resolves mg_facepp and drives the
// whole pipeline through the table.  Implementations below are original
// code; the model bundle is intentionally not required for the API to work.

#include "internal.h"
#include <unordered_set>
#if defined(__ANDROID__) && defined(MGF_DEBUG_LOG)
#include <android/log.h>
#define MGF_LOG(...) __android_log_print(ANDROID_LOG_ERROR, "megface_oss", __VA_ARGS__)
#else
#define MGF_LOG(...) do {} while (0)
#endif
#include <cstdio>
#include <ctime>
#include <cstdlib>

namespace {

std::mutex g_img_mutex;
std::unordered_set<void *> g_images;

constexpr const char *kBuildNumber = "jenkins_buildNumber_162";
constexpr const char *kVersion = "MegviiFaceppv2 0.5.2A";

void orientation_to_rect(int orientation, const mgfoss::FaceBox &in,
                         int width, int height, MG_DETECT_RECT *out) {
    int l = in.left, t = in.top, r = in.right, b = in.bottom;
    int o = ((orientation % 360) + 360) % 360;
    if (o == 90) {
        int nl = t, nt = height - r, nr = b, nb = height - l;
        l = nl; t = nt; r = nr; b = nb;
    } else if (o == 180) {
        int nl = width - r, nt = height - b, nr = width - l,
            nb = height - t;
        l = nl; t = nt; r = nr; b = nb;
    } else if (o == 270) {
        int nl = width - b, nt = l, nr = width - t, nb = r;
        l = nl; t = nt; r = nr; b = nb;
    }
    out->confidence = in.confidence;
    out->angle = 0.0f;
    out->left = l;
    out->top = t;
    out->right = r;
    out->bottom = b;
}

int ensure_api(_MG_FPP_API *api) {
    return api && api->magic == 0x46465050 ? 0 : 2;
}

// Reconstruct a plane description from the vendor image object.  The HAL
// calls table 0x78 with (image, buffer, 2); the vendor stores the buffer in
// one of the tail slots and records a format code.  Code 4 is the single
// contiguous NV21 plane used by the camera HAL.
// Rotate a packed BGR image.  mode 1 = 90 deg counter-clockwise (the
// orientation of the camera FD stream on this platform), 2 = 90 deg
// clockwise, 3 = 180 deg.
void rotate_bgr(const uint8_t *src, int w, int h, int mode,
                std::vector<uint8_t> *dst, int *ow, int *oh) {
    int dw = w, dh = h;
    if (mode == 1 || mode == 2) { dw = h; dh = w; }
    dst->resize(static_cast<size_t>(dw) * dh * 3);
    for (int y = 0; y < h; ++y) {
        const uint8_t *row = src + static_cast<size_t>(y) * w * 3;
        for (int x = 0; x < w; ++x) {
            int xp, yp;
            if (mode == 1) { xp = y; yp = w - 1 - x; }
            else if (mode == 2) { xp = h - 1 - y; yp = x; }
            else { xp = w - 1 - x; yp = h - 1 - y; }
            std::memcpy(dst->data() + (static_cast<size_t>(yp) * dw + xp) * 3,
                        row + static_cast<size_t>(x) * 3, 3);
        }
    }
    *ow = dw;
    *oh = dh;
}

// Map a rectangle produced on the rotated image back to frame coordinates.
void unrotate_rect(int mode, int w, int h, mgfoss::FaceBox *f) {
    int l = f->left, t = f->top, r = f->right, b = f->bottom;
    if (mode == 1) {
        f->left = w - 1 - b;
        f->right = w - 1 - t;
        f->top = l;
        f->bottom = r;
    } else if (mode == 2) {
        f->left = t;
        f->right = b;
        f->top = h - 1 - r;
        f->bottom = h - 1 - l;
    } else if (mode == 3) {
        f->left = w - 1 - r;
        f->right = w - 1 - l;
        f->top = h - 1 - b;
        f->bottom = h - 1 - t;
    }
    for (int i = 0; i < 5; ++i) {
        float x = f->landmarks[i][0], y = f->landmarks[i][1];
        if (mode == 1) { f->landmarks[i][0] = w - 1 - y; f->landmarks[i][1] = x; }
        else if (mode == 2) { f->landmarks[i][0] = y; f->landmarks[i][1] = h - 1 - x; }
        else if (mode == 3) { f->landmarks[i][0] = w - 1 - x; f->landmarks[i][1] = h - 1 - y; }
    }
}



bool image_to_info(const FPPImageObj *img, MG_FPP_IMAGE_INFO *info) {
    if (!img || img->width <= 0 || img->height <= 0) return false;
    std::memset(info, 0, sizeof(*info));
    info->width = img->width;
    info->height = img->height;
    const uint8_t *tail = img->tail;
    const void *plane = nullptr;
    switch (img->format) {
    case 2: // BGR
        std::memcpy(&plane, tail + 0x00, sizeof(plane));
        info->format = MG_FPP_FORMAT_BGR;
        info->stride = img->width * 3;
        break;
    case 1: // RGB
        std::memcpy(&plane, tail + 0x08, sizeof(plane));
        info->format = MG_FPP_FORMAT_RGB;
        info->stride = img->width * 3;
        break;
    case 4: // NV21, single contiguous plane
        std::memcpy(&plane, tail + 0x10, sizeof(plane));
        info->format = MG_FPP_FORMAT_NV21;
        info->stride = img->width;
        break;
    case 8: // GRAY
        std::memcpy(&plane, tail + 0x18, sizeof(plane));
        info->format = MG_FPP_FORMAT_GRAY;
        info->stride = img->width;
        break;
    case 0x10: // I420 (Y plane only; chroma assumed contiguous after Y)
        std::memcpy(&plane, tail + 0x20, sizeof(plane));
        info->format = MG_FPP_FORMAT_I420;
        info->stride = img->width;
        break;
    default:
        return false;
    }
    if (!plane) return false;
    info->plane_y = const_cast<void *>(plane);
    if (info->format == MG_FPP_FORMAT_NV21) {
        info->plane_uv = static_cast<uint8_t *>(info->plane_y) +
                         static_cast<size_t>(img->width) * img->height;
    } else if (info->format == MG_FPP_FORMAT_I420) {
        size_t y_size = static_cast<size_t>(img->width) * img->height;
        info->plane_uv = static_cast<uint8_t *>(info->plane_y) + y_size;
    }
    return true;
}

// Same number of faces, none moved or grown by more than 15 % of its size.
// Hand-held phones: 6-9 % between two searches is normal.
bool same_place(const std::vector<mgfoss::FaceBox> &before, const std::vector<mgfoss::FaceBox> &now) {
    return before.size() == now.size() &&
           std::all_of(now.begin(), now.end(), [&](const mgfoss::FaceBox &f) {
               const float lim = 0.15f * std::min(f.right - f.left, f.bottom - f.top);
               return std::any_of(before.begin(), before.end(), [&](const mgfoss::FaceBox &b) {
                   return std::abs(f.left - b.left) <= lim && std::abs(f.right - b.right) <= lim &&
                          std::abs(f.top - b.top) <= lim && std::abs(f.bottom - b.bottom) <= lim;
               });
           });
}

int run_detect(_MG_FPP_API *api, void *image, int32_t *out_count) {
    if (ensure_api(api) != 0) return 2;
    if (!out_count) return 1;
    std::lock_guard<std::mutex> lock(api->mutex);
    static const bool no_throttle = getenv("MEGFACE_NO_THROTTLE") != nullptr;
    struct timespec now_ts;
    clock_gettime(CLOCK_MONOTONIC, &now_ts);
    uint64_t now_ns = static_cast<uint64_t>(now_ts.tv_sec) * 1000000000ULL +
                      static_cast<uint64_t>(now_ts.tv_nsec);
    if (!no_throttle && api->has_detect &&
        // 28 ms of CPU per search: 10 a second while a face moves, 3 while it stays, 4 without
        now_ns - api->last_detect_ns < (!api->last_count ? 250000000ULL : api->still ? 300000000ULL : 100000000ULL)) {
        *out_count = api->last_count;
        return 0;
    }
    api->last_detect_ns = now_ns;
    api->has_detect = true;
#ifdef MGF_DEBUG_LOG
    if (image) {
        const unsigned *w = (const unsigned *)image;
        MGF_LOG("image %p raw", image);
        for (int i = 0; i < 28; i += 7)
            MGF_LOG("  +%02x: %08x %08x %08x %08x %08x %08x %08x", i*4,
                    w[i], w[i+1], w[i+2], w[i+3], w[i+4], w[i+5], w[i+6]);
    }
#endif

    MG_FPP_IMAGE_INFO info{};
    bool have = image_to_info(static_cast<FPPImageObj *>(image), &info);
    std::vector<mgfoss::FaceBox> before;
    before.swap(api->faces);
    api->last_bgr.clear();
    api->last_width = api->last_height = 0;
    MGF_LOG("detect have=%d w=%d h=%d fmt=%d y=%p uv=%p stride=%d",
            (int)have, info.width, info.height, info.format, info.plane_y,
            info.plane_uv, info.stride);
    if (have) {
        float threshold = 0.6f;
        int max_faces = 10;
        if (api->has_settings) {
            std::memcpy(&threshold, api->settings + 32, sizeof(threshold));
            std::memcpy(&max_faces, api->settings + 0, sizeof(max_faces));
        }
        if (!(threshold > 0.0f && threshold <= 1.0f)) threshold = 0.6f;
        if (threshold < 0.5f) threshold = 0.5f;
        if (max_faces <= 0 || max_faces > 64) max_faces = 10;

        bool done = false;
        // Camera path: the frame is landscape in sensor orientation, so how the
        // face lies in it depends on the camera (front and rear are mounted
        // opposite ways) and on how the phone is held.  One search per call:
        // the rotation that last worked, then the others in turn.
        if (!done && info.format == MG_FPP_FORMAT_NV21 && info.width > info.height) {
            static const int modes[4] = {1, 2, 0, 3};
            const bool probe = api->misses % 2 == 1;
            const int mode = probe ? modes[(api->misses / 2) % 4] : api->rotation;
            const bool turned = mode == 1 || mode == 2;
            const float scale = 320.0f / info.width;
            const int lw = 320, lh = static_cast<int>(info.height * scale);
            const int dw = turned ? lh : lw, dh = turned ? lw : lh;
            static thread_local std::vector<uint8_t> small;
            if (mgfoss::to_bgr_rot_scale(info, mode, dw, dh, &small)) {
                std::vector<mgfoss::FaceBox> faces;
                mgfoss::detect_faces(small.data(), dw, dh, dw * 3, &faces);
                faces.erase(
                    std::remove_if(faces.begin(), faces.end(),
                                   [threshold](const mgfoss::FaceBox &f) {
                                       return f.confidence < threshold;
                                   }),
                    faces.end());
                if (static_cast<int>(faces.size()) > max_faces)
                    faces.resize(static_cast<size_t>(max_faces));
                for (auto &f : faces) {
                    f.left = static_cast<int>(f.left / scale);
                    f.right = static_cast<int>(f.right / scale);
                    f.top = static_cast<int>(f.top / scale);
                    f.bottom = static_cast<int>(f.bottom / scale);
                    for (auto &p : f.landmarks) { p[0] /= scale; p[1] /= scale; }
                    unrotate_rect(mode, info.width, info.height, &f);
                }
                if (faces.empty()) ++api->misses;
                else {
                    // Large faces are also found lying down, with a worse box:
                    // eyes to mouth tells the right rotation for the next call.
                    const auto &p = faces[0].landmarks;
                    const float dx = p[3][0] + p[4][0] - p[0][0] - p[1][0];
                    const float dy = p[3][1] + p[4][1] - p[0][1] - p[1][1];
                    api->rotation = std::fabs(dx) > std::fabs(dy) ? (dx < 0 ? 1 : 2) : (dy > 0 ? 0 : 3);
                    api->misses = 0;
                }
                api->faces.swap(faces);
                api->det_width = info.width;
                api->det_height = info.height;
                MGF_LOG("detect rotation=%d faces=%d", mode, (int)api->faces.size());
                done = true;
            }
        }
        // Fallback for non-landscape (self-test) or unusual formats.
        if (!done) {
            std::vector<uint8_t> bgr;
            int w = 0, h = 0;
            if (mgfoss::to_bgr(info, &bgr, &w, &h)) {
                std::vector<mgfoss::FaceBox> faces;
                mgfoss::detect_faces(bgr.data(), w, h, w * 3, &faces);
                faces.erase(
                    std::remove_if(faces.begin(), faces.end(),
                                   [threshold](const mgfoss::FaceBox &f) {
                                       return f.confidence < threshold;
                                   }),
                    faces.end());
                if (static_cast<int>(faces.size()) > max_faces)
                    faces.resize(static_cast<size_t>(max_faces));
                if (!faces.empty()) {
                    api->last_bgr = bgr;
                    api->last_width = w;
                    api->last_height = h;
                }
                api->faces.swap(faces);
                api->det_width = w;
                api->det_height = h;
            }
        }
    }
    api->last_count = static_cast<int32_t>(api->faces.size());
    api->still = same_place(before, api->faces);
    *out_count = api->last_count;
    return 0;
}


void make_feature(_MG_FPP_API *api, std::vector<uint8_t> *feature) {
    feature->assign(128 * sizeof(float), 0);
    if (api->last_bgr.empty() || api->faces.empty()) return;
    float *f = reinterpret_cast<float *>(feature->data());
    const mgfoss::FaceBox &face = api->faces.front();
    int x0 = std::max(0, face.left), y0 = std::max(0, face.top);
    int x1 = std::min(api->last_width, face.right);
    int y1 = std::min(api->last_height, face.bottom);
    if (x1 <= x0 || y1 <= y0) return;
    double sums[48] = {0};
    size_t n = 0;
    for (int y = y0; y < y1; y += 2) {
        const uint8_t *row = api->last_bgr.data() +
                             static_cast<size_t>(y) * api->last_width * 3;
        for (int x = x0; x < x1; x += 2) {
            const uint8_t *p = row + x * 3;
            int bucket = ((y - y0) * 4 / (y1 - y0)) * 4 +
                         ((x - x0) * 4 / (x1 - x0));
            sums[bucket * 3 + 0] += p[0];
            sums[bucket * 3 + 1] += p[1];
            sums[bucket * 3 + 2] += p[2];
            ++n;
        }
    }
    if (!n) return;
    for (int i = 0; i < 48; ++i) f[i] = static_cast<float>(sums[i] / n / 255.0);
    // Deterministic expansion so every slot is defined.
    for (int i = 48; i < 128; ++i) f[i] = f[i % 48] * 0.5f;
    double norm = 0.0;
    for (int i = 0; i < 128; ++i) norm += f[i] * f[i];
    norm = std::sqrt(norm);
    if (norm > 0.0) {
        for (int i = 0; i < 128; ++i) f[i] = static_cast<float>(f[i] / norm);
    }
}

int fill_landmarks(_MG_FPP_API *api, int index, int type, MG_POINT *out) {
    if (ensure_api(api) != 0) return 2;
    if (!out) return 1;
    if (index < 0 || index >= static_cast<int>(api->faces.size())) return 1;
    int points = 0;
    if (type == 0x51) points = 81;       // 0x288 bytes
    else if (type == 0x54) points = 84;  // 0x2a0 bytes
    else if (type == 0x65 || type == 0x6a) points = 106;
    else return 1;                       // vendor writes nothing for other tags
    const mgfoss::FaceBox &face = api->faces[index];
    std::memset(out, 0, sizeof(MG_POINT) * static_cast<size_t>(points));
    for (int i = 0; i < 5 && i < points; ++i) {
        out[i].x = face.landmarks[i][0];
        out[i].y = face.landmarks[i][1];
    }
    // Spread the remaining points over the face rect so consumers that
    // index into them see finite values instead of a hard failure.
    for (int i = 5; i < points; ++i) {
        float t = static_cast<float>(i - 5) /
                  static_cast<float>(points > 6 ? points - 6 : 1);
        out[i].x = face.left + t * (face.right - face.left);
        out[i].y = face.top + (1.0f - t) * (face.bottom - face.top);
    }
    return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Table entry implementations
// ---------------------------------------------------------------------------

extern "C" {

static int fpp_init(const void *model, size_t size, _MG_FPP_API **out) {
    MGF_LOG("init model=%p size=%zu out=%p", model, size, out);
    (void)model;
    (void)size;
    if (!out) return 1;
    auto *api = new (std::nothrow) _MG_FPP_API();
    if (!api) return 1;
    *out = api;
    return 0;
}

static int fpp_init_ex(const void *model, size_t size, int arg2, int arg3,
                       _MG_FPP_API **out) {
    MGF_LOG("init_ex model=%p size=%zu a2=%d a3=%d out=%p", model, size, arg2,
            arg3, out);
    (void)arg2;
    (void)arg3;
    return fpp_init(model, size, out);
}

static int fpp_destroy(_MG_FPP_API *api) {
    if (ensure_api(api) != 0) return 2;
    api->magic = 0;
    delete api;
    return 0;
}

static const char *fpp_build_number(void) { return kBuildNumber; }
static const char *fpp_version(void) { return kVersion; }
static const char *fpp_unused_string(void) { return nullptr; }
static int fpp_unsupported(void) { return 1; }

static int fpp_get_image_info(_MG_FPP_API *api, MG_FPP_IMAGE_INFO *out) {
    MGF_LOG("get_settings api=%p out=%p", api, out);
    if (ensure_api(api) != 0) return 2;
    if (!out) return 1;
    std::lock_guard<std::mutex> lock(api->mutex);
    std::memcpy(out, api->settings, sizeof(api->settings));
    return 0;
}

static int fpp_set_image_info(_MG_FPP_API *api, const MG_FPP_IMAGE_INFO *in) {
    MGF_LOG("set_settings api=%p in=%p", api, in);
    if (ensure_api(api) != 0) return 2;
    if (!in) return 1;
    std::lock_guard<std::mutex> lock(api->mutex);
    std::memcpy(api->settings, in, sizeof(api->settings));
    api->has_settings = true;
    // The HAL's 56-byte settings block carries the detector geometry at
    // +24/+28 (width/height) and rotation at +4.  Keep them for FPP_GetRect.
    int32_t w = 0, h = 0, rot = 0;
    std::memcpy(&w, api->settings + 24, sizeof(w));
    std::memcpy(&h, api->settings + 28, sizeof(h));
    std::memcpy(&rot, api->settings + 4, sizeof(rot));
    if (w > 0) api->det_width = w;
    if (h > 0) api->det_height = h;
    (void)rot;
#ifdef MGF_DEBUG_LOG
    {
        const unsigned *q = (const unsigned *)in;
        MGF_LOG("settings raw %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x",
                q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7],
                q[8], q[9], q[10], q[11], q[12], q[13]);
    }
#endif
    return 0;
}

static int fpp_detect(_MG_FPP_API *api, void *image, int32_t *out_count,
                      void *reg_x3, void *reg_x4) {
    MGF_LOG("detect args api=%p image=%p out=%p x3=%p x4=%p", api, image,
            out_count, reg_x3, reg_x4);
#ifdef MGF_DEBUG_LOG
    if (image) {
        const unsigned *w = (const unsigned *)image;
        MGF_LOG("image full %p", image);
        for (int i = 0; i < 36; i += 6)
            MGF_LOG("  +%02x: %08x %08x %08x %08x %08x %08x", i * 4,
                    w[i], w[i+1], w[i+2], w[i+3], w[i+4], w[i+5]);
    }
#endif
    return run_detect(api, image, out_count);
}

static int fpp_detect_rect(_MG_FPP_API *api, void *image,
                           const MG_DETECT_RECT *roi, int32_t *out_count) {
    (void)roi;
    return run_detect(api, image, out_count);
}

static int fpp_face_count(_MG_FPP_API *api, int32_t *out_count) {
    if (ensure_api(api) != 0) return 2;
    if (!out_count) return 1;
    *out_count = api->last_count;
    return 0;
}

static int fpp_make_image(int width, int height, void **out) {
    MGF_LOG("make_image_entry %dx%d out=%p", width, height, out);
    if (!out || width <= 0 || height <= 0) return 1;
    auto *image = new (std::nothrow) FPPImageObj{};
    if (!image) return 1;
    image->width = width;
    image->height = height;
    image->format = 0;
    image->height64 = height;
    image->width64 = width;
    {
        std::lock_guard<std::mutex> lock(g_img_mutex);
        g_images.insert(image);
    }
    *out = image;
    MGF_LOG("make_image %dx%d -> %p", width, height, image);
    return 0;
}

// Table entry 0x78.  The vendor ABI is
//   int set_image_data(void *image, const void *buffer, int format)
// where the image must come from make_image and format is the HAL's image
// format index (2 == NV21, the value used by camera.qcom.so).
static int fpp_set_image_data(void *image, const void *buffer, int format) {
    MGF_LOG("set_image_data image=%p buffer=%p fmt=%d", image, buffer, format);
    if (!image) return 2;
    if (!buffer) return 1;
    auto *img = static_cast<FPPImageObj *>(image);
    std::memset(img->tail, 0, sizeof(img->tail));
    img->height64 = img->height;
    img->width64 = img->width;
    const void *p = buffer;
    switch (format) {
    case 0:
        img->format = 2;
        std::memcpy(img->tail + 0x00, &p, sizeof(p));
        break;
    case 1:
        img->format = 1;
        std::memcpy(img->tail + 0x08, &p, sizeof(p));
        break;
    case 2:
        img->format = 4;
        std::memcpy(img->tail + 0x10, &p, sizeof(p));
        break;
    case 3:
        img->format = 0x10;
        std::memcpy(img->tail + 0x20, &p, sizeof(p));
        break;
    case 4:
        img->format = 8;
        std::memcpy(img->tail + 0x18, &p, sizeof(p));
        break;
    default:
        return 1;
    }
    return 0;
}

// Table entry 0x80: destroys an image object created by 0x70.
static int fpp_destroy_object(void *object) {
    MGF_LOG("destroy_image %p", object);
    if (!object) return 2;
    bool owned = false;
    {
        std::lock_guard<std::mutex> lock(g_img_mutex);
        owned = g_images.erase(object) != 0;
    }
    if (owned) delete static_cast<FPPImageObj *>(object);
    return 0;
}

static int fpp_get_rect(_MG_FPP_API *api, int index, int orientation,
                        MG_DETECT_RECT *out) {
    if (ensure_api(api) != 0) return 2;
    if (!out) return 1;
    if (index < 0 || index >= static_cast<int>(api->faces.size())) return 1;
    orientation_to_rect(orientation, api->faces[index], api->det_width,
                        api->det_height, out);
    MGF_LOG("get_rect idx=%d conf=%.4f rect=[%d,%d,%d,%d] orient=%d",
            index, out->confidence, out->left, out->top, out->right,
            out->bottom, orientation);
    return 0;
}

static int fpp_get_face_rect(_MG_FPP_API *api, int index,
                             MG_DETECT_RECT *out) {
    return fpp_get_rect(api, index, 0, out);
}

static int fpp_get_feature(_MG_FPP_API *api, void *out, size_t len) {
    if (ensure_api(api) != 0) return 2;
    if (!out || len == 0) return 1;
    std::vector<uint8_t> feature;
    make_feature(api, &feature);
    if (len < feature.size()) return 1;
    std::memcpy(out, feature.data(), feature.size());
    return 0;
}

static int fpp_compare(_MG_FPP_API *api, const void *a, const void *b, int len,
                       double *score) {
    if (ensure_api(api) != 0) return 2;
    if (!a || !b || !score || len <= 0) return 1;
    const float *fa = static_cast<const float *>(a);
    const float *fb = static_cast<const float *>(b);
    const int n = len / static_cast<int>(sizeof(float));
    double dot = 0.0, na = 0.0, nb = 0.0;
    for (int i = 0; i < n; ++i) {
        dot += static_cast<double>(fa[i]) * fb[i];
        na += static_cast<double>(fa[i]) * fa[i];
        nb += static_cast<double>(fb[i]) * fb[i];
    }
    if (na <= 0.0 || nb <= 0.0) return 1;
    *score = dot / std::sqrt(na * nb);
    return 0;
}

static int fpp_reset(_MG_FPP_API *api) {
    if (ensure_api(api) != 0) return 2;
    std::lock_guard<std::mutex> lock(api->mutex);
    api->faces.clear();
    api->last_count = 0;
    return 0;
}

static int fpp_shutdown(void) { return 0; }

static int fpp_auth(void *model, int size, void *out) {
    MGF_LOG("auth model=%p size=%d out=%p", model, size, out);
    (void)model;
    (void)size;
    (void)out;
    // The vendor performs a bundle/expiry check here.  The OSS replacement
    // deliberately accepts any bundle and reports a permissive result.
    return 0;
}

static int fpp_get_face_landmark(_MG_FPP_API *api, int index, int orientation,
                                 int type, MG_POINT *out) {
    (void)orientation;
    return fill_landmarks(api, index, type, out);
}

static int fpp_tracker_wake_up(_MG_FPP_API *api) {
    return ensure_api(api) == 0 ? 0 : 2;
}

} // extern "C"

// ---------------------------------------------------------------------------
// Exported table
// ---------------------------------------------------------------------------

mg_facepp_table mg_facepp = {
    fpp_init,          // 0x00
    fpp_init_ex,       // 0x08
    fpp_destroy,       // 0x10
    fpp_build_number,  // 0x18
    fpp_version,       // 0x20
    fpp_unused_string, // 0x28
    fpp_unsupported,   // 0x30
    fpp_get_image_info,// 0x38
    fpp_set_image_info,// 0x40
    (int (*)(_MG_FPP_API *, void *, int32_t *))fpp_detect, // 0x48
    fpp_detect_rect,   // 0x50
    nullptr,           // 0x58
    fpp_get_rect,      // 0x60
    fpp_face_count,    // 0x68
    fpp_make_image,    // 0x70
    fpp_set_image_data,// 0x78
    fpp_destroy_object,// 0x80
    fpp_get_face_rect, // 0x88
    fpp_get_feature,   // 0x90
    fpp_compare,       // 0x98
    fpp_reset,         // 0xa0
    fpp_shutdown,      // 0xa8
    fpp_auth,          // 0xb0
    fpp_get_face_landmark, // 0xb8
    nullptr,           // 0xc0
    fpp_tracker_wake_up    // 0xc8
};

// ---------------------------------------------------------------------------
// C++ public entry points (exact vendor mangling)
// ---------------------------------------------------------------------------

namespace megvii_cloud {
namespace facepp {

int FPP_GetRect(_MG_FPP_API *api, int index, int orientation,
                MG_DETECT_RECT *out) {
    return fpp_get_rect(api, index, orientation, out);
}

int FPP_GetLandmark(_MG_FPP_API *api, int index, int orientation, int type,
                    MG_POINT *out) {
    (void)orientation;
    return fill_landmarks(api, index, type, out);
}

int FPP_GetFaceLandmark(_MG_FPP_API *api, int index, int orientation, int type,
                        MG_POINT *out) {
    return FPP_GetLandmark(api, index, orientation, type, out);
}

} // namespace facepp
} // namespace megvii_cloud
