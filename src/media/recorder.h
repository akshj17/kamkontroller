#pragma once

// Encodes frames pushed from the capture thread on its own worker thread and muxes them into
// Matroska. The capture thread never waits on the encoder: if encoding falls behind, the bounded
// queue drops the oldest pending frame and the drop is counted and logged.

#include "core/frame.h"
#include "media/encoder.h"

#include <QObject>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace kam {

struct RecordingConfig
{
    enum class Mode { Video, Timelapse };
    Mode mode = Mode::Video;
    Codec codec = Codec::H264;
    std::string path;
    uint32_t sourceFourcc = 0;        // camera pixel format (decides whether raw copies are needed)
    int width = 0;
    int height = 0;
    double inputFps = 30;
    int quality = 23;                 // CRF for H.264, JPEG quality for MJPEG
    double timelapseIntervalSec = 1;  // one frame captured every N seconds
    double timelapseOutputFps = 24;   // playback rate of the timelapse file
};

struct RecorderStats
{
    uint64_t framesIn = 0;
    uint64_t framesWritten = 0;
    uint64_t framesDropped = 0;   // encoder fell behind
    uint64_t framesSkipped = 0;   // frames the encoder could not use (corrupt/size mismatch)
    uint64_t bytesWritten = 0;
    size_t queueDepth = 0;
    double encodeMs = 0;
};

class Recorder : public QObject, public FrameSink
{
    Q_OBJECT

public:
    explicit Recorder(QObject *parent = nullptr);
    ~Recorder() override;

    // Opens the encoder and output file synchronously so configuration errors surface immediately.
    bool start(const RecordingConfig &config, std::string *error);
    // Asks the worker to drain, flush and finalise. finished() is emitted when done.
    void requestStop();
    // Joins the worker (call after finished(), or to abort during shutdown).
    void wait();
    bool isActive() const { return m_active.load(); }
    const RecordingConfig &config() const { return m_config; }
    RecorderStats stats() const;

    // FrameSink (capture thread)
    bool wantsFrame(int64_t timestampUs) const override;
    bool wantsRaw() const override;
    void pushFrame(FramePtr frame) override;

signals:
    void finished(bool ok, const QString &message);

private:
    void run();
    bool writePackets(std::vector<EncodedPacket> &packets, std::string *error);

    RecordingConfig m_config;
    std::unique_ptr<VideoEncoder> m_encoder;
    struct mkv_writer *m_mkv = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_active {false};

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<FramePtr> m_queue;
    bool m_stopRequested = false;
    size_t m_queuedBytes = 0;
    size_t m_maxQueueBytes = 0;
    bool m_wantsRaw = true;

    // Video: first timestamp. Timelapse: next capture time and output frame counter.
    mutable std::atomic<int64_t> m_firstTs {-1};
    mutable std::atomic<int64_t> m_nextTimelapseTs {-1};
    int64_t m_timelapseIndex = 0;

    mutable std::mutex m_statsMutex;
    RecorderStats m_stats;
};

} // namespace kam
