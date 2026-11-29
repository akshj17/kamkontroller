// Headless end-to-end check of the capture/record pipeline against a real camera.
// Verifies that preview frames keep flowing at full rate *while* a recording is running.
//
//   kamkontroller-selftest [/dev/videoN] [output-dir]

#include "core/captureengine.h"
#include "core/log.h"
#include "media/encoder.h"
#include "media/recorder.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QTimer>

#include <cstdio>

using namespace kam;

namespace {
int failures = 0;

void check(bool ok, const char *what)
{
    std::printf("%s  %s\n", ok ? "[PASS]" : "[FAIL]", what);
    if (!ok)
        ++failures;
}

void spin(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// Counts preview notifications the same way the GUI consumes them.
struct PreviewCounter
{
    int frames = 0;
};

bool record(CaptureEngine &engine, PreviewCounter &counter, RecordingConfig cfg, int ms, RecorderStats *out)
{
    auto rec = std::make_shared<Recorder>();
    std::string err;
    if (!rec->start(cfg, &err)) {
        std::printf("  recorder start failed: %s\n", err.c_str());
        return false;
    }
    engine.setSink(rec);
    const int before = counter.frames;
    spin(ms);
    const int during = counter.frames - before;
    engine.setSink(nullptr);
    bool done = false, ok = false;
    QObject::connect(rec.get(), &Recorder::finished, [&](bool success, const QString &msg) {
        done = true;
        ok = success;
        std::printf("  finished: %s\n", qPrintable(msg));
    });
    rec->requestStop();
    QElapsedTimer t;
    t.start();
    while (!done && t.elapsed() < 10000)
        spin(20);
    rec->wait();
    *out = rec->stats();
    std::printf("  preview frames during recording: %d in %d ms (%.1f fps)\n", during, ms, during * 1000.0 / ms);
    std::printf("  written=%llu dropped=%llu bytes=%llu encode=%.2f ms\n", (unsigned long long)out->framesWritten,
                (unsigned long long)out->framesDropped, (unsigned long long)out->bytesWritten, out->encodeMs);
    return done && ok;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    LogBus::install(qEnvironmentVariableIsSet("KAM_DEBUG"));

    const auto devices = enumerateDevices();
    for (const auto &d : devices)
        std::printf("device %s  %s  (%s)\n", d.path.c_str(), d.card.c_str(), d.busInfo.c_str());
    const std::string path = argc > 1 ? argv[1] : (devices.empty() ? "" : devices.front().path);
    const QString outDir = argc > 2 ? argv[2] : QDir::tempPath();
    check(!path.empty(), "found a capture device");
    if (path.empty())
        return 1;

    V4l2Device ctl;
    std::string err;
    check(ctl.open(path, &err), "open control handle");
    const auto formats = ctl.enumerateFormats();
    for (const auto &f : formats) {
        std::printf("format %s (%s)%s\n", fourccToString(f.fourcc).c_str(), f.description.c_str(),
                    f.supported ? "" : " [unsupported]");
        for (const auto &s : f.sizes)
            std::printf("    %ux%u @ %.1f fps\n", s.width, s.height, s.intervals.empty() ? 0 : s.intervals[0].fps());
    }
    check(!formats.empty() && !formats[0].sizes.empty(), "enumerate formats");
    const auto controls = ctl.queryControls();
    for (const auto &c : controls)
        std::printf("control %-28s type=%u [%lld..%lld] def=%lld val=%lld flags=0x%x menu=%zu (%s)\n", c.name.c_str(),
                    c.type, (long long)c.minimum, (long long)c.maximum, (long long)c.defaultValue, (long long)c.value,
                    c.flags, c.menu.size(), c.category.c_str());
    check(!controls.empty(), "query controls");
    if (!controls.empty()) {
        // Round-trip a control while streaming later; here verify set/get on the idle handle.
        const Control c = controls.front();
        const int64_t target = c.value == c.maximum ? c.minimum : c.value + int64_t(c.step);
        bool ok = ctl.setControl(c.id, target, &err);
        Control after;
        ctl.queryControl(c.id, &after);
        check(ok && after.value == target, "set control and read back");
        ctl.setControl(c.id, c.value, &err);
    }

    const auto &fmt = formats.front();
    StreamRequest req {path, fmt.fourcc, fmt.sizes[0].width, fmt.sizes[0].height,
                       fmt.sizes[0].intervals.empty() ? Fraction {} : fmt.sizes[0].intervals[0]};
    CaptureEngine engine;
    PreviewCounter counter;
    QObject::connect(&engine, &CaptureEngine::frameAvailable, [&] {
        if (engine.takeLatestFrame())
            ++counter.frames;
    });
    check(engine.start(req, &err), "start streaming");
    if (!engine.isRunning()) {
        std::printf("  %s\n", err.c_str());
        return 1;
    }
    spin(2500);
    auto stats = engine.stats();
    std::printf("  idle: %.1f fps, %llu frames, %llu driver drops, convert %.2f ms\n", stats.fps,
                (unsigned long long)stats.frames, (unsigned long long)stats.droppedByDriver, stats.convertMs);
    const double nominal = engine.format().interval.fps();
    // Many UVC sensors stretch exposure in low light, so compare against what we measured idle
    // rather than the nominal rate.
    const double idleFps = stats.fps;
    check(idleFps > 1.0, "idle preview frame rate");
    if (idleFps < nominal * 0.5)
        std::printf("  note: camera delivers %.1f fps of nominal %.1f (low light / auto exposure?)\n", idleFps, nominal);

    // Controls while streaming (separate fd, like the GUI does).
    if (!controls.empty()) {
        const Control c = controls.front();
        check(ctl.setControl(c.id, c.value, &err), "set control while streaming");
    }

    RecordingConfig cfg;
    cfg.sourceFourcc = engine.format().fourcc;
    cfg.width = int(engine.format().width);
    cfg.height = int(engine.format().height);
    cfg.inputFps = nominal > 0 ? nominal : 30;

    RecorderStats rs;
    for (Codec codec : {Codec::H264, Codec::MJPEG}) {
        if (codec == Codec::H264 && !h264Available())
            continue;
        cfg.mode = RecordingConfig::Mode::Video;
        cfg.codec = codec;
        cfg.quality = codec == Codec::H264 ? 23 : 85;
        cfg.path = QDir(outDir).filePath(codec == Codec::H264 ? "selftest_h264.mkv" : "selftest_mjpeg.mkv").toStdString();
        std::printf("recording %s for 4 s -> %s\n", codecName(codec), cfg.path.c_str());
        const int before = counter.frames;
        const bool ok = record(engine, counter, cfg, 4000, &rs);
        const int previewDuring = counter.frames - before;
        check(ok && rs.framesWritten >= uint64_t(idleFps * 3.5), "video recording written");
        check(previewDuring >= int(idleFps * 3.5), "preview kept running at full rate during recording");
        check(rs.framesDropped == 0, "no frames dropped by encoder");
    }

    cfg.mode = RecordingConfig::Mode::Timelapse;
    cfg.codec = h264Available() ? Codec::H264 : Codec::MJPEG;
    cfg.quality = 23;
    cfg.timelapseIntervalSec = 0.25;
    cfg.path = QDir(outDir).filePath("selftest_timelapse.mkv").toStdString();
    std::printf("timelapse 0.25 s interval for 3 s -> %s\n", cfg.path.c_str());
    check(record(engine, counter, cfg, 3000, &rs) && rs.framesWritten >= 10 && rs.framesWritten <= 14,
          "timelapse sampled ~12 frames");

    // Switch resolution on the fly (what the format picker in the controls panel does).
    if (fmt.sizes.size() > 1) {
        const auto &alt = fmt.sizes[1];
        StreamRequest small {path, fmt.fourcc, alt.width, alt.height,
                             alt.intervals.empty() ? Fraction {} : alt.intervals[0]};
        const int before = counter.frames;
        const bool restarted = engine.start(small, &err);
        spin(2000);
        FramePtr f = engine.peekLatestFrame();
        check(restarted && counter.frames > before && f && f->rgb.width() == int(alt.width)
                  && f->rgb.height() == int(alt.height),
              "live resolution switch");
        engine.start(req, &err); // back to the original format
        spin(1500);
    }

    FramePtr latest = engine.peekLatestFrame();
    std::vector<uint8_t> jpeg;
    const bool photoOk = latest && encodeJpeg(latest->rgb, 95, &jpeg, &err);
    const QString photo = QDir(outDir).filePath("selftest_photo.jpg");
    QFile f(photo);
    check(photoOk && f.open(QIODevice::WriteOnly) && f.write(reinterpret_cast<const char *>(jpeg.data()), qint64(jpeg.size())) > 0,
          "photo from live stream");
    f.close();

    engine.stop();
    check(!engine.isRunning(), "stream stopped cleanly");
    std::printf("\n%s (%d failure%s)\n", failures ? "SELFTEST FAILED" : "SELFTEST PASSED", failures,
                failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
