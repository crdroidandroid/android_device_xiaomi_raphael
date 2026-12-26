/*
 * megface-oss - clean-room, ABI-compatible open source replacement for
 * Megvii libmegface.so and libMegviiFacepp-0.5.2.so.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The public declarations below were reconstructed from the shipped
 * binaries (symbol tables, dynamic relocations, RTTI and decompilation).
 * Only the entry points present in the vendor libraries are declared so
 * that the replacement can be dropped in without relinking consumers.
 */
#ifndef MEGFACE_OSS_MGF_H
#define MEGFACE_OSS_MGF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#define MGF_API __declspec(dllexport)
#else
#define MGF_API __attribute__((visibility("default")))
#endif

/* ------------------------------------------------------------------ */
/* Basic types                                                        */
/* ------------------------------------------------------------------ */

typedef struct MGFContextObj  MGFContextObj;
typedef struct MGFImageObj    MGFImageObj;

typedef MGFContextObj *MGFContextHandle;
typedef MGFImageObj   *MGFImageHandle;

typedef struct MGFPoint {
    float x;
    float y;
} MGFPoint;

typedef struct MGFRect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} MGFRect;

/* A decoded face.  The vendor uses a much larger private structure; the
 * public prefix below is what callers can rely on. */
typedef struct MGFFace {
    MGFRect rect;
    float confidence;
    int32_t id;
    int32_t track_id;
    MGFPoint landmarks[106];
} MGFFace;

/* Image descriptor accepted by MGF_make_image().  0x50 bytes. */
typedef struct MGFImageDesc {
    uint32_t flags;      /* bit N selects planes[N] */
    uint32_t reserved;
    uint64_t width;
    uint64_t height;
    void *planes[7];
} MGFImageDesc;

/* Eigen feature blob used by MGF_compare_features(). */
typedef struct MGFEigenFeature {
    const void *data;
    size_t size;
} MGFEigenFeature;

typedef struct MGFDetectResult {
    MGFFace *faces;
    size_t count;
} MGFDetectResult;

/* Opaque result containers returned by the predict_* family.  They are
 * allocated by the library and freed with MGF_release(). */
typedef struct MGFResult {
    void *data;
    size_t size;
} MGFResult;

/* ------------------------------------------------------------------ */
/* Global runtime                                                     */
/* ------------------------------------------------------------------ */

MGF_API void  MGF_get_version(const char **version);
MGF_API void  MGF_set_log_level(int level);
MGF_API void  MGF_get_log_level(int *level);
MGF_API int   MGF_set_cpu_sync_level(int level);
MGF_API int   MGF_set_global_option(int option, int value);
MGF_API int   MGF_get_global_option(int option, int *value);
MGF_API int   MGF_get_comparison_algorithm(void);
MGF_API const char *MGF_class_string(int cls);
MGF_API int   MGF_show_class_string(int cls);
MGF_API int   MGF_get_color_spaces(void);
MGF_API int   MGF_get_feature_score_thresholds(float *out);
MGF_API void  MGF_shutdown(void);

/* ------------------------------------------------------------------ */
/* Object lifetime and images                                         */
/* ------------------------------------------------------------------ */

MGF_API void  MGF_release(void *object);
MGF_API int   MGF_make_image(const MGFImageDesc *desc, MGFImageHandle *out);

/* ------------------------------------------------------------------ */
/* Detector                                                           */
/* ------------------------------------------------------------------ */

MGF_API int MGF_make_detector_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGF_make_detector_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGF_detect(MGFContextHandle ctx, MGFImageHandle image,
                       const MGFRect *roi, MGFDetectResult **out);
MGF_API int MGF_detect_rect(MGFContextHandle ctx, MGFImageHandle image,
                            const MGFRect *roi, MGFDetectResult **out);

MGF_API int MGF_make_detector_rect_context_from_file(const char *path,
                                                     const void *settings,
                                                     MGFContextHandle *out);
MGF_API int MGF_make_detector_rect_context_from_memory(const void *model,
                                                       size_t size,
                                                       MGFContextHandle *out);

/* ------------------------------------------------------------------ */
/* Landmarks / face attributes                                        */
/* ------------------------------------------------------------------ */

MGF_API int MGF_make_landmark_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGF_make_landmark_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGF_predict_landmark(MGFContextHandle ctx, MGFImageHandle image,
                                 MGFFace *faces, int count, MGFResult **out);

MGF_API int MGF_make_landmark_refiner_context_from_file(const char *path,
                                                        const void *settings,
                                                        MGFContextHandle *out);
