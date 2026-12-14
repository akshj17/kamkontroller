#include "recorder.h"

#include "core/log.h"
#include "core/platform_fourcc.h"
#include "media/mkv_writer.h"

#include <QMetaObject>

#include <chrono>
#include <cmath>

namespace kam {

Recorder::Recorder(QObject *parent)
    : QObject(parent)
{
}

Recorder::~Recorder()
{
    {
        std::lock_guard lock(m_mutex);
        m_stopRequested = true;
    }
    m_cv.notify_all();
    wait();
    if (m_mkv) {
        mkv_close(m_mkv);
        m_mkv = nullptr;
    }
}

bool Recorder::start(const RecordingConfig &config, std::string *error)
{
    m_config = config;
    m_config.width &= ~1;
    m_config.height &= ~1;
    m_encoder = createEncoder(config.codec);
    if (!m_encoder) {
        if (error)
            *error = std::string(codecName(config.codec)) + " encoding is not available in this build";
        return false;
    }
    const bool timelapse = config.mode == RecordingConfig::Mode::Timelapse;
    m_encoder->setLowLatency(timelapse);
    const double outFps = timelapse ? config.timelapseOutputFps : config.inputFps;
    if (!m_encoder->open(m_config.width, m_config.height, outFps, config.quality, error))
        return false;

    const std::vector<uint8_t> priv = m_encoder->codecPrivate();
    char err[512] = {0};
    m_mkv = mkv_open(config.path.c_str(), m_encoder->container(), m_config.width, m_config.height, outFps,
                     priv.empty() ? nullptr : priv.data(), priv.size(), err, sizeof err);
    if (!m_mkv) {
        if (error)
            *error = err[0] ? err : "could not open output file";
        return false;
    }
    // Raw driver buffers are only copied when the encoder consumes them directly; everything
    // else is encoded from the decoded image the preview already has.
    const uint32_t src = config.sourceFourcc;
    const bool jpegSource = src == V4L2_PIX_FMT_MJPEG || src == V4L2_PIX_FMT_JPEG;
    const bool yuvSource = src == V4L2_PIX_FMT_YUYV || src == V4L2_PIX_FMT_UYVY || src == V4L2_PIX_FMT_NV12
        || src == V4L2_PIX_FMT_NV21 || src == V4L2_PIX_FMT_YUV420;
    m_wantsRaw = config.codec == Codec::MJPEG ? jpegSource : yuvSource;
    // Bound queued memory rather than frame count: ~1 s of frames, at most 192 MB, at least 2.
    m_queuedBytes = 0;
    m_maxQueueBytes = 192u << 20;
    m_stopRequested = false;
    m_firstTs = -1;
    m_nextTimelapseTs = -1;
    m_timelapseIndex = 0;
    m_stats = {};
    m_active = true;
    qCInfo(lcRecord, "%s recording started: %s, %s %dx%d, %.2f fps out, quality %d",
           timelapse ? "timelapse" : "video", config.path.c_str(), codecName(config.codec), m_config.width,
           m_config.height, outFps, config.quality);
    if (timelapse)
        qCInfo(lcRecord, "timelapse: 1 frame every %.2f s, played back at %.0f fps (%.1fx speed-up)",
               config.timelapseIntervalSec, config.timelapseOutputFps,
               config.timelapseIntervalSec * config.timelapseOutputFps);
    m_thread = std::thread(&Recorder::run, this);
    return true;
}

void Recorder::requestStop()
{
    {
        std::lock_guard lock(m_mutex);
        m_stopRequested = true;
    }
    m_cv.notify_all();
}

void Recorder::wait()
{
    if (m_thread.joinable())
        m_thread.join();
}

RecorderStats Recorder::stats() const
{
    std::lock_guard lock(m_statsMutex);
    RecorderStats s = m_stats;
    std::lock_guard qlock(m_mutex);
    s.queueDepth = m_queue.size();
    return s;
}

bool Recorder::wantsFrame(int64_t ts) const
{
    if (!m_active.load())
        return false;
    if (m_config.mode == RecordingConfig::Mode::Video)
        return true;
    const int64_t next = m_nextTimelapseTs.load();
    return next < 0 || ts >= next;
}

bool Recorder::wantsRaw() const
{
    return m_wantsRaw;
}

namespace {
size_t frameBytes(const Frame &f)
{
    return f.raw.size() + size_t(f.rgb.sizeInBytes()) + sizeof(Frame);
}
} // namespace

void Recorder::pushFrame(FramePtr frame)
{
    if (m_config.mode == RecordingConfig::Mode::Timelapse) {
        // Advance the schedule on the capture thread so only the sampled frames get copied.
        const int64_t interval = std::max<int64_t>(1, std::llround(m_config.timelapseIntervalSec * 1e6));
        int64_t next = m_nextTimelapseTs.load();
        next = next < 0 ? frame->timestampUs + interval : std::max(next + interval, frame->timestampUs + interval / 2);
        m_nextTimelapseTs = next;
    }
    bool dropped = false;
    {
        std::lock_guard lock(m_mutex);
        if (m_stopRequested)
            return;
        const size_t bytes = frameBytes(*frame);
        const size_t maxFrames = size_t(std::clamp(m_config.inputFps, 2.0, 120.0));
        while (!m_queue.empty() && (m_queue.size() >= maxFrames || m_queuedBytes + bytes > m_maxQueueBytes)
               && m_queue.size() >= 2) {
            m_queuedBytes -= frameBytes(*m_queue.front());
            m_queue.pop_front();
            dropped = true;
        }
        m_queuedBytes += bytes;
        m_queue.push_back(std::move(frame));
    }
    m_cv.notify_one();
    std::lock_guard lock(m_statsMutex);
    m_stats.framesIn++;
    if (dropped) {
        m_stats.framesDropped++;
        if (m_stats.framesDropped == 1 || m_stats.framesDropped % 30 == 0)
            qCWarning(lcRecord, "encoder is falling behind: %llu frame(s) dropped so far",
                      (unsigned long long)m_stats.framesDropped);
    }
}

bool Recorder::writePackets(std::vector<EncodedPacket> &packets, std::string *error)
{
    for (const EncodedPacket &p : packets) {
        if (mkv_write_frame(m_mkv, p.data.data(), p.data.size(), p.ptsUs, p.keyframe ? 1 : 0) != 0) {
            if (error)
                *error = "write failed (disk full or removed?)";
            return false;
        }
        std::lock_guard lock(m_statsMutex);
        m_stats.framesWritten++;
        m_stats.bytesWritten += p.data.size();
    }
    packets.clear();
    return true;
}

void Recorder::run()
{
    using Clock = std::chrono::steady_clock;
    std::string error;
    bool ok = true;
    std::vector<EncodedPacket> packets;
    double encodeEma = 0;
    auto lastFlush = Clock::now();
    const bool timelapse = m_config.mode == RecordingConfig::Mode::Timelapse;
    const double tlFrameUs = 1e6 / std::max(1.0, m_config.timelapseOutputFps);

    while (ok) {
        FramePtr frame;
        {
            std::unique_lock lock(m_mutex);
            m_cv.wait(lock, [this] { return m_stopRequested || !m_queue.empty(); });
            if (m_queue.empty())
                break; // stop requested and fully drained
            frame = std::move(m_queue.front());
            m_queue.pop_front();
            m_queuedBytes -= frameBytes(*frame);
        }
        int64_t pts;
        if (timelapse) {
            pts = std::llround(double(m_timelapseIndex) * tlFrameUs);
        } else {
            if (m_firstTs < 0)
                m_firstTs = frame->timestampUs;
            pts = frame->timestampUs - m_firstTs;
        }
        const auto t0 = Clock::now();
        // A frame the encoder cannot use (corrupt JPEG, size change) is skipped, not fatal.
        // Only write errors end the recording.
        std::string encodeError;
        if (m_encoder->encode(*frame, pts, &packets, &encodeError)) {
            if (timelapse)
                ++m_timelapseIndex;
            ok = writePackets(packets, &error);
        } else {
            packets.clear();
            std::lock_guard lock(m_statsMutex);
            if (++m_stats.framesSkipped <= 5)
                qCWarning(lcRecord, "skipped frame %u: %s", frame->sequence, encodeError.c_str());
        }
        // Bound what a crash or power loss can cost: push data to the kernel every 2 s.
        if (ok && Clock::now() - lastFlush > std::chrono::seconds(2)) {
            if (mkv_flush(m_mkv) != 0) {
                ok = false;
                error = "write failed (disk full or removed?)";
            }
            lastFlush = Clock::now();
        }
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        encodeEma = encodeEma == 0 ? ms : encodeEma * 0.9 + ms * 0.1;
        std::lock_guard lock(m_statsMutex);
        m_stats.encodeMs = encodeEma;
    }

    m_active = false;
    if (ok)
        ok = m_encoder->flush(&packets, &error) && writePackets(packets, &error);
    if (mkv_close(m_mkv) != 0 && ok) {
        ok = false;
        error = "could not finalise the file";
    }
    m_mkv = nullptr;
    m_encoder.reset();

    const RecorderStats s = stats();
    QString message;
    if (ok) {
        qCInfo(lcRecord, "recording finished: %llu frames written, %llu dropped, %.1f MB",
               (unsigned long long)s.framesWritten, (unsigned long long)s.framesDropped, s.bytesWritten / 1048576.0);
        message = QString::fromStdString(m_config.path);
    } else {
        qCCritical(lcRecord, "recording failed: %s", error.c_str());
        message = QString::fromStdString(error);
    }
    QMetaObject::invokeMethod(this, [this, ok, message] { emit finished(ok, message); }, Qt::QueuedConnection);
}

} // namespace kam
