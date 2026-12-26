// SPDX-License-Identifier: Apache-2.0
#include "internal.h"

#include "facedetectcnn.h"
#if defined(_OPENMP)
#include <omp.h>
#endif
#if defined(__ANDROID__) && defined(MGF_DEBUG_LOG)
#include <android/log.h>
#define BLOG(...) __android_log_print(ANDROID_LOG_ERROR, "megface_oss", __VA_ARGS__)
#else
#define BLOG(...) do {} while (0)
#endif

namespace mgfoss {

static inline uint8_t clip_u8(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static void yuv_to_bgr(const uint8_t *y, int y_stride, const uint8_t *u,
                       const uint8_t *v, int uv_stride, int width, int height,
                       bool u_first, bool interleaved,
                       std::vector<uint8_t> *bgr) {
    bgr->resize(static_cast<size_t>(width) * height * 3);
    for (int row = 0; row < height; ++row) {
        const uint8_t *yrow = y + static_cast<size_t>(row) * y_stride;
        const uint8_t *urow = u + static_cast<size_t>(row / 2) * uv_stride;
        const uint8_t *vrow = v + static_cast<size_t>(row / 2) * uv_stride;
        uint8_t *dst = bgr->data() + static_cast<size_t>(row) * width * 3;
        for (int col = 0; col < width; ++col) {
            int Y = yrow[col];
            int U, V;
            if (interleaved) {
                // NV21 stores VU, NV12 stores UV.
                size_t idx = static_cast<size_t>(col & ~1);
                U = urow[idx + (u_first ? 0 : 1)];
                V = urow[idx + (u_first ? 1 : 0)];
            } else {
                U = urow[col / 2];
                V = vrow[col / 2];
            }
            int C = Y;
            int D = U - 128;
            int E = V - 128;
            int R = (298 * C + 409 * E + 128) >> 8;
            int G = (298 * C - 100 * D - 208 * E + 128) >> 8;
            int B = (298 * C + 516 * D + 128) >> 8;
            dst[col * 3 + 0] = clip_u8(B);
            dst[col * 3 + 1] = clip_u8(G);
            dst[col * 3 + 2] = clip_u8(R);
        }
    }
}


bool to_bgr_rot_scale(const MG_FPP_IMAGE_INFO &info, int rotation,
                      int dst_width, int dst_height,
                      std::vector<uint8_t> *bgr) {
    if (!bgr || info.format != MG_FPP_FORMAT_NV21) return false;
    if (info.width <= 0 || info.height <= 0 || dst_width <= 0 || dst_height <= 0)
        return false;
    const uint8_t *y = static_cast<const uint8_t *>(info.plane_y);
    const uint8_t *uv = static_cast<const uint8_t *>(info.plane_uv);
    if (!y || !uv) return false;
    const int sw = info.width, sh = info.height;
    const int ys = info.stride > 0 ? info.stride : sw;
    const int rw = (rotation == 1 || rotation == 2) ? sh : sw;
    const int rh = (rotation == 1 || rotation == 2) ? sw : sh;
    bgr->resize(static_cast<size_t>(dst_width) * dst_height * 3);
    uint8_t *dst = bgr->data();
    for (int oy = 0; oy < dst_height; ++oy) {
        int ry = static_cast<int>(static_cast<long long>(oy) * rh / dst_height);
        for (int ox = 0; ox < dst_width; ++ox) {
            int rx = static_cast<int>(static_cast<long long>(ox) * rw / dst_width);
            int x, sy;
            if (rotation == 1) { x = sw - 1 - ry; sy = rx; }
            else if (rotation == 2) { x = ry; sy = sh - 1 - rx; }
            else if (rotation == 3) { x = sw - 1 - rx; sy = sh - 1 - ry; }
            else { x = rx; sy = ry; }
            if (x < 0) x = 0; else if (x >= sw) x = sw - 1;
            if (sy < 0) sy = 0; else if (sy >= sh) sy = sh - 1;
            int Y = y[static_cast<size_t>(sy) * ys + x];
            const uint8_t *uvrow = uv + static_cast<size_t>(sy >> 1) * ys;
            int ux = x & ~1;
            int V = uvrow[ux];
            int U = uvrow[ux + 1];
            int D = U - 128, E = V - 128;
            int R = (298 * Y + 409 * E + 128) >> 8;
            int G = (298 * Y - 100 * D - 208 * E + 128) >> 8;
            int B = (298 * Y + 516 * D + 128) >> 8;
            uint8_t *px = dst + (static_cast<size_t>(oy) * dst_width + ox) * 3;
            px[0] = clip_u8(B);
            px[1] = clip_u8(G);
            px[2] = clip_u8(R);
        }
    }
    return true;
}

bool to_bgr(const MG_FPP_IMAGE_INFO &info, std::vector<uint8_t> *bgr,
            int *width, int *height) {
    if (!bgr || info.width <= 0 || info.height <= 0 || info.width > 16384 ||
        info.height > 16384) {
        return false;
    }
    *width = info.width;
    *height = info.height;
    const size_t npix = static_cast<size_t>(info.width) * info.height;
    const uint8_t *y = static_cast<const uint8_t *>(info.plane_y);
    const uint8_t *uv = static_cast<const uint8_t *>(info.plane_uv);
    if (!y || (uintptr_t)y < 0x10000) {
        BLOG("to_bgr: bad Y pointer %p", y);
        return false;
    }
    if (uv && (uintptr_t)uv < 0x10000) {
        BLOG("to_bgr: bad UV pointer %p", uv);
        uv = nullptr;
    }
    if (info.stride < 0 || info.stride > 32768) {
        BLOG("to_bgr: bad stride %d", info.stride);
        return false;
    }
    const int y_stride = info.stride > 0 ? info.stride : info.width;
    if (y_stride < info.width) {
        BLOG("to_bgr: stride %d < width %d", y_stride, info.width);
        return false;
    }
    const int packed_stride =
        info.stride > 0 ? info.stride : info.width * 3;
    switch (info.format) {
    case MG_FPP_FORMAT_BGR:
    case MG_FPP_FORMAT_RGB: {
        bgr->resize(npix * 3);
        const uint8_t *src = y;
        if (info.format == MG_FPP_FORMAT_BGR) {
            for (int row = 0; row < info.height; ++row) {
                std::memcpy(bgr->data() + static_cast<size_t>(row) * info.width * 3,
                            src + static_cast<size_t>(row) * packed_stride,
                            static_cast<size_t>(info.width) * 3);
            }
        } else {
            for (int row = 0; row < info.height; ++row) {
                const uint8_t *s = src + static_cast<size_t>(row) * packed_stride;
                uint8_t *d = bgr->data() + static_cast<size_t>(row) * info.width * 3;
                for (int col = 0; col < info.width; ++col) {
                    d[col * 3 + 0] = s[col * 3 + 2];
                    d[col * 3 + 1] = s[col * 3 + 1];
                    d[col * 3 + 2] = s[col * 3 + 0];
                }
            }
        }
        return true;
    }
    case MG_FPP_FORMAT_GRAY: {
        bgr->resize(npix * 3);
        for (int row = 0; row < info.height; ++row) {
            const uint8_t *s = y + static_cast<size_t>(row) * y_stride;
            uint8_t *d = bgr->data() + static_cast<size_t>(row) * info.width * 3;
            for (int col = 0; col < info.width; ++col) {
                uint8_t g = s[col];
                d[col * 3 + 0] = g;
                d[col * 3 + 1] = g;
                d[col * 3 + 2] = g;
            }
        }
        return true;
    }
    case MG_FPP_FORMAT_NV21:
    case MG_FPP_FORMAT_NV12: {
        if (!uv) {
            BLOG("to_bgr: NV21 without UV");
            return false;
        }
        // NV21 is VU interleaved, NV12 is UV interleaved.
        yuv_to_bgr(y, y_stride, uv, nullptr, y_stride, info.width, info.height,
                   info.format == MG_FPP_FORMAT_NV12, true, bgr);
        return true;
    }
    case MG_FPP_FORMAT_I420:
    case MG_FPP_FORMAT_YV12: {
        if (!uv) return false;
        // For I420/YV12 the second plane is U and the third starts at
        // plane_uv + stride * height / 2.
        const uint8_t *u = uv;
        const uint8_t *v = uv + static_cast<size_t>(y_stride) * (info.height / 2);
        yuv_to_bgr(y, y_stride, u, v, y_stride / 2, info.width, info.height,
                   info.format == MG_FPP_FORMAT_I420, false, bgr);
        return true;
    }
    default:
        break;
    }

    // Unknown numeric format.  If a chroma plane is present, assume the
    // Qualcomm NV21 convention; otherwise treat the buffer as packed BGR.
    if (uv) {
        yuv_to_bgr(y, y_stride, uv, nullptr, y_stride, info.width, info.height,
                   true, true, bgr);
        return true;
    }
    bgr->resize(npix * 3);
    for (int row = 0; row < info.height; ++row) {
        std::memcpy(bgr->data() + static_cast<size_t>(row) * info.width * 3,
                    y + static_cast<size_t>(row) * packed_stride,
                    static_cast<size_t>(info.width) * 3);
    }
    return true;
}

bool detect_faces(const uint8_t *bgr, int width, int height, int step,
                  std::vector<FaceBox> *faces) {
    if (!bgr || !faces || width <= 0 || height <= 0) return false;
#if defined(_OPENMP)
    // Three workers measured fastest on this SoC; the default (all cores)
    // adds more wake-up/scheduling cost than it saves.
    static const bool omp_ready = []() {
        omp_set_num_threads(3);
        return true;
    }();
    (void)omp_ready;
#endif
    std::vector<unsigned char> buffer(FACEDETECTION_RESULT_BUFFER_SIZE);
    int *result = facedetect_cnn(buffer.data(), const_cast<unsigned char *>(bgr),
                                 width, height, step);
    faces->clear();
    if (!result) return true;
    int count = *result;
    if (count <= 0) return true;
    if (count > FACEDETECTION_RESULT_MAX_FACES) count = FACEDETECTION_RESULT_MAX_FACES;
    faces->reserve(static_cast<size_t>(count));
    const short *base = reinterpret_cast<const short *>(result + 1);
    for (int i = 0; i < count; ++i) {
        const short *p = base + FACEDETECTION_RESULT_STRIDE_SHORTS * i;
        FaceBox f;
        // score, x, y, w, h, then five landmarks
        f.left = p[1];
        f.top = p[2];
        f.right = p[1] + p[3];
        f.bottom = p[2] + p[4];
        f.confidence = static_cast<float>(p[0]) / 100.0f;
        if (f.confidence > 1.0f) f.confidence = 1.0f;
        if (f.confidence < 0.0f) f.confidence = 0.0f;
        for (int k = 0; k < 5; ++k) {
            f.landmarks[k][0] = static_cast<float>(p[5 + k * 2]);
            f.landmarks[k][1] = static_cast<float>(p[6 + k * 2]);
        }
        f.track_id = i + 1;
        faces->push_back(f);
    }
    return true;
}

} // namespace mgfoss