MGF_API int MGF_make_landmark_refiner_context_from_memory(const void *model,
                                                          size_t size,
                                                          MGFContextHandle *out);
MGF_API int MGF_predict_landmark_refine(MGFContextHandle ctx,
                                        MGFImageHandle image, MGFFace *faces,
                                        int count, MGFResult **out);
MGF_API int MGF_predict_landmark_attribute(MGFContextHandle ctx,
                                           MGFImageHandle image, MGFFace *faces,
                                           int count, MGFResult **out);

MGF_API int MGF_make_face_detail_lmk_context_from_file(const char *path,
                                                       const void *settings,
                                                       MGFContextHandle *out);
MGF_API int MGF_make_face_detail_lmk_context_from_memory(const void *model,
                                                         size_t size,
                                                         MGFContextHandle *out);

MGF_API int MGF_make_pose_context_from_file(const char *path,
                                            const void *settings,
                                            MGFContextHandle *out);
MGF_API int MGF_make_pose_context_from_memory(const void *model, size_t size,
                                              MGFContextHandle *out);
MGF_API int MGF_predict_pose(MGFContextHandle ctx, MGFImageHandle image,
                             MGFFace *faces, int count, MGFResult **out);

MGF_API int MGF_make_eye_status_context_from_file(const char *path,
                                                  const void *settings,
                                                  MGFContextHandle *out);
MGF_API int MGF_make_eye_status_context_from_memory(const void *model,
                                                    size_t size,
                                                    MGFContextHandle *out);
MGF_API int MGF_predict_eye_status(MGFContextHandle ctx, MGFImageHandle image,
                                   MGFFace *faces, int count,
                                   MGFResult **out);

MGF_API int MGF_make_mouth_status_context_from_file(const char *path,
                                                    const void *settings,
                                                    MGFContextHandle *out);
MGF_API int MGF_make_mouth_status_context_from_memory(const void *model,
                                                      size_t size,
                                                      MGFContextHandle *out);
MGF_API int MGF_predict_mouth_status(MGFContextHandle ctx,
                                     MGFImageHandle image, MGFFace *faces,
                                     int count, MGFResult **out);

MGF_API int MGF_make_age_gender_context_from_file(const char *path,
                                                  const void *settings,
                                                  MGFContextHandle *out);
MGF_API int MGF_make_age_gender_context_from_memory(const void *model,
                                                    size_t size,
                                                    MGFContextHandle *out);
MGF_API int MGF_predict_age_gender(MGFContextHandle ctx, MGFImageHandle image,
                                   MGFFace *faces, int count,
                                   MGFResult **out);

MGF_API int MGF_make_minority_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGF_make_minority_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGF_predict_minority(MGFContextHandle ctx, MGFImageHandle image,
                                 MGFFace *faces, int count, MGFResult **out);

MGF_API int MGF_make_blurness_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGF_make_blurness_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGF_predict_blurness(MGFContextHandle ctx, MGFImageHandle image,
                                 MGFFace *faces, int count, MGFResult **out);
MGF_API int MGF_predict_blurness_from_rect(MGFContextHandle ctx,
                                           MGFImageHandle image,
                                           const MGFRect *rect,
                                           MGFResult **out);

MGF_API int MGF_make_quality_context_from_file(const char *path,
                                               const void *settings,
                                               MGFContextHandle *out);
MGF_API int MGF_make_quality_context_from_memory(const void *model,
                                                 size_t size,
                                                 MGFContextHandle *out);
MGF_API int MGF_predict_quality(MGFContextHandle ctx, MGFImageHandle image,
                                MGFFace *faces, int count, MGFResult **out);

MGF_API int MGF_make_scene_context_from_file(const char *path,
                                             const void *settings,
                                             MGFContextHandle *out);
MGF_API int MGF_make_scene_context_from_memory(const void *model, size_t size,
                                               MGFContextHandle *out);
MGF_API int MGF_predict_scene(MGFContextHandle ctx, MGFImageHandle image,
                              MGFResult **out);

MGF_API int MGF_make_gaze_context_from_file(const char *path,
                                            const void *settings,
                                            MGFContextHandle *out);
MGF_API int MGF_make_gaze_context_from_memory(const void *model, size_t size,
                                              MGFContextHandle *out);
MGF_API int MGF_predict_gaze(MGFContextHandle ctx, MGFImageHandle image,
                             MGFFace *faces, int count, MGFResult **out);

MGF_API int MGF_make_driver_status_context_from_file(const char *path,
                                                     const void *settings,
                                                     MGFContextHandle *out);
