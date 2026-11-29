#include "pixconv.h"

#include <string.h>

/* Fixed-point BT.601 limited-range coefficients, scaled by 2^16. */
#define KY 76309   /* 1.164 */
#define KRV 104597 /* 1.596 */
#define KGU 25674  /* 0.391 */
#define KGV 53278  /* 0.813 */
#define KBU 132201 /* 2.018 */

static inline uint8_t clamp8(int v)
{
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

/* Branch-free saturation: index = value + CLIP_OFFSET, covering every reachable intermediate
 * (luma -16..239 scaled plus the largest chroma contribution, roughly -300..+560). */
#define CLIP_OFFSET 384
static uint8_t clip_table[1024];

/* Built once at load time, before any capture thread exists. */
__attribute__((constructor)) static void init_clip(void)
{
    for (int i = 0; i < 1024; ++i)
        clip_table[i] = clamp8(i - CLIP_OFFSET);
}

static inline uint32_t pack(int c, int r_add, int g_add, int b_add)
{
    const int r = (c + r_add) >> 16;
    const int g = (c - g_add) >> 16;
    const int b = (c + b_add) >> 16;
    return 0xFF000000u | ((uint32_t)clip_table[r + CLIP_OFFSET] << 16)
        | ((uint32_t)clip_table[g + CLIP_OFFSET] << 8) | clip_table[b + CLIP_OFFSET];
}

/* Converts a pair of luma samples that share one chroma pair. */
static inline void yuv2_to_rgb32(int y0, int y1, int u, int v, uint32_t *out)
{
    const int d = u - 128;
    const int e = v - 128;
    const int r_add = KRV * e + 32768;
    const int g_add = KGU * d + KGV * e - 32768;
    const int b_add = KBU * d + 32768;
    out[0] = pack(KY * (y0 - 16), r_add, g_add, b_add);
    out[1] = pack(KY * (y1 - 16), r_add, g_add, b_add);
}

void kam_yuyv_to_rgb32(const uint8_t *src, int src_stride, uint8_t *dst, int dst_stride,
                       int width, int height, int uyvy)
{
    const int yo = uyvy ? 1 : 0;
    const int uo = uyvy ? 0 : 1;
    const int vo = uyvy ? 2 : 3;
    for (int row = 0; row < height; ++row) {
        const uint8_t *s = src + (long)row * src_stride;
        uint32_t *d = (uint32_t *)(dst + (long)row * dst_stride);
        int x = 0;
        for (; x + 1 < width; x += 2, s += 4)
            yuv2_to_rgb32(s[yo], s[yo + 2], s[uo], s[vo], d + x);
        if (x < width) { /* odd width: last pixel */
            uint32_t tmp[2];
            yuv2_to_rgb32(s[yo], s[yo], s[uo], s[vo], tmp);
            d[x] = tmp[0];
        }
    }
}

void kam_yuyv_to_i420(const uint8_t *src, int src_stride, uint8_t *y, int y_stride,
                      uint8_t *u, int u_stride, uint8_t *v, int v_stride,
                      int width, int height, int uyvy)
{
    const int yo = uyvy ? 1 : 0;
    const int uo = uyvy ? 0 : 1;
    const int vo = uyvy ? 2 : 3;
    for (int row = 0; row < height; row += 2) {
        const uint8_t *s0 = src + (long)row * src_stride;
        const uint8_t *s1 = s0 + src_stride;
        uint8_t *y0 = y + (long)row * y_stride;
        uint8_t *y1 = y0 + y_stride;
        uint8_t *pu = u + (long)(row / 2) * u_stride;
        uint8_t *pv = v + (long)(row / 2) * v_stride;
        for (int x = 0; x < width; x += 2, s0 += 4, s1 += 4) {
            y0[x] = s0[yo];
            y0[x + 1] = s0[yo + 2];
            y1[x] = s1[yo];
            y1[x + 1] = s1[yo + 2];
            pu[x / 2] = (uint8_t)((s0[uo] + s1[uo] + 1) >> 1);
            pv[x / 2] = (uint8_t)((s0[vo] + s1[vo] + 1) >> 1);
        }
    }
}

void kam_nv12_to_rgb32(const uint8_t *y, int y_stride, const uint8_t *uv, int uv_stride,
                       uint8_t *dst, int dst_stride, int width, int height, int nv21)
{
    const int uo = nv21 ? 1 : 0;
    const int vo = nv21 ? 0 : 1;
    for (int row = 0; row < height; ++row) {
        const uint8_t *py = y + (long)row * y_stride;
        const uint8_t *puv = uv + (long)(row / 2) * uv_stride;
        uint32_t *d = (uint32_t *)(dst + (long)row * dst_stride);
        for (int x = 0; x + 1 < width; x += 2)
            yuv2_to_rgb32(py[x], py[x + 1], puv[x + uo], puv[x + vo], d + x);
    }
}

void kam_nv12_to_i420(const uint8_t *y, int y_stride, const uint8_t *uv, int uv_stride,
                      uint8_t *oy, int oy_stride, uint8_t *ou, int ou_stride,
                      uint8_t *ov, int ov_stride, int width, int height, int nv21)
{
    const int uo = nv21 ? 1 : 0;
    const int vo = nv21 ? 0 : 1;
    for (int row = 0; row < height; ++row)
        memcpy(oy + (long)row * oy_stride, y + (long)row * y_stride, (size_t)width);
    for (int row = 0; row < height / 2; ++row) {
        const uint8_t *s = uv + (long)row * uv_stride;
        uint8_t *pu = ou + (long)row * ou_stride;
        uint8_t *pv = ov + (long)row * ov_stride;
        for (int x = 0; x < width / 2; ++x) {
            pu[x] = s[2 * x + uo];
            pv[x] = s[2 * x + vo];
        }
    }
}

void kam_i420_to_rgb32(const uint8_t *y, int y_stride, const uint8_t *u, int u_stride,
                       const uint8_t *v, int v_stride, uint8_t *dst, int dst_stride,
                       int width, int height)
{
    for (int row = 0; row < height; ++row) {
        const uint8_t *py = y + (long)row * y_stride;
        const uint8_t *pu = u + (long)(row / 2) * u_stride;
        const uint8_t *pv = v + (long)(row / 2) * v_stride;
        uint32_t *d = (uint32_t *)(dst + (long)row * dst_stride);
        for (int x = 0; x + 1 < width; x += 2)
            yuv2_to_rgb32(py[x], py[x + 1], pu[x / 2], pv[x / 2], d + x);
    }
}

void kam_rgb24_to_rgb32(const uint8_t *src, int src_stride, uint8_t *dst, int dst_stride,
                        int width, int height, int bgr)
{
    const int ro = bgr ? 2 : 0;
    const int bo = bgr ? 0 : 2;
    for (int row = 0; row < height; ++row) {
        const uint8_t *s = src + (long)row * src_stride;
        uint32_t *d = (uint32_t *)(dst + (long)row * dst_stride);
        for (int x = 0; x < width; ++x, s += 3)
            d[x] = 0xFF000000u | ((uint32_t)s[ro] << 16) | ((uint32_t)s[1] << 8) | s[bo];
    }
}

void kam_grey_to_rgb32(const uint8_t *src, int src_stride, uint8_t *dst, int dst_stride,
                       int width, int height)
{
    for (int row = 0; row < height; ++row) {
        const uint8_t *s = src + (long)row * src_stride;
        uint32_t *d = (uint32_t *)(dst + (long)row * dst_stride);
        for (int x = 0; x < width; ++x)
            d[x] = 0xFF000000u | ((uint32_t)s[x] * 0x010101u);
    }
}

/* Integer BT.601 limited-range forward transform. */
static inline int rgb_y(int r, int g, int b) { return ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16; }
static inline int rgb_u(int r, int g, int b) { return ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128; }
static inline int rgb_v(int r, int g, int b) { return ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128; }

void kam_rgb32_to_i420(const uint8_t *src, int src_stride, uint8_t *y, int y_stride,
                       uint8_t *u, int u_stride, uint8_t *v, int v_stride,
                       int width, int height)
{
    for (int row = 0; row < height; row += 2) {
        const uint32_t *s0 = (const uint32_t *)(src + (long)row * src_stride);
        const uint32_t *s1 = (const uint32_t *)(src + (long)(row + 1) * src_stride);
        uint8_t *y0 = y + (long)row * y_stride;
        uint8_t *y1 = y0 + y_stride;
        uint8_t *pu = u + (long)(row / 2) * u_stride;
        uint8_t *pv = v + (long)(row / 2) * v_stride;
        for (int x = 0; x < width; x += 2) {
            const uint32_t p[4] = {s0[x], s0[x + 1], s1[x], s1[x + 1]};
            int rs = 0, gs = 0, bs = 0;
            for (int i = 0; i < 4; ++i) {
                const int r = (int)((p[i] >> 16) & 0xFF);
                const int g = (int)((p[i] >> 8) & 0xFF);
                const int b = (int)(p[i] & 0xFF);
                rs += r;
                gs += g;
                bs += b;
                const uint8_t luma = clamp8(rgb_y(r, g, b));
                if (i == 0) y0[x] = luma;
                else if (i == 1) y0[x + 1] = luma;
                else if (i == 2) y1[x] = luma;
                else y1[x + 1] = luma;
            }
            rs = (rs + 2) >> 2;
            gs = (gs + 2) >> 2;
            bs = (bs + 2) >> 2;
            pu[x / 2] = clamp8(rgb_u(rs, gs, bs));
            pv[x / 2] = clamp8(rgb_v(rs, gs, bs));
        }
    }
}
