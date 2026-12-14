#include "captureengine.h"

#include "core/log.h"
#include "core/platform_fourcc.h"
#include "media/pixconv.h"

#include <QMetaObject>

#ifdef __linux__
#include <linux/videodev2.h>
#endif

#include <turbojpeg.h>
#ifndef __linux__
#include <QCamera>
#include <QCameraDevice>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QVideoSink>
#include <QVideoFrame>
#endif

#include <chrono>
#include <cstring>

namespace kam {

CaptureEngine::CaptureEngine(QObject *parent)
    : QObject(parent)
{
}

CaptureEngine::~CaptureEngine()
{
    stop();
    if (m_jpeg)
        tj3Destroy(static_cast<tjhandle>(m_jpeg));
}

bool CaptureEngine::start(const StreamRequest &request, std::string *error)
{
    stop();
#ifndef __linux__
    const QByteArray cameraId = QByteArray::fromHex(QByteArray(request.device.c_str()));
    QCameraDevice device;
    for (const QCameraDevice &candidate : QMediaDevices::videoInputs()) {
        if (candidate.id() == cameraId) {
            device = candidate;
            break;
        }
    }
    if (device.isNull()) {
        if (error)
            *error = "Selected camera is no longer available";
        return false;
    }

    auto *camera = new QCamera(device, this);
    auto *session = new QMediaCaptureSession(this);
    auto *sink = new QVideoSink(this);
    session->setCamera(camera);
    session->setVideoSink(sink);

    connect(sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &videoFrame) {
        QImage image = videoFrame.toImage();
        if (image.isNull())
            return;
        image = image.convertToFormat(QImage::Format_RGB32).copy();
        auto frame = std::make_shared<Frame>();
        frame->width = image.width();
        frame->height = image.height();
        frame->stride = int(image.bytesPerLine());
        frame->rgb = std::move(image);
        frame->timestampUs = videoFrame.startTime() >= 0
            ? videoFrame.startTime()
            : int64_t(std::chrono::steady_clock::now().time_since_epoch().count() / 1000);

        {
            std::lock_guard lock(m_frameMutex);
            m_latest = frame;
        }
        {
            std::lock_guard lock(m_sinkMutex);
            if (m_sink && m_sink->wantsFrame(frame->timestampUs))
                m_sink->pushFrame(frame);
        }
        if (!m_notifyPending.exchange(true))
            QMetaObject::invokeMethod(this, [this] { emit frameAvailable(); }, Qt::QueuedConnection);
    });

    m_camera = camera;
    m_captureSession = session;
    m_videoSink = sink;
    m_format = {0, request.width, request.height, 0, 0, request.interval};
    m_devicePath = request.device;
    m_running = true;
    m_stopRequested = false;
    camera->start();
    qCInfo(lcCapture, "started Qt Multimedia camera %s", request.device.c_str());
    return true;
#else
    if (!m_device.open(request.device, error))
        return false;
    NegotiatedFormat negotiated;
    if (!m_device.setFormat(request.fourcc, request.width, request.height, request.interval, &negotiated, error)) {
        m_device.close();
        return false;
    }
    if (!m_device.startStreaming(4, error)) {
        m_device.close();
        return false;
    }
    if (!m_jpeg)
        m_jpeg = tj3Init(TJINIT_DECOMPRESS);

    m_format = negotiated;
    m_devicePath = request.device;
    {
        std::lock_guard lock(m_statsMutex);
        m_stats = {};
    }
    {
        std::lock_guard lock(m_frameMutex);
        m_latest.reset();
    }
    qCInfo(lcCapture, "streaming %s: %s %ux%u @ %.2f fps (bytesperline %u, sizeimage %u)",
           request.device.c_str(), fourccToString(negotiated.fourcc).c_str(), negotiated.width,
           negotiated.height, negotiated.interval.fps(), negotiated.bytesPerLine, negotiated.sizeImage);
    m_stopRequested = false;
    m_notifyPending = false;
    ++m_generation;
    m_running = true;
    m_thread = std::thread(&CaptureEngine::run, this);
    return true;
#endif
}