MGF_API int MGF_make_driver_status_context_from_memory(const void *model,
                                                       size_t size,
                                                       MGFContextHandle *out);
MGF_API int MGF_predict_driver_status(MGFContextHandle ctx,
                                      MGFImageHandle image, MGFFace *faces,
                                      int count, MGFResult **out);

MGF_API int MGF_get_face_detail_number(void);
MGF_API int MGF_get_face_detail_flag(void);
MGF_API int MGF_densify(MGFContextHandle ctx, const void *in, size_t in_size,
                        void **out, size_t *out_size);

/* ------------------------------------------------------------------ */
/* Feature extraction / comparison                                    */
/* ------------------------------------------------------------------ */

MGF_API int MGF_make_feature_context_from_file(const char *path,
                                               const void *settings,
                                               MGFContextHandle *out);
MGF_API int MGF_make_feature_context_from_memory(const void *model,
                                                 size_t size,
                                                 MGFContextHandle *out);
MGF_API int MGF_extract(MGFContextHandle ctx, MGFImageHandle *images,
                        MGFFace *faces, int count, MGFResult **out);
MGF_API int MGF_extract_from_rect(MGFContextHandle ctx, MGFImageHandle image,
                                  const MGFRect *rect, MGFResult **out);
MGF_API int MGF_extract_for_snpe(MGFContextHandle ctx, MGFImageHandle *images,
                                 MGFFace *faces, int count, MGFResult **out);
MGF_API int MGF_extract_for_snpe_support_batch_size(void);
MGF_API int MGF_init_snpe(void);
MGF_API int MGF_compare_features(MGFContextHandle ctx,
                                 const MGFEigenFeature *a,
                                 const MGFEigenFeature *b, float *score);
MGF_API int MGF_compare_features_MxN(MGFContextHandle ctx,
                                     const MGFEigenFeature *a, size_t a_count,
                                     const MGFEigenFeature *b, size_t b_count,
                                     float *scores);

/* ------------------------------------------------------------------ */
/* Tracker                                                            */
/* ------------------------------------------------------------------ */

MGF_API int MGF_make_tracker_context_from_file(const char *path,
                                               const void *settings,
                                               MGFContextHandle *out);
MGF_API int MGF_make_tracker_context_from_memory(const void *model,
                                                 size_t size,
                                                 MGFContextHandle *out);
MGF_API int MGF_track_frame(MGFContextHandle ctx, MGFImageHandle image,
                            MGFDetectResult **out);
MGF_API int MGF_set_tracker_detector_options(MGFContextHandle ctx, int index,
                                             const void *options);
MGF_API int MGF_tracker_wake_up(MGFContextHandle ctx);
MGF_API int MGF_remove_track(MGFContextHandle ctx, int track_id);
MGF_API int MGF_reset_tracker_context(MGFContextHandle ctx);

MGF_API int MGF_make_twp_detector_context_from_file(const char *path,
                                                    const void *settings,
                                                    MGFContextHandle *out);
MGF_API int MGF_make_twp_detector_context_from_memory(const void *model,
                                                      size_t size,
                                                      MGFContextHandle *out);
MGF_API int MGF_twp_detect(MGFContextHandle ctx, MGFImageHandle image,
                           const MGFRect *roi, MGFDetectResult **out);

/* ------------------------------------------------------------------ */
/* Hand (MGH)                                                         */
/* ------------------------------------------------------------------ */

MGF_API int MGH_make_detector_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGH_make_detector_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGH_detect(MGFContextHandle ctx, MGFImageHandle image,
                       const MGFRect *roi, MGFDetectResult **out);
MGF_API int MGH_make_keypoint_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGH_make_keypoint_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGH_predict_keypoint(MGFContextHandle ctx, MGFImageHandle image,
                                 MGFFace *hands, int count, MGFResult **out);

/* ------------------------------------------------------------------ */
/* Human / segmentation (MGM)                                         */
/* ------------------------------------------------------------------ */

MGF_API int MGM_make_gungo_context_from_file(const char *path,
                                             const void *settings,
                                             MGFContextHandle *out);
MGF_API int MGM_make_gungo_context_from_memory(const void *model, size_t size,
                                               MGFContextHandle *out);
MGF_API int MGM_detect(MGFContextHandle ctx, MGFImageHandle image,
                       MGFDetectResult **out);
MGF_API int MGM_make_human_detect_context_from_file(const char *path,
                                                    const void *settings,
                                                    MGFContextHandle *out);
