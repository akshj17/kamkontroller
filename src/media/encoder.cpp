#include "encoder.h"

#include "core/platform_fourcc.h"
#include "media/pixconv.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <turbojpeg.h>

#ifdef KAM_HAVE_X264
extern "C" {
#include <x264.h>
}
#endif

namespace kam {

const char *codecName(Codec codec)
{
    return codec == Codec::H264 ? "H.264" : "MJPEG";
}

bool h264Available()
{
#ifdef KAM_HAVE_X264
    return true;
#else
    return false;
#endif
}

bool frameToI420(const Frame &f, int w, int h, uint8_t *y, uint8_t *u, uint8_t *v)
{
    if (w <= 0 || h <= 0 || (w & 1) || (h & 1))
        return false;
    const bool haveRaw = !f.raw.empty() && w <= f.width && h <= f.height;
    const uint8_t *raw = f.raw.data();
    const size_t need = size_t(f.stride) * size_t(f.height);
    const size_t chromaRows = size_t(f.height + 1) / 2;
    switch (haveRaw ? f.fourcc : 0) {
    case V4L2_PIX_FMT_YUYV:
    case V4L2_PIX_FMT_UYVY:
        if (f.raw.size() < need)
            break;
        kam_yuyv_to_i420(raw, f.stride, y, w, u, w / 2, v, w / 2, w, h, f.fourcc == V4L2_PIX_FMT_UYVY);
        return true;
    case V4L2_PIX_FMT_NV12:
    case V4L2_PIX_FMT_NV21:
        if (f.raw.size() < need + size_t(f.stride) * chromaRows)
            break;
        kam_nv12_to_i420(raw, f.stride, raw + need, f.stride, y, w, u, w / 2, v, w / 2, w, h,
                         f.fourcc == V4L2_PIX_FMT_NV21);
        return true;
    case V4L2_PIX_FMT_YUV420: {
        const int cs = f.stride / 2;
        if (f.raw.size() < need + 2 * size_t(cs) * chromaRows)
            break;
        const uint8_t *su = raw + need;
        const uint8_t *sv = su + size_t(cs) * chromaRows;
        for (int r = 0; r < h; ++r)
            std::memcpy(y + size_t(r) * w, raw + size_t(r) * f.stride, size_t(w));
        for (int r = 0; r < h / 2; ++r) {
            std::memcpy(u + size_t(r) * (w / 2), su + size_t(r) * cs, size_t(w / 2));
            std::memcpy(v + size_t(r) * (w / 2), sv + size_t(r) * cs, size_t(w / 2));
        }
        return true;
    }
    default:
        break;
    }
    // Compressed or other formats: go through the decoded preview image.
    if (f.rgb.isNull() || f.rgb.width() < w || f.rgb.height() < h)
        return false;
    kam_rgb32_to_i420(f.rgb.constBits(), int(f.rgb.bytesPerLine()), y, w, u, w / 2, v, w / 2, w, h);
    return true;
}

bool encodeJpeg(const QImage &rgb, int quality, std::vector<uint8_t> *out, std::string *error)
{
    if (rgb.isNull() || rgb.format() != QImage::Format_RGB32) {
        if (error)
            *error = "no image to encode";
        return false;
    }
    tjhandle tj = tj3Init(TJINIT_COMPRESS);
    if (!tj) {
        if (error)
            *error = "tj3Init failed";
        return false;
    }
    tj3Set(tj, TJPARAM_QUALITY, std::clamp(quality, 1, 100));
    tj3Set(tj, TJPARAM_SUBSAMP, quality >= 95 ? TJSAMP_444 : TJSAMP_420);
    tj3Set(tj, TJPARAM_FASTDCT, 0);
    unsigned char *buf = nullptr;
    size_t size = 0;
    const int r = tj3Compress8(tj, rgb.constBits(), rgb.width(), int(rgb.bytesPerLine()), rgb.height(),
                               TJPF_BGRX, &buf, &size);
    if (r != 0) {
        if (error)
            *error = tj3GetErrorStr(tj);
        tj3Free(buf);
        tj3Destroy(tj);
        return false;
    }
    out->assign(buf, buf + size);
    tj3Free(buf);
    tj3Destroy(tj);
    return true;
}

namespace {

class MjpegEncoder final : public VideoEncoder
{
public:
    ~MjpegEncoder() override
    {
        if (m_tj)
            tj3Destroy(m_tj);
    }