void CaptureEngine::stop()
{
#ifndef __linux__
    if (m_camera) {
        auto *camera = static_cast<QCamera *>(m_camera);
        camera->stop();
        if (m_captureSession)
            static_cast<QMediaCaptureSession *>(m_captureSession)->setCamera(nullptr);
        delete camera;
        m_camera = nullptr;
    }
    if (m_captureSession) {
        delete static_cast<QMediaCaptureSession *>(m_captureSession);
        m_captureSession = nullptr;
    }
    m_videoSink = nullptr;
    m_running = false;
    m_latest.reset();
    qCInfo(lcCapture, "Qt Multimedia camera stopped");
#else
    m_stopRequested = true;
    if (m_thread.joinable())
        m_thread.join();
    m_running = false;
    if (m_device.isOpen()) {
        m_device.close();
        qCInfo(lcCapture, "stream stopped");
    }
#endif
}

FramePtr CaptureEngine::takeLatestFrame()
{
    m_notifyPending = false;
    std::lock_guard lock(m_frameMutex);
    return m_latest;
}

FramePtr CaptureEngine::peekLatestFrame() const
{
    std::lock_guard lock(m_frameMutex);
    return m_latest;
}

void CaptureEngine::setSink(std::shared_ptr<FrameSink> sink)
{
    std::lock_guard lock(m_sinkMutex);
    m_sink = std::move(sink);
}

CaptureStats CaptureEngine::stats() const
{
    std::lock_guard lock(m_statsMutex);
    return m_stats;
}

bool CaptureEngine::convert(const V4l2Device::Buffer &buf, Frame *frame)
{
#ifdef __linux__
    const int w = int(m_format.width);
    const int h = int(m_format.height);
    const int stride = int(m_format.bytesPerLine);
    const uint8_t *src = buf.data;
    const size_t used = buf.bytesUsed;

    if (m_format.fourcc == V4L2_PIX_FMT_MJPEG || m_format.fourcc == V4L2_PIX_FMT_JPEG) {
        auto tj = static_cast<tjhandle>(m_jpeg);
        if (!tj || tj3DecompressHeader(tj, src, used) != 0)
            return false;
        const int jw = tj3Get(tj, TJPARAM_JPEGWIDTH);
        const int jh = tj3Get(tj, TJPARAM_JPEGHEIGHT);
        if (jw <= 0 || jh <= 0)
            return false;
        frame->rgb = QImage(jw, jh, QImage::Format_RGB32);
        tj3Set(tj, TJPARAM_FASTDCT, 1);
        tj3Set(tj, TJPARAM_FASTUPSAMPLE, 1);
        // Warnings (e.g. truncated data) still yield a usable image.
        if (tj3Decompress8(tj, src, used, frame->rgb.bits(), int(frame->rgb.bytesPerLine()), TJPF_BGRX) != 0
            && tj3GetErrorCode(tj) == TJERR_FATAL)
            return false;
        frame->width = jw;
        frame->height = jh;
        return true;
    }

    const bool subsampled = m_format.fourcc != V4L2_PIX_FMT_RGB24 && m_format.fourcc != V4L2_PIX_FMT_BGR24
        && m_format.fourcc != V4L2_PIX_FMT_GREY;
    const int cw = subsampled ? (w & ~1) : w; // converted area
    const int ch = subsampled ? (h & ~1) : h;
    if (cw <= 0 || ch <= 0)
        return false;
    // frame->width/height keep the raw buffer geometry (the encoder needs it to locate planes);
    // the decoded image may be one pixel smaller for odd-sized subsampled formats.
    frame->rgb = QImage(cw, ch, QImage::Format_RGB32);
    uint8_t *dst = frame->rgb.bits();
    const int ds = int(frame->rgb.bytesPerLine());
    const size_t plane = size_t(stride) * size_t(h);
    const size_t chromaRows = size_t(h + 1) / 2;
    switch (m_format.fourcc) {
    case V4L2_PIX_FMT_YUYV:
    case V4L2_PIX_FMT_UYVY:
        if (used < plane)
            return false;
        kam_yuyv_to_rgb32(src, stride, dst, ds, cw, ch, m_format.fourcc == V4L2_PIX_FMT_UYVY);
        return true;
    case V4L2_PIX_FMT_NV12:
    case V4L2_PIX_FMT_NV21:
        if (used < plane + size_t(stride) * chromaRows)
            return false;
        kam_nv12_to_rgb32(src, stride, src + plane, stride, dst, ds, cw, ch, m_format.fourcc == V4L2_PIX_FMT_NV21);
        return true;
    case V4L2_PIX_FMT_YUV420: {
        const int cs = stride / 2;
        if (used < plane + 2 * size_t(cs) * chromaRows)
            return false;
        const uint8_t *u = src + plane;
        const uint8_t *v = u + size_t(cs) * chromaRows;
        kam_i420_to_rgb32(src, stride, u, cs, v, cs, dst, ds, cw, ch);
        return true;
    }
    case V4L2_PIX_FMT_RGB24:
    case V4L2_PIX_FMT_BGR24:
        if (used < plane)
            return false;
        kam_rgb24_to_rgb32(src, stride, dst, ds, w, h, m_format.fourcc == V4L2_PIX_FMT_BGR24);
        return true;
    case V4L2_PIX_FMT_GREY:
        if (used < plane)
            return false;
        kam_grey_to_rgb32(src, stride, dst, ds, w, h);
        return true;
    default:
        return false;
    }
#else
    Q_UNUSED(buf);
    Q_UNUSED(frame);
    return false;
#endif
}

