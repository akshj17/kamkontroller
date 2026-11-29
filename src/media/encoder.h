#pragma once

#include "core/frame.h"
#include "media/mkv_writer.h"

#include <memory>
#include <string>
#include <vector>

namespace kam {

enum class Codec { H264, MJPEG };

struct EncodedPacket
{
    std::vector<uint8_t> data;
    int64_t ptsUs = 0;
    bool keyframe = false;
};

class VideoEncoder
{
public:
    virtual ~VideoEncoder() = default;
    // quality: CRF (0-51, lower is better) for H.264, JPEG quality (1-100) for MJPEG.
    virtual bool open(int width, int height, double fps, int quality, std::string *error) = 0;
    // Call before open(): no frame reordering/lookahead, every frame is emitted immediately.
    // Used for timelapse, where buffered frames would represent minutes of real time.
    void setLowLatency(bool on) { m_lowLatency = on; }
    virtual std::vector<uint8_t> codecPrivate() const { return {}; }
    virtual mkv_codec container() const = 0;
    virtual bool encode(const Frame &frame, int64_t ptsUs, std::vector<EncodedPacket> *out, std::string *error) = 0;
    virtual bool flush(std::vector<EncodedPacket> *out, std::string *error) = 0;

protected:
    bool m_lowLatency = false;
};

bool h264Available();
const char *codecName(Codec codec);
std::unique_ptr<VideoEncoder> createEncoder(Codec codec);

// Converts any supported frame to tightly packed I420 (width and height rounded down to even).
bool frameToI420(const Frame &frame, int width, int height, uint8_t *y, uint8_t *u, uint8_t *v);

// Encodes frame.rgb as a baseline JPEG (photo capture). Thread-safe.
bool encodeJpeg(const QImage &rgb, int quality, std::vector<uint8_t> *out, std::string *error);

} // namespace kam