    bool open(int width, int height, double, int quality, std::string *error) override
    {
        m_width = width;
        m_height = height;
        m_tj = tj3Init(TJINIT_COMPRESS);
        if (!m_tj) {
            if (error)
                *error = "tj3Init failed";
            return false;
        }
        tj3Set(m_tj, TJPARAM_QUALITY, std::clamp(quality, 1, 100));
        tj3Set(m_tj, TJPARAM_SUBSAMP, TJSAMP_420);
        tj3Set(m_tj, TJPARAM_FASTDCT, 1);
        return true;
    }

    mkv_codec container() const override { return MKV_CODEC_MJPEG; }

    bool encode(const Frame &f, int64_t ptsUs, std::vector<EncodedPacket> *out, std::string *error) override
    {
        EncodedPacket pkt;
        pkt.ptsUs = ptsUs;
        pkt.keyframe = true;
        // Camera already delivers JPEG: store it untouched (zero-cost, lossless passthrough).
        if ((f.fourcc == V4L2_PIX_FMT_MJPEG || f.fourcc == V4L2_PIX_FMT_JPEG) && !f.raw.empty()) {
            // rgb was decoded from exactly this JPEG, so it tells us the JPEG's real size.
            if (f.rgb.width() != m_width || f.rgb.height() != m_height) {
                if (error)
                    *error = "JPEG frame size does not match the recording";
                return false;
            }
            pkt.data = f.raw;
            out->push_back(std::move(pkt));
            return true;
        }
        if (f.rgb.isNull() || f.rgb.width() < m_width || f.rgb.height() < m_height) {
            if (error)
                *error = "frame has no image data of the recording size";
            return false;
        }
        unsigned char *buf = nullptr;
        size_t size = 0;
        if (tj3Compress8(m_tj, f.rgb.constBits(), m_width, int(f.rgb.bytesPerLine()), m_height, TJPF_BGRX,
                         &buf, &size) != 0) {
            if (error)
                *error = tj3GetErrorStr(m_tj);
            tj3Free(buf);
            return false;
        }
        pkt.data.assign(buf, buf + size);
        tj3Free(buf);
        out->push_back(std::move(pkt));
        return true;
    }

    bool flush(std::vector<EncodedPacket> *, std::string *) override { return true; }

private:
    tjhandle m_tj = nullptr;
    int m_width = 0;
    int m_height = 0;
};

#ifdef KAM_HAVE_X264
class X264Encoder final : public VideoEncoder
{
public:
    ~X264Encoder() override
    {
        if (m_encoder)
            x264_encoder_close(m_encoder);
        if (m_picAllocated)
            x264_picture_clean(&m_pic);
    }

    bool open(int width, int height, double fps, int quality, std::string *error) override
    {
        m_width = width & ~1;
        m_height = height & ~1;
        x264_param_t param;
        if (x264_param_default_preset(&param, "veryfast", m_lowLatency ? "zerolatency" : nullptr) < 0) {
            if (error)
                *error = "x264: invalid preset";
            return false;
        }
        param.i_csp = X264_CSP_I420;
        param.i_width = m_width;
        param.i_height = m_height;
        param.i_threads = X264_THREADS_AUTO;
        param.b_vfr_input = 1;
        param.i_timebase_num = 1;
        param.i_timebase_den = 1000000; // microseconds
        const double safeFps = fps > 0.5 ? fps : 30.0;
        param.i_fps_num = uint32_t(std::lround(safeFps * 1000));
        param.i_fps_den = 1000;
        param.i_keyint_max = std::max(1, int(std::lround(safeFps * 2)));
        param.i_bframe = 0; // keeps dts == pts and latency low
        param.rc.i_rc_method = X264_RC_CRF;
        param.rc.f_rf_constant = float(std::clamp(quality, 0, 51));
        param.b_annexb = 0;        // AVCC length-prefixed NALs for Matroska
        param.b_repeat_headers = 0; // SPS/PPS go in CodecPrivate
        param.i_log_level = X264_LOG_WARNING;
        param.vui.b_fullrange = 0;
        param.vui.i_colorprim = 6; // SMPTE 170M / BT.601
        param.vui.i_transfer = 6;
        param.vui.i_colmatrix = 6;
        if (x264_param_apply_profile(&param, "high") < 0) {
            if (error)
                *error = "x264: could not apply profile";
            return false;
        }
        m_encoder = x264_encoder_open(&param);
        if (!m_encoder) {
            if (error)
                *error = "x264_encoder_open failed";
            return false;
        }
        if (x264_picture_alloc(&m_pic, X264_CSP_I420, m_width, m_height) < 0) {
            if (error)
                *error = "x264_picture_alloc failed";
            return false;
        }
        m_picAllocated = true;
        return buildAvcC(error);
    }