void CaptureEngine::run()
{
    using Clock = std::chrono::steady_clock;
    const uint64_t generation = m_generation; // written by start() before this thread was created
    int64_t lastSequence = -1;
    int timeouts = 0;
    uint64_t windowFrames = 0;
    auto windowStart = Clock::now();
    double convertEma = 0;

    while (!m_stopRequested) {
        V4l2Device::Buffer buf;
        std::string error;
        const auto result = m_device.dequeue(200, &buf, &error);
        if (result == V4l2Device::DequeueResult::Timeout) {
            if (++timeouts == 15) // ~3 s without frames
                qCWarning(lcCapture, "no frames from the camera for 3 seconds");
            continue;
        }
        if (result != V4l2Device::DequeueResult::Ok) {
            qCCritical(lcCapture, "capture stopped: %s", error.c_str());
            m_running = false;
            QMetaObject::invokeMethod(
                this,
                [this, generation, msg = QString::fromStdString(error)] {
                    if (generation == m_generation) // ignore failures of a stream already replaced
                        emit streamFailed(msg);
                },
                Qt::QueuedConnection);
            return;
        }
        timeouts = 0;

        uint64_t gap = 0;
        if (lastSequence >= 0 && buf.sequence > uint32_t(lastSequence) + 1)
            gap = buf.sequence - uint32_t(lastSequence) - 1;
        lastSequence = buf.sequence;

        auto frame = std::make_shared<Frame>();
        frame->fourcc = m_format.fourcc;
        frame->width = int(m_format.width);
        frame->height = int(m_format.height);
        frame->stride = int(m_format.bytesPerLine);
        frame->timestampUs = buf.timestampUs;
        frame->sequence = buf.sequence;

        const auto t0 = Clock::now();
        const bool ok = !buf.error && buf.bytesUsed > 0 && convert(buf, frame.get());

        std::shared_ptr<FrameSink> sink;
        {
            std::lock_guard lock(m_sinkMutex);
            sink = m_sink;
        }
        const bool sinkWants = ok && sink && sink->wantsFrame(frame->timestampUs);
        if (sinkWants && sink->wantsRaw())
            frame->raw.assign(buf.data, buf.data + buf.bytesUsed);

        if (!m_device.requeue(buf.index, &error))
            qCWarning(lcCapture, "requeue failed: %s", error.c_str());
        const double convertMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        convertEma = convertEma == 0 ? convertMs : convertEma * 0.9 + convertMs * 0.1;

        ++windowFrames;
        const auto now = Clock::now();
        const double windowSec = std::chrono::duration<double>(now - windowStart).count();
        {
            std::lock_guard lock(m_statsMutex);
            m_stats.frames++;
            m_stats.droppedByDriver += gap;
            if (!ok)
                m_stats.corrupt++;
            m_stats.convertMs = convertEma;
            if (windowSec >= 1.0) {
                m_stats.fps = windowFrames / windowSec;
                windowFrames = 0;
                windowStart = now;
            }
        }
        if (gap)
            qCDebug(lcCapture, "driver dropped %llu frame(s) before sequence %u", (unsigned long long)gap, buf.sequence);
        if (!ok) {
            if (m_stats.corrupt <= 5)
                qCDebug(lcCapture, "skipping corrupt/undecodable frame %u (%zu bytes)", buf.sequence, buf.bytesUsed);
            continue;
        }

        FramePtr shared = frame;
        if (sinkWants)
            sink->pushFrame(shared);
        {
            std::lock_guard lock(m_frameMutex);
            m_latest = shared;
        }
        if (!m_notifyPending.exchange(true))
            QMetaObject::invokeMethod(this, &CaptureEngine::frameAvailable, Qt::QueuedConnection);
    }
}

} // namespace kam
