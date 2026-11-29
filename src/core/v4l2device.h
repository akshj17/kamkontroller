#pragma once

// Thin, dependency-free C++ wrapper around the Linux V4L2 capture API.
// One instance owns one file descriptor. It is not thread-safe by itself; the capture
// engine drives a streaming instance from its own thread, and the UI uses a second,
// non-streaming instance for controls (V4L2 allows any number of opens per device).

#include <cstdint>
#include <string>
#include <vector>

namespace kam {

struct Fraction
{
    uint32_t num = 0; // frame interval numerator   (seconds = num/den)
    uint32_t den = 0;
    double fps() const { return num ? double(den) / double(num) : 0.0; }
};

struct FrameSize
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<Fraction> intervals; // sorted fastest first
};

struct PixelFormat
{
    uint32_t fourcc = 0;
    std::string description;
    bool compressed = false;
    bool supported = false; // can KamKontroller decode it
    std::vector<FrameSize> sizes;
};

struct DeviceInfo
{
    std::string path;     // /dev/videoN
    std::string card;     // human-readable name
    std::string busInfo;  // stable-ish identifier for settings
    std::string driver;
};

struct NegotiatedFormat
{
    uint32_t fourcc = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t bytesPerLine = 0;
    uint32_t sizeImage = 0;
    Fraction interval;
};

struct ControlMenuItem
{
    uint32_t index = 0;
    std::string name;   // for MENU
    int64_t value = 0;  // for INTEGER_MENU
};

struct Control
{
    uint32_t id = 0;
    uint32_t type = 0;  // V4L2_CTRL_TYPE_*
    std::string name;
    std::string category;
    int64_t minimum = 0;
    int64_t maximum = 0;
    uint64_t step = 1;
    int64_t defaultValue = 0;
    int64_t value = 0;
    uint32_t flags = 0;
    std::vector<ControlMenuItem> menu;

    bool readOnly() const;
    bool inactive() const;
    bool writable() const;
};

std::string fourccToString(uint32_t fourcc);
bool isSupportedPixelFormat(uint32_t fourcc);

// Lists capture-capable /dev/video* nodes (metadata-only nodes are filtered out).
std::vector<DeviceInfo> enumerateDevices();

class V4l2Device
{
public:
    struct Buffer
    {
        int index = -1;
        const uint8_t *data = nullptr;
        size_t bytesUsed = 0;
        uint32_t sequence = 0;
        int64_t timestampUs = 0; // CLOCK_MONOTONIC
        bool error = false;      // driver flagged the frame as corrupt
    };

    enum class DequeueResult { Ok, Timeout, Error, Gone };

    V4l2Device() = default;
    ~V4l2Device();
    V4l2Device(const V4l2Device &) = delete;
    V4l2Device &operator=(const V4l2Device &) = delete;

    bool open(const std::string &path, std::string *error);
    void close();
    bool isOpen() const { return m_fd >= 0; }
    int fd() const { return m_fd; }
    const DeviceInfo &info() const { return m_info; }

    // Formats
    std::vector<PixelFormat> enumerateFormats() const;
    bool setFormat(uint32_t fourcc, uint32_t width, uint32_t height, Fraction interval,
                   NegotiatedFormat *result, std::string *error);

    // Streaming (mmap)
    bool startStreaming(unsigned bufferCount, std::string *error);
    DequeueResult dequeue(int timeoutMs, Buffer *buffer, std::string *error);
    bool requeue(int index, std::string *error);
    void stopStreaming();
    bool streaming() const { return m_streaming; }

    // Controls
    std::vector<Control> queryControls() const;
    bool queryControl(uint32_t id, Control *control) const;
    bool setControl(uint32_t id, int64_t value, std::string *error);
    bool subscribeControlEvents();
    // Drains pending control-change events; returns ids whose value or flags changed.
    // *gone is set when the device has been unplugged (the caller must stop polling the fd).
    std::vector<uint32_t> readControlEvents(bool *gone = nullptr);

private:
    int xioctl(unsigned long request, void *arg) const;
    void releaseBuffers();

    struct Mapping
    {
        void *start = nullptr;
        size_t length = 0;
    };

    int m_fd = -1;
    DeviceInfo m_info;
    std::vector<Mapping> m_buffers;
    bool m_streaming = false;
};

} // namespace kam