MGF_API int MGM_make_human_detect_context_from_memory(const void *model,
                                                      size_t size,
                                                      MGFContextHandle *out);
MGF_API int MGM_human_detect(MGFContextHandle ctx, MGFImageHandle image,
                             MGFDetectResult **out);
MGF_API int MGM_make_human_segmentation_context_from_file(const char *path,
                                                           const void *settings,
                                                           MGFContextHandle *out);
MGF_API int MGM_make_human_segmentation_context_from_memory(const void *model,
                                                            size_t size,
                                                            MGFContextHandle *out);
MGF_API int MGM_make_human_segmentation_context_v2_from_file(
    const char *path, const void *settings, MGFContextHandle *out);
MGF_API int MGM_make_human_segmentation_context_v2_from_memory(
    const void *model, size_t size, MGFContextHandle *out);
MGF_API int MGM_make_human_fine_segmentation_context_from_file(
    const char *path, const void *settings, MGFContextHandle *out);
MGF_API int MGM_make_human_fine_segmentation_context_from_memory(
    const void *model, size_t size, MGFContextHandle *out);
MGF_API int MGM_segment(MGFContextHandle ctx, MGFImageHandle image,
                        MGFResult **out);
MGF_API int MGM_segment_v2(MGFContextHandle ctx, MGFImageHandle image,
                           MGFResult **out);
MGF_API int MGM_fine_segment(MGFContextHandle ctx, MGFImageHandle image,
                             MGFResult **out);
MGF_API int MGM_make_skeleton_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGM_make_skeleton_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGM_make_skeleton_detect_context_from_file(const char *path,
                                                       const void *settings,
                                                       MGFContextHandle *out);
MGF_API int MGM_make_skeleton_detect_context_from_memory(const void *model,
                                                         size_t size,
                                                         MGFContextHandle *out);
MGF_API int MGM_skeleton_detect(MGFContextHandle ctx, MGFImageHandle image,
                                MGFDetectResult **out);
MGF_API int MGM_skeleton(MGFContextHandle ctx, MGFImageHandle image,
                         MGFResult **out);

/* ------------------------------------------------------------------ */
/* Liveness (MGL)                                                     */
/* ------------------------------------------------------------------ */

MGF_API int MGL_make_depth_context_from_file(const char *path,
                                             const void *settings,
                                             MGFContextHandle *out);
MGF_API int MGL_make_depth_context_from_memory(const void *model, size_t size,
                                               MGFContextHandle *out);
MGF_API int MGL_depth_classify(MGFContextHandle ctx, MGFImageHandle image,
                               MGFFace *faces, int count, MGFResult **out);
MGF_API int MGL_make_flash_context_from_file(const char *path,
                                             const void *settings,
                                             MGFContextHandle *out);
MGF_API int MGL_make_flash_context_from_memory(const void *model, size_t size,
                                               MGFContextHandle *out);
MGF_API int MGL_flash_process_frame(MGFContextHandle ctx, MGFImageHandle image,
                                    void *frame, MGFResult **out);
MGF_API int MGL_flash_infer(MGFContextHandle ctx, MGFImageHandle image,
                            MGFResult **out);
MGF_API int MGL_make_fmp_context_from_file(const char *path,
                                           const void *settings,
                                           MGFContextHandle *out);
MGF_API int MGL_make_fmp_context_from_memory(const void *model, size_t size,
                                             MGFContextHandle *out);
MGF_API int MGL_fmp_classify_pre(MGFContextHandle ctx, MGFImageHandle image,
                                 MGFResult **out);
MGF_API int MGL_fmp_classify(MGFContextHandle ctx, MGFImageHandle image,
                             MGFResult **out);
MGF_API int MGL_fmp_classify_result(MGFContextHandle ctx, MGFResult **out);
MGF_API int MGL_fmp_get_result_flags(MGFContextHandle ctx, int *flags);
MGF_API int MGL_make_idmix_context_from_file(const char *path,
                                             const void *settings,
                                             MGFContextHandle *out);
MGF_API int MGL_make_idmix_context_from_memory(const void *model, size_t size,
                                               MGFContextHandle *out);
MGF_API int MGL_idmix_classify(MGFContextHandle ctx, MGFImageHandle image,
                               MGFResult **out);
MGF_API int MGL_idmix_get_result_flags(MGFContextHandle ctx, int *flags);
MGF_API int MGL_make_ir_context_from_file(const char *path,
                                          const void *settings,
                                          MGFContextHandle *out);
MGF_API int MGL_make_ir_context_from_memory(const void *model, size_t size,
                                            MGFContextHandle *out);
