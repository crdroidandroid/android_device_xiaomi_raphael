/*
 * Legacy Facepp 0.5.2 ABI.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The shipped libMegviiFacepp-0.5.2.so exports a single 208-byte object
 * named "mg_facepp" (26 pointers, offsets 0x00..0xc8) and three C++
 * functions.  This header reproduces that ABI.
 */
#ifndef MEGFACE_OSS_FPP_LEGACY_H
#define MEGFACE_OSS_FPP_LEGACY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MGF_FPP_API __attribute__((visibility("default")))

typedef struct MG_POINT {
    float x;
    float y;
} MG_POINT;

/* Layout recovered from the camera HAL call site: confidence at +0,
 * angle/padding at +4, then left/top/right/bottom at +8/+12/+16/+20. */
typedef struct MG_DETECT_RECT {
    float confidence;
    float angle;
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} MG_DETECT_RECT;

/* 56-byte image description accepted by table entry 0x38/0x40.
 *
 * The layout is inferred from the camera HAL producer at
 * camera.qcom.so 0x4f80bc..0x4f80cc:
 *   +0  width, +4 rotation, +8 height, +12 format,
 *   +24 Y plane, +32 UV plane, +40 stride, +52 fd.
 * Fields +16/+20 and +44 are producer metadata and are preserved. */
typedef struct MG_FPP_IMAGE_INFO {
    int32_t width;      /* +0  */
    int32_t rotation;   /* +4, must be a multiple of 90 */
    int32_t height;     /* +8  */
    int32_t format;     /* +12, MG_FPP_FORMAT_* */
    int32_t reserved0;  /* +16 */
    int32_t reserved1;  /* +20 */
    void *plane_y;      /* +24 */
    void *plane_uv;     /* +32 */
    int32_t stride;     /* +40 */
    int32_t fd;         /* +44 (producer metadata) */
    int64_t timestamp;  /* +48 */
} MG_FPP_IMAGE_INFO;

enum {
    MG_FPP_FORMAT_BGR  = 0,
    MG_FPP_FORMAT_RGB  = 1,
    MG_FPP_FORMAT_NV21 = 2,
    MG_FPP_FORMAT_NV12 = 3,
    MG_FPP_FORMAT_I420 = 4,
    MG_FPP_FORMAT_YV12 = 5,
    MG_FPP_FORMAT_GRAY = 6
};

typedef struct _MG_FPP_API _MG_FPP_API;

/* The 26 entries of mg_facepp, documented by offset. */
typedef struct mg_facepp_table {
    int (*init)(const void *model, size_t size, _MG_FPP_API **out);              /* 0x00 */
    int (*init_ex)(const void *model, size_t size, int arg2, int arg3,
                   _MG_FPP_API **out);                                          /* 0x08 */
    int (*destroy)(_MG_FPP_API *api);                                           /* 0x10 */
    const char *(*build_number)(void);                                          /* 0x18 */
    const char *(*version)(void);                                               /* 0x20 */
    const char *(*unused_string)(void);                                         /* 0x28 */
    int (*unsupported)(void);                                                   /* 0x30 */
    int (*get_image_info)(_MG_FPP_API *api, MG_FPP_IMAGE_INFO *out);            /* 0x38 */
    int (*set_image_info)(_MG_FPP_API *api, const MG_FPP_IMAGE_INFO *in);       /* 0x40 */
    int (*detect)(_MG_FPP_API *api, void *image, int32_t *out_count);           /* 0x48 */
    int (*detect_rect)(_MG_FPP_API *api, void *image, const MG_DETECT_RECT *roi,
                       int32_t *out_count);                                     /* 0x50 */
    void *reserved_58;                                                          /* 0x58 */
    int (*get_rect)(_MG_FPP_API *api, int index, int orientation,
                    MG_DETECT_RECT *out);                                       /* 0x60 */
    int (*face_count)(_MG_FPP_API *api, int32_t *out_count);                    /* 0x68 */
    int (*make_image)(int width, int height, void **out);                       /* 0x70 */
    int (*set_image_data)(void *image, const void *data, int format);            /* 0x78 */
    int (*destroy_object)(void *object);                                        /* 0x80 */
    int (*get_face_rect)(_MG_FPP_API *api, int index, MG_DETECT_RECT *out);     /* 0x88 */
    int (*get_feature)(_MG_FPP_API *api, void *out, size_t len);                /* 0x90 */
    int (*compare)(_MG_FPP_API *api, const void *a, const void *b, int len,
                   double *score);                                              /* 0x98 */
    int (*reset)(_MG_FPP_API *api);                                             /* 0xa0 */
    int (*shutdown)(void);                                                      /* 0xa8 */
    int (*auth)(void *model, int size, void *out);                              /* 0xb0 */
    int (*get_face_landmark)(_MG_FPP_API *api, int index, int orientation,
                             int type, MG_POINT *out);                          /* 0xb8 */
    void *reserved_c0;                                                          /* 0xc0 */
    int (*tracker_wake_up)(_MG_FPP_API *api);                                   /* 0xc8 */
} mg_facepp_table;

MGF_FPP_API extern mg_facepp_table mg_facepp;

#ifdef __cplusplus
} /* extern "C" */

/* C++ entry points (mangled names must match the vendor library). */
namespace megvii_cloud {
namespace facepp {
MGF_FPP_API int FPP_GetRect(_MG_FPP_API *api, int index, int orientation,
                            MG_DETECT_RECT *out);
MGF_FPP_API int FPP_GetLandmark(_MG_FPP_API *api, int index,
                                int orientation, int type, MG_POINT *out);
MGF_FPP_API int FPP_GetFaceLandmark(_MG_FPP_API *api, int index,
                                    int orientation, int type, MG_POINT *out);
} // namespace facepp
} // namespace megvii_cloud
#endif

#endif /* MEGFACE_OSS_FPP_LEGACY_H */
