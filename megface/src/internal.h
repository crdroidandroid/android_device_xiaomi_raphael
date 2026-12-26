// SPDX-License-Identifier: Apache-2.0
#ifndef MEGFACE_OSS_INTERNAL_H
#define MEGFACE_OSS_INTERNAL_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "megface/mgf.h"
#include "megface/fpp_legacy.h"

namespace mgfoss {

enum class ContextKind {
    Unknown = 0,
    Detector,
    DetectorRect,
    Landmark,
    LandmarkRefiner,
    FaceDetailLandmark,
    Pose,
    EyeStatus,
    MouthStatus,
    AgeGender,
    Minority,
    Blurness,
    Quality,
    Scene,
    Gaze,
    DriverStatus,
    Feature,
    Tracker,
    TwpDetector,
    HandDetector,
    HandKeypoint,
    HumanDetector,
    HumanSegment,
    HumanFineSegment,
    SkeletonDetector,
    Skeleton,
    Depth,
    Flash,
    Fmp,
    IdMix,
    Ir,
    Lip2Text,
    Monochrome,
    RgbIr,
    TwoView,
    TwoPd,
    Denoise,
    Hdr,
    Nnp,
    Gungo
};

struct FaceBox {
    float confidence = 0.0f;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    float landmarks[5][2] = {};
    int track_id = 0;
};

// Converts an arbitrary supported image description to tightly packed BGR.
// Returns false when the plane layout is not recognised.
bool to_bgr(const MG_FPP_IMAGE_INFO &info, std::vector<uint8_t> *bgr,
            int *width, int *height);

// Fused NV21 -> packed BGR with rotation and scaling.  Used by the camera
// HAL path to avoid a second full-frame pass: the FD stream is rotated 90
// degrees and the detector only needs a 320x240 input.
bool to_bgr_rot_scale(const MG_FPP_IMAGE_INFO &info, int rotation,
                      int dst_width, int dst_height,
                      std::vector<uint8_t> *bgr);

// Runs the bundled open-source detector.  Returns false when no backend is
// available in this build.
bool detect_faces(const uint8_t *bgr, int width, int height, int step,
                  std::vector<FaceBox> *faces);

struct ImageSnapshot {
    MG_FPP_IMAGE_INFO info{};
    bool valid = false;
};

} // namespace mgfoss

// Image object created by mg_facepp[0x70] and filled by mg_facepp[0x78].
// Layout verified against the vendor library (libMegviiFacepp 0.5.2):
//   +0x00 int32 width
//   +0x04 int32 height
//   +0x08 int32 format code (2/1/4/0x10/8)
//   +0x0c int32 reserved
//   +0x10 int64 height
//   +0x18 int64 width
//   +0x20..0x6f plane pointer slots
struct FPPImageObj {
    int32_t width;
    int32_t height;
    int32_t format;
    int32_t reserved;
    int64_t height64;
    int64_t width64;
    uint8_t tail[0x50];
};
static_assert(sizeof(FPPImageObj) == 0x70, "image object ABI");
static_assert(offsetof(FPPImageObj, height64) == 0x10, "image ABI");
static_assert(offsetof(FPPImageObj, width64) == 0x18, "image ABI");
static_assert(offsetof(FPPImageObj, tail) == 0x20, "image ABI");

// Image object used by the newer MGF_* API.  Kept separate so the legacy
// 0x70-byte layout above stays byte-exact.
struct MGFImageObj {
    int32_t width;
    int32_t height;
    int32_t format;
    int32_t reserved;
    int64_t height64;
    int64_t width64;
    mgfoss::ImageSnapshot snapshot;
    uint8_t padding[0x50 - sizeof(mgfoss::ImageSnapshot)];
};
static_assert(sizeof(MGFImageObj) == 0x70, "MGF image object ABI");

struct MGFContextObj {
    explicit MGFContextObj(mgfoss::ContextKind k) : kind(k) {}
    virtual ~MGFContextObj() = default;

    mgfoss::ContextKind kind;
    bool enabled = true;
    int width = 0;
    int height = 0;
    std::mutex mutex;
    std::vector<mgfoss::FaceBox> faces;
};

// The legacy Facepp context is a separate object because its ABI is exposed
// to the camera HAL through the mg_facepp table.
struct _MG_FPP_API {
    uint32_t magic = 0x46465050; // 'FPP0'
    // Opaque 56-byte detection-settings block exchanged through table
    // entries 0x38 (get) and 0x40 (set).  The camera HAL owns its layout.
    uint8_t settings[56] = {};
    bool has_settings = false;
    int32_t det_width = 0;
    int32_t det_height = 0;
    int32_t last_count = 0;
    int rotation = 1;      // the one that last found a face
    unsigned misses = 0;   // searches without a face since then
    bool still = false;    // the last two searches found the faces in the same place
    uint64_t last_detect_ns = 0;
    bool has_detect = false;
    std::mutex mutex;
    std::vector<mgfoss::FaceBox> faces;
    std::vector<uint8_t> feature;
    std::vector<uint8_t> last_bgr;
    int last_width = 0;
    int last_height = 0;
};

#endif // MEGFACE_OSS_INTERNAL_H
