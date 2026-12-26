// SPDX-License-Identifier: Apache-2.0
#include "internal.h"

#include <cstdlib>
#include <unordered_map>

namespace {

constexpr const char *kVersion =
    "Megface_Internal_Dev_Only_Jenkins_Job_2262_20190508_152931";
constexpr const char *kBuildNumber = "jenkins_buildNumber_162";

int g_log_level = 0;
int g_global_options[64] = {0};
int g_cpu_sync_level = 0;

std::mutex g_registry_mutex;
std::unordered_map<void *, int> g_registry; // 1=context, 2=image, 3=result

void remember(void *p, int kind) {
    if (!p) return;
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    g_registry[p] = kind;
}

int forget(void *p) {
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    auto it = g_registry.find(p);
    if (it == g_registry.end()) return 0;
    int kind = it->second;
    g_registry.erase(it);
    return kind;
}

MGFFace to_public_face(const mgfoss::FaceBox &in) {
    MGFFace out{};
    out.rect.left = in.left;
    out.rect.top = in.top;
    out.rect.right = in.right;
    out.rect.bottom = in.bottom;
    out.confidence = in.confidence;
    out.id = in.track_id;
    out.track_id = in.track_id;
    for (int i = 0; i < 5; ++i) {
        out.landmarks[i].x = in.landmarks[i][0];
        out.landmarks[i].y = in.landmarks[i][1];
    }
    return out;
}

MGFContextObj *as_context(void *p) {
    if (!p) return nullptr;
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    auto it = g_registry.find(p);
    if (it == g_registry.end() || it->second != 1) return nullptr;
    return static_cast<MGFContextObj *>(p);
}

} // namespace

