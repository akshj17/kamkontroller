/* Minimal streaming Matroska (MKV) muxer for a single video track. Plain C99. */
#ifndef KAM_MKV_WRITER_H
#define KAM_MKV_WRITER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mkv_writer mkv_writer;

typedef enum {
    MKV_CODEC_MJPEG = 0, /* CodecID "V_MJPEG", each frame is one JPEG */
    MKV_CODEC_H264 = 1   /* CodecID "V_MPEG4/ISO/AVC", frames are AVCC (4-byte length-prefixed NALs),
                            codec_private must be an AVCDecoderConfigurationRecord */
} mkv_codec;

/* Opens path for writing. fps is the nominal frame rate (used for DefaultDuration).
 * Returns NULL on failure and writes a message into err (if non-NULL). */
mkv_writer *mkv_open(const char *path, mkv_codec codec, int width, int height, double fps,
                     const uint8_t *codec_private, size_t codec_private_len,
                     char *err, size_t err_len);

/* Appends one frame. pts_us is the presentation time in microseconds relative to the
 * start of the recording (monotonic non-decreasing). Returns 0 on success, -1 on I/O error. */
int mkv_write_frame(mkv_writer *w, const uint8_t *data, size_t len, int64_t pts_us, int keyframe);

/* Pushes buffered data to the kernel so a crash loses at most what came after this call.
 * Returns 0 on success, -1 on I/O error. */
int mkv_flush(mkv_writer *w);

/* Finalises (duration, cues, sizes), closes the file and frees w. Returns 0 on success. */
int mkv_close(mkv_writer *w);

#ifdef __cplusplus
}
#endif

#endif