    std::vector<uint8_t> codecPrivate() const override { return m_avcC; }
    mkv_codec container() const override { return MKV_CODEC_H264; }

    bool encode(const Frame &f, int64_t ptsUs, std::vector<EncodedPacket> *out, std::string *error) override
    {
        if (!frameToI420(f, m_width, m_height, m_pic.img.plane[0], m_pic.img.plane[1], m_pic.img.plane[2])) {
            if (error)
                *error = "could not convert frame to I420";
            return false;
        }
        // x264 requires strictly increasing pts.
        if (m_lastPts >= 0 && ptsUs <= m_lastPts)
            ptsUs = m_lastPts + 1;
        m_lastPts = ptsUs;
        m_pic.i_pts = ptsUs;
        m_pic.i_type = X264_TYPE_AUTO;
        return collect(&m_pic, out, error);
    }

    bool flush(std::vector<EncodedPacket> *out, std::string *error) override
    {
        while (x264_encoder_delayed_frames(m_encoder) > 0) {
            if (!collect(nullptr, out, error))
                return false;
        }
        return true;
    }

private:
    bool collect(x264_picture_t *in, std::vector<EncodedPacket> *out, std::string *error)
    {
        x264_nal_t *nals = nullptr;
        int count = 0;
        x264_picture_t picOut;
        const int bytes = x264_encoder_encode(m_encoder, &nals, &count, in, &picOut);
        if (bytes < 0) {
            if (error)
                *error = "x264_encoder_encode failed";
            return false;
        }
        if (bytes == 0)
            return true;
        EncodedPacket pkt;
        // NAL payloads are contiguous in memory.
        pkt.data.assign(nals[0].p_payload, nals[0].p_payload + bytes);
        pkt.ptsUs = picOut.i_pts;
        pkt.keyframe = picOut.b_keyframe;
        out->push_back(std::move(pkt));
        return true;
    }

    bool buildAvcC(std::string *error)
    {
        x264_nal_t *nals = nullptr;
        int count = 0;
        if (x264_encoder_headers(m_encoder, &nals, &count) < 0) {
            if (error)
                *error = "x264_encoder_headers failed";
            return false;
        }
        std::vector<uint8_t> sps, pps;
        for (int i = 0; i < count; ++i) {
            // With b_annexb=0 each payload starts with a 4-byte big-endian length.
            const uint8_t *p = nals[i].p_payload + 4;
            const int len = nals[i].i_payload - 4;
            if (nals[i].i_type == NAL_SPS)
                sps.assign(p, p + len);
            else if (nals[i].i_type == NAL_PPS)
                pps.assign(p, p + len);
        }
        if (sps.size() < 4 || pps.empty()) {
            if (error)
                *error = "x264 did not produce SPS/PPS";
            return false;
        }
        m_avcC = {1, sps[1], sps[2], sps[3], 0xFF /* 4-byte NAL lengths */, 0xE1 /* 1 SPS */,
                  uint8_t(sps.size() >> 8), uint8_t(sps.size())};
        m_avcC.insert(m_avcC.end(), sps.begin(), sps.end());
        m_avcC.push_back(1);
        m_avcC.push_back(uint8_t(pps.size() >> 8));
        m_avcC.push_back(uint8_t(pps.size()));
        m_avcC.insert(m_avcC.end(), pps.begin(), pps.end());
        const uint8_t profile = sps[1];
        if (profile == 100 || profile == 110 || profile == 122 || profile == 144) {
            m_avcC.push_back(0xFC | 1); // reserved | chroma_format_idc = 1 (4:2:0)
            m_avcC.push_back(0xF8 | 0); // reserved | bit_depth_luma_minus8
            m_avcC.push_back(0xF8 | 0); // reserved | bit_depth_chroma_minus8
            m_avcC.push_back(0);        // numOfSequenceParameterSetExt
        }
        return true;
    }

    x264_t *m_encoder = nullptr;
    x264_picture_t m_pic {};
    bool m_picAllocated = false;
    int m_width = 0;
    int m_height = 0;
    int64_t m_lastPts = -1;
    std::vector<uint8_t> m_avcC;
};
#endif

} // namespace

std::unique_ptr<VideoEncoder> createEncoder(Codec codec)
{
#ifdef KAM_HAVE_X264
    if (codec == Codec::H264)
        return std::make_unique<X264Encoder>();
#endif
    if (codec == Codec::MJPEG)
        return std::make_unique<MjpegEncoder>();
    return nullptr;
}

} // namespace kam