extern "C" {

void MGF_get_version(const char **version) {
    if (version) *version = kVersion;
}

void MGF_set_log_level(int level) { g_log_level = level; }

void MGF_get_log_level(int *level) {
    if (level) *level = g_log_level;
}

int MGF_set_cpu_sync_level(int level) {
    g_cpu_sync_level = level;
    return 0;
}

int MGF_set_global_option(int option, int value) {
    if (option < 0 || option >= static_cast<int>(sizeof(g_global_options) /
                                                  sizeof(g_global_options[0])))
        return 1;
    g_global_options[option] = value;
    return 0;
}

int MGF_get_global_option(int option, int *value) {
    if (!value || option < 0 ||
        option >= static_cast<int>(sizeof(g_global_options) /
                                   sizeof(g_global_options[0])))
        return 1;
    *value = g_global_options[option];
    return 0;
}

int MGF_get_comparison_algorithm(void) { return 0; }

const char *MGF_class_string(int cls) {
    switch (cls) {
    case 0: return "detector";
    case 1: return "landmark";
    case 2: return "feature";
    case 3: return "tracker";
    default: return "unknown";
    }
}

int MGF_show_class_string(int cls) {
    (void)MGF_class_string(cls);
    return 0;
}

int MGF_get_color_spaces(void) { return 5; }

int MGF_get_feature_score_thresholds(float *out) {
    if (!out) return 1;
    out[0] = 0.0f;
    out[1] = 0.0f;
    return 0;
}

void MGF_shutdown(void) {
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    g_registry.clear();
}

void MGF_release(void *object) {
    if (!object) return;
    int kind = forget(object);
    switch (kind) {
    case 1:
        delete static_cast<MGFContextObj *>(object);
        break;
    case 2:
        delete static_cast<MGFImageObj *>(object);
        break;
    case 3:
        // Result blocks are POD allocations.
        std::free(object);
        break;
    default:
        break;
    }
}

int MGF_make_image(const MGFImageDesc *desc, MGFImageHandle *out) {
    if (!out) return 1;
    *out = nullptr;
    if (!desc || desc->width == 0 || desc->height == 0) return 1;
    auto *image = new (std::nothrow) MGFImageObj{};
    if (!image) return 1;
    image->width = static_cast<int32_t>(desc->width);
    image->height = static_cast<int32_t>(desc->height);
    image->format = MG_FPP_FORMAT_BGR;
    image->height64 = static_cast<int64_t>(desc->height);
    image->width64 = static_cast<int64_t>(desc->width);
    image->snapshot.info.width = static_cast<int32_t>(desc->width);
    image->snapshot.info.height = static_cast<int32_t>(desc->height);
    image->snapshot.info.format = MG_FPP_FORMAT_BGR;
    image->snapshot.info.stride = static_cast<int32_t>(desc->width * 3);
    if (desc->flags & 1u) image->snapshot.info.plane_y = desc->planes[0];
    if (desc->flags & 2u) image->snapshot.info.plane_uv = desc->planes[1];
    image->snapshot.valid = true;
    remember(image, 2);
    *out = image;
    return 0;
}

int MGF_compare_features(MGFContextHandle ctx, const MGFEigenFeature *a,
                         const MGFEigenFeature *b, float *score) {
    if (!ctx || !a || !b || !score) return 1;
    if (!a->data || !b->data || a->size == 0 || b->size != a->size) return 1;
    const float *fa = static_cast<const float *>(a->data);
    const float *fb = static_cast<const float *>(b->data);
    const size_t n = a->size / sizeof(float);
    if (n == 0) return 1;
    double dot = 0.0, na = 0.0, nb = 0.0;
    for (size_t i = 0; i < n; ++i) {
        dot += static_cast<double>(fa[i]) * fb[i];
        na += static_cast<double>(fa[i]) * fa[i];
        nb += static_cast<double>(fb[i]) * fb[i];
    }
    if (na <= 0.0 || nb <= 0.0) return 1;
    *score = static_cast<float>(dot / std::sqrt(na * nb));
    return 0;
}

int MGF_compare_features_MxN(MGFContextHandle ctx, const MGFEigenFeature *a,
                             size_t a_count, const MGFEigenFeature *b,
                             size_t b_count, float *scores) {
    if (!ctx || !scores) return 1;
    for (size_t i = 0; i < a_count; ++i) {
        for (size_t j = 0; j < b_count; ++j) {
            float s = 0.0f;
            if (MGF_compare_features(ctx, &a[i], &b[j], &s) != 0) s = 0.0f;
            scores[i * b_count + j] = s;
        }
    }
    return 0;
}

int MGF_make_detector_context_from_file(const char *path, const void *settings,
                                        MGFContextHandle *out) {
    (void)path;
    (void)settings;
    if (!out) return 1;
    auto *ctx = new (std::nothrow) MGFContextObj(mgfoss::ContextKind::Detector);
    if (!ctx) return 1;
    remember(ctx, 1);
    *out = ctx;
    return 0;
}

int MGF_make_detector_context_from_memory(const void *model, size_t size,
                                          MGFContextHandle *out) {
    (void)model;
    (void)size;
    return MGF_make_detector_context_from_file(nullptr, nullptr, out);
}

int MGF_detect(MGFContextHandle ctx, MGFImageHandle image, const MGFRect *roi,
               MGFDetectResult **out) {
    if (!as_context(ctx) || !image || !out) return 1;
    *out = nullptr;
    std::vector<uint8_t> bgr;
    int width = 0, height = 0;
    if (!mgfoss::to_bgr(image->snapshot.info, &bgr, &width, &height)) return 1;
    std::vector<mgfoss::FaceBox> faces;
    if (!mgfoss::detect_faces(bgr.data(), width, height, width * 3, &faces))
        return 1;
    if (roi) {
        faces.erase(std::remove_if(faces.begin(), faces.end(),
                                   [roi](const mgfoss::FaceBox &f) {
                                       return f.right < roi->left ||
                                              f.left > roi->right ||
                                              f.bottom < roi->top ||
                                              f.top > roi->bottom;
                                   }),
                    faces.end());
    }
    // Keep the result and its face array in one allocation so a single
    // MGF_release() is sufficient.
    const size_t total = sizeof(MGFDetectResult) +
                         faces.size() * sizeof(MGFFace);
    auto *result = static_cast<MGFDetectResult *>(std::calloc(1, total));
    if (!result) return 1;
    result->count = faces.size();
    result->faces = faces.empty()
                        ? nullptr
                        : reinterpret_cast<MGFFace *>(
                              reinterpret_cast<uint8_t *>(result) +
                              sizeof(MGFDetectResult));
    for (size_t i = 0; i < faces.size(); ++i)
        result->faces[i] = to_public_face(faces[i]);
    auto *ctx_obj = as_context(ctx);
    {
        std::lock_guard<std::mutex> lock(ctx_obj->mutex);
        ctx_obj->faces = faces;
    }
    remember(result, 3);
    *out = result;
    return 0;
}

int MGF_detect_rect(MGFContextHandle ctx, MGFImageHandle image,
                    const MGFRect *roi, MGFDetectResult **out) {
    return MGF_detect(ctx, image, roi, out);
}

int MGF_get_face_detail_number(void) { return 106; }
int MGF_get_face_detail_flag(void) { return 0; }

int MGF_densify(MGFContextHandle ctx, const void *in, size_t in_size,
                void **out, size_t *out_size) {
    (void)ctx;
    (void)in;
    if (!out || !out_size) return 1;
    *out = nullptr;
    *out_size = in_size;
    return 1;
}

int MGF_init_snpe(void) { return 1; }
int MGF_extract_for_snpe_support_batch_size(void) { return 0; }

int MGF_set_opencl_cache(void *cache) {
    (void)cache;
    return 1;
}
int MGF_set_opencl_algo_policy(int policy) {
    (void)policy;
    return 1;
}
int MGF_set_opencl_search_algo(int mode) {
    (void)mode;
    return 1;
}
int MGF_clear_opencl_global_data(void) { return 0; }

int MGF_dispatch_func_to_comp_node(int device, int function, void *arg) {
    (void)device;
    (void)function;
    (void)arg;
    return 1;
}

int MGF_describe(MGFContextHandle ctx, const void *input, MGFResult **out) {
    (void)ctx;
    (void)input;
    if (!out) return 1;
    auto *r = static_cast<MGFResult *>(std::calloc(1, sizeof(MGFResult)));
    if (!r) return 1;
    remember(r, 3);
    *out = r;
    return 0;
}

int MGF_denoise_input_size(void) { return 0; }
int MGF_hdr_input_size(void) { return 0; }
int MGF_denoise_model_warmup(MGFContextHandle ctx) {
    (void)ctx;
    return 0;
}
int MGF_hdr_model_warmup(MGFContextHandle ctx) {
    (void)ctx;
    return 0;
}

int MGF_megface_Megface_Internal_Dev_Only_Jenkins_Job_2262_20190508_152931(void) {
    return 1;
}
int mgb_get_extern_c_opr_api_versioned(void) { return 0; }

} // extern "C"

