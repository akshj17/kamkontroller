/* Pixel format conversion kernels (BT.601 limited range). Plain C99, no allocations.
 *
 * RGB32 means 32-bit 0xFFRRGGBB words in native byte order (QImage::Format_RGB32), i.e. B,G,R,X
 * bytes in memory on little-endian machines.
 * I420 output planes: Y is width x height, U and V are (width/2) x (height/2). width and height
 * must be even for the I420 functions. */
#ifndef KAM_PIXCONV_H
#define KAM_PIXCONV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Packed 4:2:2. uyvy=0 for YUYV, uyvy=1 for UYVY. */
void kam_yuyv_to_rgb32(const uint8_t *src, int src_stride, uint8_t *dst, int dst_stride,
                       int width, int height, int uyvy);
void kam_yuyv_to_i420(const uint8_t *src, int src_stride, uint8_t *y, int y_stride,
                      uint8_t *u, int u_stride, uint8_t *v, int v_stride,
                      int width, int height, int uyvy);

/* Semi-planar 4:2:0 (NV12: UV order, nv21=1 for VU order). */
void kam_nv12_to_rgb32(const uint8_t *y, int y_stride, const uint8_t *uv, int uv_stride,
                       uint8_t *dst, int dst_stride, int width, int height, int nv21);
void kam_nv12_to_i420(const uint8_t *y, int y_stride, const uint8_t *uv, int uv_stride,
                      uint8_t *oy, int oy_stride, uint8_t *ou, int ou_stride,
                      uint8_t *ov, int ov_stride, int width, int height, int nv21);

/* Planar 4:2:0. */
void kam_i420_to_rgb32(const uint8_t *y, int y_stride, const uint8_t *u, int u_stride,
                       const uint8_t *v, int v_stride, uint8_t *dst, int dst_stride,
                       int width, int height);

/* Packed 24-bit RGB (bgr=0) or BGR (bgr=1), and 8-bit greyscale. */
void kam_rgb24_to_rgb32(const uint8_t *src, int src_stride, uint8_t *dst, int dst_stride,
                        int width, int height, int bgr);
void kam_grey_to_rgb32(const uint8_t *src, int src_stride, uint8_t *dst, int dst_stride,
                       int width, int height);

/* RGB32 to I420 (2x2 chroma averaging). */
void kam_rgb32_to_i420(const uint8_t *src, int src_stride, uint8_t *y, int y_stride,
                       uint8_t *u, int u_stride, uint8_t *v, int v_stride,
                       int width, int height);

#ifdef __cplusplus
}
#endif

#endif
