#pragma once

// Single owner of the camera stream. A dedicated thread dequeues V4L2 buffers, converts each
// frame once for display, and fans it out to the preview (latest-frame slot, never blocks) and
// to an optional FrameSink (recorder). This is what lets the preview keep running at full rate
// while recording: nobody else ever opens the stream.

#include "core/frame.h"
#include "core/v4l2device.h"

#include <QObject>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace kam {

struct StreamRequest
{
    std::string device;
    uint32_t fourcc = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    Fraction interval;
};

struct CaptureStats
{
    double fps = 0;
    uint64_t frames = 0;
    uint64_t droppedByDriver = 0; // sequence gaps
    uint64_t corrupt = 0;
    double convertMs = 0;         // time to decode/convert one frame for display
};

class CaptureEngine : public QObject
{
    Q_OBJECT

public:
    explicit CaptureEngine(QObject *parent = nullptr);
    ~CaptureEngine() override;

    bool start(const StreamRequest &request, std::string *error);
    void stop();
    bool isRunning() const { return m_running.load(); }
    NegotiatedFormat format() const { return m_format; }
    std::string devicePath() const { return m_devicePath; }

    // Returns the newest frame and re-arms the frameAvailable() notification.
    FramePtr takeLatestFrame();
    FramePtr peekLatestFrame() const;

    void setSink(std::shared_ptr<FrameSink> sink);
    CaptureStats stats() const;

signals:
    // Coalesced: emitted at most once until takeLatestFrame() is called.
    void frameAvailable();
    void streamFailed(const QString &message);

private:
    void run();
    bool convert(const V4l2Device::Buffer &buffer, Frame *frame);

    V4l2Device m_device;
    NegotiatedFormat m_format;
    std::string m_devicePath;
    std::thread m_thread;
    std::atomic<bool> m_running {false};
    std::atomic<bool> m_stopRequested {false};
    std::atomic<bool> m_notifyPending {false};
    // Incremented by every start() (GUI thread). A failure posted by an old stream's thread is
    // ignored if a newer stream has started since.
    uint64_t m_generation = 0;

    mutable std::mutex m_frameMutex;
    FramePtr m_latest;

    mutable std::mutex m_sinkMutex;
    std::shared_ptr<FrameSink> m_sink;

    mutable std::mutex m_statsMutex;
    CaptureStats m_stats;

    void *m_jpeg = nullptr; // tjhandle, used only on the capture thread
#ifndef __linux__
    void *m_camera = nullptr;
    void *m_captureSession = nullptr;
    void *m_videoSink = nullptr;
#endif
};

} // namespace kam