// ---------------------------------------------------------------------------
// Generated family implementations.
// ---------------------------------------------------------------------------

namespace {

MGFContextHandle new_context(mgfoss::ContextKind kind) {
    auto *ctx = new (std::nothrow) MGFContextObj(kind);
    if (ctx) remember(ctx, 1);
    return ctx;
}

int make_ctx_from_file(mgfoss::ContextKind kind, MGFContextHandle *out) {
    if (!out) return 1;
    *out = new_context(kind);
    return *out ? 0 : 1;
}

int make_ctx_from_memory(mgfoss::ContextKind kind, MGFContextHandle *out) {
    return make_ctx_from_file(kind, out);
}

int make_result(MGFResult **out, size_t size = 0x2000) {
    if (!out) return 1;
    void *mem = std::calloc(1, sizeof(MGFResult) + size);
    if (!mem) return 1;
    auto *r = static_cast<MGFResult *>(mem);
    r->data = static_cast<uint8_t *>(mem) + sizeof(MGFResult);
    r->size = size;
    remember(r, 3);
    *out = r;
    return 0;
}

int predict_noop(MGFContextHandle ctx, MGFResult **out) {
    if (!ctx || !out) return 1;
    return make_result(out);
}

} // namespace

// The header declares every creator individually; the following definitions
// cover the families whose behaviour is shared.
extern "C" {
int MGF_make_detector_rect_context_from_file(const char *p, const void *s,
                                             MGFContextHandle *o) {
    (void)p; (void)s;
    return make_ctx_from_file(mgfoss::ContextKind::DetectorRect, o);
}
int MGF_make_detector_rect_context_from_memory(const void *m, size_t z,
                                               MGFContextHandle *o) {
    (void)m; (void)z;
    return make_ctx_from_memory(mgfoss::ContextKind::DetectorRect, o);
}

#define MGF_CTX_PAIR(name, kindv)                                             \
    int MGF_make_##name##_context_from_file(const char *p, const void *s,     \
                                            MGFContextHandle *o) {            \
        (void)p; (void)s;                                                     \
        return make_ctx_from_file(mgfoss::ContextKind::kindv, o);             \
    }                                                                         \
    int MGF_make_##name##_context_from_memory(const void *m, size_t z,        \
                                              MGFContextHandle *o) {          \
        (void)m; (void)z;                                                     \
        return make_ctx_from_memory(mgfoss::ContextKind::kindv, o);           \
    }

