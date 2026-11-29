#pragma once

#include <QImage>

#include <cstdint>
#include <memory>
#include <vector>

namespace kam {

// One captured frame. `rgb` is always populated (it drives the preview); `raw` holds a copy of
// the driver buffer only when a recorder asked for it, so idle preview costs no extra copies.
struct Frame
{
    uint32_t fourcc = 0;
    int width = 0;  // geometry of `raw` as delivered by the driver
    int height = 0;
    int stride = 0; // bytes per line of `raw` for packed/planar formats
    std::vector<uint8_t> raw;
    QImage rgb; // QImage::Format_RGB32
    int64_t timestampUs = 0; // CLOCK_MONOTONIC
    uint32_t sequence = 0;
};

using FramePtr = std::shared_ptr<const Frame>;

// Something that consumes frames from the capture thread (e.g. a recorder).
// pushFrame() must never block: it is called on the capture thread.
class FrameSink
{
public:
    virtual ~FrameSink() = default;
    virtual bool wantsFrame(int64_t timestampUs) const = 0;
    virtual bool wantsRaw() const = 0;
    virtual void pushFrame(FramePtr frame) = 0;
};

} // namespace kam