MGF_API int MGL_ir_classify(MGFContextHandle ctx, MGFImageHandle image,
                            MGFResult **out);
MGF_API int MGL_ir_get_result_flags(MGFContextHandle ctx, int *flags);
MGF_API int MGL_make_lip2text_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGL_make_lip2text_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGL_lip2text_begin(MGFContextHandle ctx);
MGF_API int MGL_lip2text_process(MGFContextHandle ctx, MGFImageHandle image,
                                 MGFResult **out);
MGF_API int MGL_lip2text_end(MGFContextHandle ctx, MGFResult **out);
MGF_API int MGL_make_monochrome_context(MGFContextHandle *out);
MGF_API int MGL_monochrome_classify(MGFContextHandle ctx, MGFImageHandle image,
                                    MGFResult **out);
MGF_API int MGL_make_rgb_ir_context_from_file(const char *path,
                                              const void *settings,
                                              MGFContextHandle *out);
MGF_API int MGL_make_rgb_ir_context_from_memory(const void *model, size_t size,
                                                MGFContextHandle *out);
MGF_API int MGL_rgb_ir_classify(MGFContextHandle ctx, MGFImageHandle image,
                                MGFResult **out);
MGF_API int MGL_rgb_ir_get_result_flags(MGFContextHandle ctx, int *flags);
MGF_API int MGL_make_two_view_context_from_file(const char *path,
                                                const void *settings,
                                                MGFContextHandle *out);
MGF_API int MGL_make_two_view_context_from_memory(const void *model,
                                                  size_t size,
                                                  MGFContextHandle *out);
MGF_API int MGL_two_view_predict(MGFContextHandle ctx, MGFImageHandle image,
                                 MGFResult **out);
MGF_API int MGL_make_twopd_context_from_file(const char *path,
                                             const void *settings,
                                             MGFContextHandle *out);
MGF_API int MGL_make_twopd_context_from_memory(const void *model, size_t size,
                                               MGFContextHandle *out);
MGF_API int MGL_twopd_classify(MGFContextHandle ctx, MGFImageHandle image,
                               MGFResult **out);
MGF_API int MGL_twopd_set_options(MGFContextHandle ctx, const void *options);

/* ------------------------------------------------------------------ */
/* Misc                                                               */
/* ------------------------------------------------------------------ */

MGF_API int MGF_denoise_input_size(void);
MGF_API int MGF_hdr_input_size(void);
MGF_API int MGF_make_denoise_context_from_file(const char *path,
                                               const void *settings,
                                               MGFContextHandle *out);
MGF_API int MGF_make_denoise_context_from_memory(const void *model,
                                                 size_t size,
                                                 MGFContextHandle *out);
MGF_API int MGF_predict_denoise(MGFContextHandle ctx, MGFImageHandle image,
                                MGFResult **out);
MGF_API int MGF_denoise_model_warmup(MGFContextHandle ctx);
MGF_API int MGF_make_hdr_context_from_file(const char *path,
                                           const void *settings,
                                           MGFContextHandle *out);
MGF_API int MGF_make_hdr_context_from_memory(const void *model, size_t size,
                                             MGFContextHandle *out);
MGF_API int MGF_predict_hdr(MGFContextHandle ctx, MGFImageHandle image,
                            MGFResult **out);
MGF_API int MGF_hdr_model_warmup(MGFContextHandle ctx);
MGF_API int MGF_make_nnp_context_from_file(const char *path,
                                           const void *settings,
                                           MGFContextHandle *out);
MGF_API int MGF_make_nnp_context_from_memory(const void *model, size_t size,
                                             MGFContextHandle *out);
MGF_API int MGF_predict_nnp(MGFContextHandle ctx, MGFImageHandle image,
                            MGFResult **out);
MGF_API int MGF_describe(MGFContextHandle ctx, const void *input,
                         MGFResult **out);
MGF_API int MGF_dispatch_func_to_comp_node(int device, int function, void *arg);

MGF_API int MGF_set_opencl_cache(void *cache);
MGF_API int MGF_set_opencl_algo_policy(int policy);
MGF_API int MGF_set_opencl_search_algo(int mode);
MGF_API int MGF_clear_opencl_global_data(void);

MGF_API int MGF_megface_Megface_Internal_Dev_Only_Jenkins_Job_2262_20190508_152931(void);
MGF_API int mgb_get_extern_c_opr_api_versioned(void);

#ifdef __cplusplus
}
#endif

#endif /* MEGFACE_OSS_MGF_H */