MGF_CTX_PAIR(landmark, Landmark)
MGF_CTX_PAIR(landmark_refiner, LandmarkRefiner)
MGF_CTX_PAIR(face_detail_lmk, FaceDetailLandmark)
MGF_CTX_PAIR(pose, Pose)
MGF_CTX_PAIR(eye_status, EyeStatus)
MGF_CTX_PAIR(mouth_status, MouthStatus)
MGF_CTX_PAIR(age_gender, AgeGender)
MGF_CTX_PAIR(minority, Minority)
MGF_CTX_PAIR(blurness, Blurness)
MGF_CTX_PAIR(quality, Quality)
MGF_CTX_PAIR(scene, Scene)
MGF_CTX_PAIR(gaze, Gaze)
MGF_CTX_PAIR(driver_status, DriverStatus)
MGF_CTX_PAIR(feature, Feature)
MGF_CTX_PAIR(tracker, Tracker)
MGF_CTX_PAIR(twp_detector, TwpDetector)
MGF_CTX_PAIR(nnp, Nnp)
MGF_CTX_PAIR(denoise, Denoise)
MGF_CTX_PAIR(hdr, Hdr)

int MGM_make_human_segmentation_context_v2_from_file(
    const char *p, const void *s, MGFContextHandle *o) {
    (void)p; (void)s;
    return make_ctx_from_file(mgfoss::ContextKind::HumanSegment, o);
}
int MGM_make_human_segmentation_context_v2_from_memory(
    const void *m, size_t z, MGFContextHandle *o) {
    (void)m; (void)z;
    return make_ctx_from_memory(mgfoss::ContextKind::HumanSegment, o);
}

#define MGF_CTX_PAIR_PREFIX(pfx, name, kindv)                                 \
    int pfx##_make_##name##_context_from_file(const char *p, const void *s,   \
                                              MGFContextHandle *o) {          \
        (void)p; (void)s;                                                     \
        return make_ctx_from_file(mgfoss::ContextKind::kindv, o);             \
    }                                                                         \
    int pfx##_make_##name##_context_from_memory(const void *m, size_t z,      \
                                                MGFContextHandle *o) {        \
        (void)m; (void)z;                                                     \
        return make_ctx_from_memory(mgfoss::ContextKind::kindv, o);           \
    }

MGF_CTX_PAIR_PREFIX(MGH, detector, HandDetector)
MGF_CTX_PAIR_PREFIX(MGH, keypoint, HandKeypoint)
MGF_CTX_PAIR_PREFIX(MGM, human_segmentation, HumanSegment)
MGF_CTX_PAIR_PREFIX(MGM, human_fine_segmentation, HumanFineSegment)
MGF_CTX_PAIR_PREFIX(MGM, gungo, Gungo)
MGF_CTX_PAIR_PREFIX(MGM, human_detect, HumanDetector)
MGF_CTX_PAIR_PREFIX(MGM, skeleton, Skeleton)
MGF_CTX_PAIR_PREFIX(MGM, skeleton_detect, SkeletonDetector)
MGF_CTX_PAIR_PREFIX(MGL, depth, Depth)
MGF_CTX_PAIR_PREFIX(MGL, flash, Flash)
MGF_CTX_PAIR_PREFIX(MGL, fmp, Fmp)
MGF_CTX_PAIR_PREFIX(MGL, idmix, IdMix)
MGF_CTX_PAIR_PREFIX(MGL, ir, Ir)
MGF_CTX_PAIR_PREFIX(MGL, lip2text, Lip2Text)
MGF_CTX_PAIR_PREFIX(MGL, rgb_ir, RgbIr)
MGF_CTX_PAIR_PREFIX(MGL, two_view, TwoView)
MGF_CTX_PAIR_PREFIX(MGL, twopd, TwoPd)

int MGL_make_monochrome_context(MGFContextHandle *o) {
    if (!o) return 1;
    *o = new_context(mgfoss::ContextKind::Monochrome);
    return *o ? 0 : 1;
}

// Predictors without a dedicated implementation return a zero-filled result.
int MGF_predict_landmark(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                         MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_landmark_refine(MGFContextHandle c, MGFImageHandle, MGFFace *,
                                int, MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_landmark_attribute(MGFContextHandle c, MGFImageHandle,
                                   MGFFace *, int, MGFResult **o) {
    return predict_noop(c, o);
}
int MGF_predict_pose(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                     MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_eye_status(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                           MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_mouth_status(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                             MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_age_gender(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                           MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_minority(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                         MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_blurness(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                         MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_blurness_from_rect(MGFContextHandle c, MGFImageHandle,
                                   const MGFRect *, MGFResult **o) {
    return predict_noop(c, o);
}
int MGF_predict_quality(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                        MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_scene(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGF_predict_gaze(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                     MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_driver_status(MGFContextHandle c, MGFImageHandle, MGFFace *,
                              int, MGFResult **o) { return predict_noop(c, o); }
int MGF_predict_nnp(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGF_predict_denoise(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGF_predict_hdr(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}

int MGF_extract(MGFContextHandle ctx, MGFImageHandle *images, MGFFace *faces,
                int count, MGFResult **out) {
    (void)images;
    (void)faces;
    (void)count;
    return predict_noop(ctx, out);
}
int MGF_extract_from_rect(MGFContextHandle ctx, MGFImageHandle image,
                          const MGFRect *, MGFResult **out) {
    (void)image;
    return predict_noop(ctx, out);
}
int MGF_extract_for_snpe(MGFContextHandle ctx, MGFImageHandle *images,
                         MGFFace *faces, int count, MGFResult **out) {
    (void)images; (void)faces; (void)count;
    return predict_noop(ctx, out);
}

int MGF_track_frame(MGFContextHandle ctx, MGFImageHandle image,
                    MGFDetectResult **out) {
    return MGF_detect(ctx, image, nullptr, out);
}
int MGF_set_tracker_detector_options(MGFContextHandle ctx, int index,
                                     const void *options) {
    (void)ctx; (void)index; (void)options;
    return 0;
}
int MGF_tracker_wake_up(MGFContextHandle ctx) { (void)ctx; return 0; }
int MGF_remove_track(MGFContextHandle ctx, int track_id) {
    (void)ctx; (void)track_id; return 0;
}
int MGF_reset_tracker_context(MGFContextHandle ctx) {
    if (!ctx) return 1;
    auto *c = as_context(ctx);
    if (!c) return 1;
    std::lock_guard<std::mutex> lock(c->mutex);
    c->faces.clear();
    return 0;
}

int MGF_twp_detect(MGFContextHandle ctx, MGFImageHandle image,
                   const MGFRect *roi, MGFDetectResult **out) {
    return MGF_detect(ctx, image, roi, out);
}
int MGH_detect(MGFContextHandle ctx, MGFImageHandle image, const MGFRect *roi,
               MGFDetectResult **out) {
    return MGF_detect(ctx, image, roi, out);
}
int MGH_predict_keypoint(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                         MGFResult **o) { return predict_noop(c, o); }
int MGM_detect(MGFContextHandle c, MGFImageHandle i, MGFDetectResult **o) {
    return MGF_detect(c, i, nullptr, o);
}
int MGM_human_detect(MGFContextHandle c, MGFImageHandle i, MGFDetectResult **o) {
    return MGF_detect(c, i, nullptr, o);
}
int MGM_segment(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGM_segment_v2(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGM_fine_segment(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGM_skeleton_detect(MGFContextHandle c, MGFImageHandle i,
                        MGFDetectResult **o) {
    return MGF_detect(c, i, nullptr, o);
}
int MGM_skeleton(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}

int MGL_depth_classify(MGFContextHandle c, MGFImageHandle, MGFFace *, int,
                       MGFResult **o) { return predict_noop(c, o); }
int MGL_flash_process_frame(MGFContextHandle c, MGFImageHandle, void *,
                            MGFResult **o) { return predict_noop(c, o); }
int MGL_flash_infer(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_fmp_classify_pre(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_fmp_classify(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_fmp_classify_result(MGFContextHandle c, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_fmp_get_result_flags(MGFContextHandle ctx, int *flags) {
    if (!ctx || !flags) return 1;
    *flags = 0;
    return 0;
}
int MGL_idmix_classify(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_idmix_get_result_flags(MGFContextHandle ctx, int *flags) {
    if (!ctx || !flags) return 1;
    *flags = 0;
    return 0;
}
int MGL_ir_classify(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_ir_get_result_flags(MGFContextHandle ctx, int *flags) {
    if (!ctx || !flags) return 1;
    *flags = 0;
    return 0;
}
int MGL_lip2text_begin(MGFContextHandle ctx) { return ctx ? 0 : 1; }
int MGL_lip2text_process(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_lip2text_end(MGFContextHandle c, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_monochrome_classify(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_rgb_ir_classify(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_rgb_ir_get_result_flags(MGFContextHandle ctx, int *flags) {
    if (!ctx || !flags) return 1;
    *flags = 0;
    return 0;
}
int MGL_two_view_predict(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_twopd_classify(MGFContextHandle c, MGFImageHandle, MGFResult **o) {
    return predict_noop(c, o);
}
int MGL_twopd_set_options(MGFContextHandle ctx, const void *options) {
    (void)ctx; (void)options; return 0;
}

} // extern "C"
