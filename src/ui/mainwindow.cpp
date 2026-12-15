#include "mainwindow.h"

#include "core/log.h"
#include "core/platform_fourcc.h"
#ifdef __linux__
#include <QFileSystemWatcher>
#endif

#include "ui/controlspanel.h"
#include "ui/debugwindow.h"
#include "ui/previewwidget.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenuBar>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

using namespace kam;

namespace {

const char *kStyle = R"(
    QWidget { color: #dce5df; background: #151a18; font-family: "Noto Sans", "DejaVu Sans", sans-serif; font-size: 12px; }
    QLabel { background: transparent; }
    #intervalBox { background: transparent; }
    QMainWindow, #mainPane { background: #191f1c; }
    QMenuBar { background: #151a18; }
    QMenuBar::item:selected, QMenu::item:selected { background: #35452f; }
    QMenu { background: #202824; border: 1px solid #39463f; }
    #overlayPanel { background: #1b221e; border: 1px solid #3d4a3a; border-radius: 6px; }
    #overlayPanel QWidget { background: transparent; }
    #overlayPanel QComboBox, #overlayPanel QSpinBox, #overlayPanel QLineEdit { background: #202824; }
    #brand { color: #c6e36b; font-size: 14px; font-weight: 700; background: transparent; }
    #eyebrow { color: #84958b; font-size: 10px; font-weight: 700; letter-spacing: 1px; }
    #pageTitle { color: #edf3ee; font-size: 18px; font-weight: 700; }
    #controlName { font-weight: 600; }
    #formatLabel { color: #91a098; font-family: monospace; font-size: 11px; background: transparent; }
    #hint { color: #c9a86a; font-size: 11px; padding: 4px 0; }
    QComboBox, QSpinBox, QDoubleSpinBox, QLineEdit {
        background: #202824; color: #e3ebe5; border: 1px solid #39463f; border-radius: 3px;
        padding: 4px 7px; min-height: 18px; selection-background-color: #506331;
    }
    QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QLineEdit:focus { border-color: #9ab84c; }
    QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QLineEdit:disabled { color: #7d8a82; }
    QComboBox::drop-down { background: transparent; border: 0; width: 22px; }
    QComboBox QAbstractItemView { background: #202824; color: #e3ebe5; border: 1px solid #39463f; selection-background-color: #40532c; }
    QPushButton {
        background: #2b382d; color: #d8e8ad; border: 1px solid #485b37;
        border-radius: 3px; padding: 6px 10px; font-weight: 700;
    }
    QPushButton:hover { background: #35452f; border-color: #667d3d; }
    QPushButton:pressed { background: #263226; }
    QPushButton:checked { background: #40532c; border-color: #9ab84c; color: #eef6d8; }
    QPushButton:disabled { color: #69756e; background: #202622; border-color: #303a34; }
    QPushButton:checked:disabled { color: #a9b98a; background: #2c3825; border-color: #4f6338; }
    #modeButton { min-width: 78px; padding: 7px 12px; border-radius: 0; }
    #modeButton[first="true"] { border-top-left-radius: 4px; border-bottom-left-radius: 4px; }
    #modeButton[last="true"] { border-top-right-radius: 4px; border-bottom-right-radius: 4px; }
    #captureButton { background: #a8473c; color: white; border-color: #d06a5d; padding: 8px 22px; min-width: 150px; font-size: 13px; }
    #captureButton:hover { background: #b9554a; }
    #captureButton[active="true"] { background: #6d2d29; border-color: #f08d7e; }
    #captureButton:disabled { background: #3a2a28; color: #8d7a77; border-color: #4a3431; }
    QCheckBox { spacing: 6px; background: transparent; }
    QCheckBox::indicator { width: 14px; height: 14px; background: #202824; border: 1px solid #536159; border-radius: 2px; }
    QCheckBox::indicator:checked { background: #9ab84c; border: 1px solid #9ab84c; }
    QCheckBox::indicator:disabled { background: #1a1f1c; border-color: #343d38; }
    QSlider::groove:horizontal { height: 3px; background: #38433d; border-radius: 1px; }
    QSlider::sub-page:horizontal { background: #9ab84c; border-radius: 1px; }
    QSlider::sub-page:horizontal:disabled { background: #4a5450; }
    QSlider::handle:horizontal { background: #dce8c5; border: 2px solid #9ab84c; width: 11px; height: 11px; margin: -5px 0; border-radius: 6px; }
    QSlider::handle:horizontal:disabled { background: #59625d; border-color: #4a5450; }
    QScrollArea { background: transparent; border: 0; }
    QScrollBar:vertical { background: transparent; width: 7px; margin: 0; }
    QScrollBar::handle:vertical { background: #46534b; border-radius: 3px; min-height: 24px; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
    QScrollBar:horizontal { background: transparent; height: 7px; margin: 0; }
    QScrollBar::handle:horizontal { background: #46534b; border-radius: 3px; min-width: 24px; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
    QToolTip { color: #e3ebe5; background: #29332d; border: 1px solid #46534b; }
    #status { color: #92a198; padding: 3px 0; background: transparent; }
    #status[error="true"] { color: #f08d7e; }
    #emptyState { color: #91a098; padding: 20px 2px; }
    #debugStats { font-family: monospace; color: #c6e36b; background: #101412; padding: 8px; border: 1px solid #2c3530; }
    #debugLog { background: #101412; border: 1px solid #2c3530; }
)";

QString formatSummary(const NegotiatedFormat &f)
{
    return QStringLiteral("%1  %2×%3  %4 fps")
        .arg(QString::fromStdString(fourccToString(f.fourcc)))
        .arg(f.width)
        .arg(f.height)
        .arg(f.interval.fps(), 0, 'g', 4);
}

QString cleanCardName(const std::string &card)
{
    QString name = QString::fromStdString(card).trimmed();
    const int colon = name.indexOf(':');
    if (colon > 0) {
        const QString head = name.left(colon).trimmed();
        const QString tail = name.mid(colon + 1).trimmed();
        if (!tail.isEmpty() && head.startsWith(tail.left(std::min(tail.size(), head.size()))))
            name = head;
    }
    return name;
}

QString settingsKey(const QString &device)
{
    // Prefer the USB bus path so the format survives /dev/videoN renumbering.
    V4l2Device d;
    std::string err;
    QString id = device;
    if (d.open(device.toStdString(), &err) && !d.info().busInfo.empty())
        id = QString::fromStdString(d.info().busInfo + "|" + d.info().card);
    return QStringLiteral("format/") + QString::fromLatin1(id.toUtf8().toBase64(QByteArray::Base64UrlEncoding));
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    m_engine = new CaptureEngine(this);
    connect(m_engine, &CaptureEngine::frameAvailable, this, &MainWindow::onFrameAvailable);
    connect(m_engine, &CaptureEngine::streamFailed, this, &MainWindow::onStreamFailed);

    buildInterface();
    buildMenus();

    m_debug = new DebugWindow(this);
    m_debug->setStatsProvider([this] { return statsText(); });

    // Hot-plug: rescan when /dev changes (debounced), unless a recording is running.
    m_hotplug = new QTimer(this);
    m_hotplug->setSingleShot(true);
    m_hotplug->setInterval(700);
    connect(m_hotplug, &QTimer::timeout, this, [this] {
        if (!m_recorder)
            scanDevices();
    });
#ifdef __linux__
    auto *watcher = new QFileSystemWatcher({QStringLiteral("/dev")}, this);
    connect(watcher, &QFileSystemWatcher::directoryChanged, m_hotplug, qOverload<>(&QTimer::start));
#endif

    QTimer::singleShot(0, this, &MainWindow::scanDevices);
}

MainWindow::~MainWindow()
{
    m_engine->setSink(nullptr);
    if (m_recorder) {
        m_recorder->requestStop();
        m_recorder->wait();
    }
    m_engine->stop();
}

void MainWindow::buildInterface()
{
    setWindowTitle("KamKontroller");
    setMinimumSize(860, 560);
    resize(1180, 760);
    setStyleSheet(kStyle);

    auto *root = new QWidget(this);
    root->setObjectName("mainPane");
    auto *layout = new QVBoxLayout(root);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(10);

    // Top bar
    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    auto *brand = new QLabel("KAMKONTROLLER", root);
    brand->setObjectName("brand");
    top->addWidget(brand);
    top->addSpacing(12);
    m_devicePicker = new QComboBox(root);
    m_devicePicker->setMinimumWidth(260);
    m_devicePicker->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_devicePicker->setToolTip("Camera");
    top->addWidget(m_devicePicker);
    auto *scan = new QPushButton("Scan", root);
    scan->setToolTip("Look for cameras again (also happens automatically when one is plugged in)");
    top->addWidget(scan);
    m_formatLabel = new QLabel(root);
    m_formatLabel->setObjectName("formatLabel");
    top->addSpacing(8);
    top->addWidget(m_formatLabel);
    top->addStretch();
    m_controlsButton = new QPushButton("Controls", root);
    m_controlsButton->setCheckable(true);
    m_controlsButton->setToolTip("Show camera controls (Ctrl+K)");
    top->addWidget(m_controlsButton);
    auto *debugButton = new QPushButton("Debug", root);
    debugButton->setToolTip("Open the debug console (F12)");
    top->addWidget(debugButton);
    layout->addLayout(top);

    // Stage: preview with the controls panel floating on top of it.
    m_stage = new QWidget(root);
    auto *stageLayout = new QVBoxLayout(m_stage);
    stageLayout->setContentsMargins(0, 0, 0, 0);
    m_preview = new PreviewWidget(m_stage);
    m_preview->setMessage("Looking for cameras…");
    stageLayout->addWidget(m_preview);
    m_controls = new ControlsPanel(m_stage); // not in the layout: positioned manually as an overlay
    auto *shadow = new QGraphicsDropShadowEffect(m_controls);
    shadow->setBlurRadius(28);
    shadow->setOffset(0, 4);
    shadow->setColor(QColor(0, 0, 0, 170));
    m_controls->setGraphicsEffect(shadow);
    m_controls->hide();
    m_stage->installEventFilter(this);
    layout->addWidget(m_stage, 1);

    // Bottom bar
    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(0);
    m_modeGroup = new QButtonGroup(this);
    const QStringList modes {"Video", "Photo", "Timelapse"};
    for (int i = 0; i < modes.size(); ++i) {
        auto *b = new QPushButton(modes[i], root);
        b->setObjectName("modeButton");
        b->setCheckable(true);
        b->setProperty("first", i == 0);
        b->setProperty("last", i == modes.size() - 1);
        m_modeGroup->addButton(b, i);
        bottom->addWidget(b);
    }
    bottom->addSpacing(14);
    m_captureButton = new QPushButton(root);
    m_captureButton->setObjectName("captureButton");
    m_captureButton->setToolTip("Space");
    bottom->addWidget(m_captureButton);
    bottom->addSpacing(12);

    m_intervalBox = new QWidget(root);
    m_intervalBox->setObjectName("intervalBox");
    auto *ib = new QHBoxLayout(m_intervalBox);
    ib->setContentsMargins(0, 0, 0, 0);
    ib->setSpacing(6);
    ib->addWidget(new QLabel("One frame every", m_intervalBox));
    m_interval = new QDoubleSpinBox(m_intervalBox);
    m_interval->setRange(0.1, 3600);
    m_interval->setDecimals(1);
    m_interval->setSuffix(" s");
    m_interval->setMinimumWidth(84);
    m_interval->setToolTip("Timelapse capture interval. Output plays at 24 fps.");
    ib->addWidget(m_interval);
    bottom->addWidget(m_intervalBox);

    m_status = new QLabel("Ready", root);
    m_status->setObjectName("status");
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // never push the layout
    bottom->addWidget(m_status, 1);
    bottom->addSpacing(10);
    auto *folder = new QPushButton("Open folder", root);
    folder->setToolTip("Open the folder where captures are saved");
    bottom->addWidget(folder);
    layout->addLayout(bottom);
    setCentralWidget(root);

    QSettings settings;
    m_interval->setValue(settings.value("timelapse/interval", 1.0).toDouble());
    const int savedMode = std::clamp(settings.value("ui/mode", 0).toInt(), 0, 2);
    m_modeGroup->button(savedMode)->setChecked(true);

    m_tick = new QTimer(this);
    m_tick->setInterval(250);
    connect(m_tick, &QTimer::timeout, this, &MainWindow::tick);

    connect(scan, &QPushButton::clicked, this, &MainWindow::scanDevices);
    connect(m_devicePicker, &QComboBox::currentIndexChanged, this, &MainWindow::selectDevice);
    connect(m_controlsButton, &QPushButton::toggled, this, &MainWindow::setControlsVisible);
    connect(m_controls, &ControlsPanel::closeRequested, this, [this] { setControlsVisible(false); });
    connect(m_controls, &ControlsPanel::statusMessage, this, &MainWindow::setStatus);
    connect(m_controls, &ControlsPanel::formatRequested, this, &MainWindow::changeFormat);
    connect(debugButton, &QPushButton::clicked, this, &MainWindow::showDebugWindow);
    connect(m_modeGroup, &QButtonGroup::idToggled, this, [this](int, bool checked) {
        if (checked)
            onModeChanged();
    });
    connect(m_captureButton, &QPushButton::clicked, this, &MainWindow::onCaptureClicked);
    connect(m_interval, &QDoubleSpinBox::valueChanged, this, [](double v) { QSettings().setValue("timelapse/interval", v); });
    connect(folder, &QPushButton::clicked, this, &MainWindow::openOutputFolder);

    auto *space = new QShortcut(QKeySequence(Qt::Key_Space), this);
    space->setContext(Qt::WindowShortcut);
    connect(space, &QShortcut::activated, this, [this] {
        if (m_captureButton->isEnabled())
            onCaptureClicked();
    });
    onModeChanged();
}

void MainWindow::buildMenus()
{
    auto *file = menuBar()->addMenu("&File");
    file->addAction("Open captures folder", this, &MainWindow::openOutputFolder);
    file->addSeparator();
    file->addAction("Quit", QKeySequence::Quit, this, &QWidget::close);

    auto *view = menuBar()->addMenu("&View");
    auto *controls = view->addAction("Camera controls");
    controls->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    connect(controls, &QAction::triggered, this, [this] { setControlsVisible(!m_controls->isVisible()); });
    auto *debug = view->addAction("Debug console");
    debug->setShortcuts({QKeySequence(Qt::Key_F12), QKeySequence(Qt::CTRL | Qt::Key_D)});
    connect(debug, &QAction::triggered, this, &MainWindow::showDebugWindow);
    m_overlayAction = view->addAction("Stream statistics overlay");
    m_overlayAction->setCheckable(true);
    m_overlayAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    connect(m_overlayAction, &QAction::toggled, this, [this](bool on) {
        if (!on)
            m_preview->setOverlayText({});
        QSettings().setValue("ui/statsOverlay", on);
    });

    auto *settings = menuBar()->addMenu("&Settings");
    settings->addAction("Default save location…", this, &MainWindow::chooseDefaultLocation);
    auto *codec = settings->addMenu("Video codec");
    auto *group = new QActionGroup(this);
    m_codecH264 = codec->addAction("H.264 (small files)");
    m_codecMjpeg = codec->addAction("MJPEG (lowest CPU, large files)");
    for (QAction *a : {m_codecH264, m_codecMjpeg}) {
        a->setCheckable(true);
        group->addAction(a);
    }
    if (!h264Available()) {
        m_codecH264->setEnabled(false);
        m_codecH264->setText("H.264 (not available in this build)");
    }
    const QString saved = QSettings().value("capture/codec", h264Available() ? "h264" : "mjpeg").toString();
    (saved == "h264" && h264Available() ? m_codecH264 : m_codecMjpeg)->setChecked(true);
    connect(group, &QActionGroup::triggered, this, [this](QAction *a) {
        QSettings().setValue("capture/codec", a == m_codecH264 ? "h264" : "mjpeg");
        setStatus(QStringLiteral("Video codec: %1").arg(codecName(videoCodec())));
    });

    m_overlayAction->setChecked(QSettings().value("ui/statsOverlay", false).toBool());
}

// ---------------------------------------------------------------------------------------------
// Devices and streaming

void MainWindow::scanDevices()
{
    const auto devices = enumerateDevices();
    const QString previous = m_devicePicker->currentData().toString();
    QStringList paths;
    for (const auto &d : devices)
        paths << QString::fromStdString(d.path);
    QStringList existing;
    for (int i = 0; i < m_devicePicker->count(); ++i)
        existing << m_devicePicker->itemData(i).toString();
    if (paths == existing && m_engine->isRunning())
        return; // nothing changed (hot-plug event for an unrelated node)

    qCInfo(lcUi, "found %lld camera(s)", qlonglong(devices.size()));
    m_devicePicker->blockSignals(true);
    m_devicePicker->clear();
    for (const auto &d : devices)
        m_devicePicker->addItem(QStringLiteral("%1  (%2)").arg(cleanCardName(d.card), QString::fromStdString(d.path)),
                                QString::fromStdString(d.path));
    int index = m_devicePicker->findData(previous);
    if (index < 0)
        index = m_devicePicker->findData(QSettings().value("device/last").toString());
    if (index < 0 && m_devicePicker->count() > 0)
        index = 0;
    m_devicePicker->setCurrentIndex(index);
    m_devicePicker->blockSignals(false);

    if (devices.empty()) {
        m_engine->stop();
        m_currentDevice.clear();
        m_controls->setDevice({});
        m_controls->setFormats({}, {});
        m_formatLabel->clear();
        m_preview->clearFrame("No camera found.\nConnect a camera or grant camera permission.");
#ifdef __linux__
        setStatus("No V4L2 capture devices found");
#else
        setStatus("No cameras found");
#endif
        return;
    }
    if (m_devicePicker->currentData().toString() != m_currentDevice || !m_engine->isRunning())
        selectDevice(index);
}

void MainWindow::selectDevice(int index)
{
    if (index < 0 || m_recorder)
        return;
    const QString path = m_devicePicker->itemData(index).toString();
    m_currentDevice = path;
    QSettings().setValue("device/last", path);

    QElapsedTimer timer;
    timer.start();
#ifdef __linux__
    V4l2Device probe;
    std::string error;
    if (!probe.open(path.toStdString(), &error)) {
        m_engine->stop();
        m_preview->clearFrame(QString::fromStdString(error));
        setStatus(QString::fromStdString(error), true);
        return;
    }
    m_formats = probe.enumerateFormats();
    probe.close();
    qCDebug(lcUi, "enumerated formats in %lld ms", timer.restart());
    m_controls->setDevice(path);
    qCDebug(lcUi, "loaded controls in %lld ms", timer.restart());
#else
    m_formats.clear();
    m_controls->setDevice(QString());
#endif
    const StreamRequest request = preferredRequest(path, m_formats);
    qCDebug(lcUi, "chose format in %lld ms", timer.restart());
    startStream(request);
    qCDebug(lcUi, "stream started in %lld ms", timer.restart());
}

StreamRequest MainWindow::preferredRequest(const QString &device, const std::vector<PixelFormat> &formats) const
{
    StreamRequest req;
    req.device = device.toStdString();
#ifndef __linux__
    req.fourcc = V4L2_PIX_FMT_MJPEG;
    req.width = 1280;
    req.height = 720;
    req.interval = {1, 30};
#endif
    const QStringList saved = QSettings().value(settingsKey(device)).toString().split(':');
    if (saved.size() == 5) {
        req.fourcc = saved[0].toUInt();
        req.width = saved[1].toUInt();
        req.height = saved[2].toUInt();
        req.interval = {saved[3].toUInt(), saved[4].toUInt()};
        for (const auto &f : formats)
            if (f.fourcc == req.fourcc && f.supported)
                return req;
    }
    // Default: the largest resolution that still does >= 24 fps; prefer compressed (MJPEG) on
    // ties because it needs far less USB bandwidth.
    double bestScore = -1;
    for (const auto &f : formats) {
        if (!f.supported)
            continue;
        for (const auto &s : f.sizes) {
            const Fraction iv = s.intervals.empty() ? Fraction {} : s.intervals.front();
            const double fps = iv.fps();
            double score = double(s.width) * s.height * (fps >= 24 ? 1.0 : 0.25) + (f.compressed ? 1 : 0);
            if (score > bestScore) {
                bestScore = score;
                req.fourcc = f.fourcc;
                req.width = s.width;
                req.height = s.height;
                req.interval = iv;
            }
        }
    }
    return req;
}

void MainWindow::startStream(const StreamRequest &request)
{
    if (request.fourcc == 0) {
        m_engine->stop();
        m_preview->clearFrame("This camera offers no pixel format KamKontroller can decode.");
        setStatus("Unsupported camera format", true);
        return;
    }
    m_preview->setMessage("Starting camera…");
    std::string error;
    if (!m_engine->start(request, &error)) {
        qCWarning(lcCapture, "cannot start %s: %s", request.device.c_str(), error.c_str());
        m_preview->clearFrame(QStringLiteral("Could not start the camera:\n%1").arg(QString::fromStdString(error)));
        setStatus(QString::fromStdString(error), true);
        m_formatLabel->clear();
        return;
    }
    const NegotiatedFormat fmt = m_engine->format();
    m_controls->setFormats(m_formats, fmt);
    m_formatLabel->setText(formatSummary(fmt));
    setStatus(QStringLiteral("Live: %1").arg(formatSummary(fmt)));
}

void MainWindow::changeFormat(uint32_t fourcc, uint32_t width, uint32_t height, Fraction interval)
{
    if (m_recorder || m_currentDevice.isEmpty())
        return;
    const NegotiatedFormat cur = m_engine->format();
    if (m_engine->isRunning() && cur.fourcc == fourcc && cur.width == width && cur.height == height
        && cur.interval.num == interval.num && cur.interval.den == interval.den)
        return;
    QSettings().setValue(settingsKey(m_currentDevice),
                         QStringLiteral("%1:%2:%3:%4:%5").arg(fourcc).arg(width).arg(height).arg(interval.num).arg(interval.den));
    qCInfo(lcUi, "format change requested: %s %ux%u @ %.2f", fourccToString(fourcc).c_str(), width, height, interval.fps());
    startStream({m_currentDevice.toStdString(), fourcc, width, height, interval});
}

void MainWindow::onFrameAvailable()
{
    FramePtr frame = m_engine->takeLatestFrame();
    if (!frame)
        return;
    m_preview->setFrame(std::move(frame));
}

void MainWindow::onStreamFailed(const QString &message)
{
    m_engine->stop();
    m_controls->setDevice({}); // its fd belongs to the dead device as well
    m_devicePicker->clear();   // forces the rescan to reselect even if the path is reused
    if (m_recorder)
        stopRecording();
    m_preview->clearFrame(QStringLiteral("Camera stopped: %1").arg(message));
    setStatus(QStringLiteral("Camera stopped: %1").arg(message), true);
    m_hotplug->start(); // the device may have been unplugged; rescan shortly
}

// ---------------------------------------------------------------------------------------------
// Capture

MainWindow::Mode MainWindow::mode() const
{
    return Mode(std::max(0, m_modeGroup->checkedId()));
}

void MainWindow::onModeChanged()
{
    QSettings().setValue("ui/mode", int(mode()));
    m_intervalBox->setVisible(mode() == Mode::Timelapse);
    updateRecordingUi();
}

void MainWindow::onCaptureClicked()
{
    if (m_recorder) {
        stopRecording();
        return;
    }
    switch (mode()) {
    case Mode::Video: startRecording(false); break;
    case Mode::Timelapse: startRecording(true); break;
    case Mode::Photo: capturePhoto(); break;
    }
}

Codec MainWindow::videoCodec() const
{
    return (m_codecH264 && m_codecH264->isChecked() && h264Available()) ? Codec::H264 : Codec::MJPEG;
}

void MainWindow::startRecording(bool timelapse)
{
    if (!m_engine->isRunning()) {
        setStatus("Start a camera before recording", true);
        return;
    }
    QString error;
    const QString path = nextOutputPath(timelapse ? "timelapse" : "videos", "mkv", &error);
    if (path.isEmpty()) {
        setStatus(error, true);
        return;
    }
    const NegotiatedFormat fmt = m_engine->format();
    FramePtr latest = m_engine->peekLatestFrame();
    RecordingConfig cfg;
    cfg.mode = timelapse ? RecordingConfig::Mode::Timelapse : RecordingConfig::Mode::Video;
    cfg.codec = videoCodec();
    cfg.path = path.toStdString();
    cfg.sourceFourcc = fmt.fourcc;
    // For MJPEG sources the decoded size is authoritative.
    cfg.width = latest ? latest->rgb.width() : int(fmt.width);
    cfg.height = latest ? latest->rgb.height() : int(fmt.height);
    const double measured = m_engine->stats().fps;
    cfg.inputFps = fmt.interval.fps() > 0 ? fmt.interval.fps() : (measured > 0 ? measured : 30);
    cfg.quality = cfg.codec == Codec::H264 ? 21 : 88;
    cfg.timelapseIntervalSec = m_interval->value();
    cfg.timelapseOutputFps = 24;

    // The recorder is a QObject owned by the GUI thread, but the capture thread can hold the last
    // reference; deleteLater() makes the destructor always run on the GUI thread, after any
    // signal emission in progress has returned.
    std::shared_ptr<Recorder> recorder(new Recorder, [](Recorder *r) { r->deleteLater(); });
    std::string err;
    if (!recorder->start(cfg, &err)) {
        setStatus(QStringLiteral("Could not start recording: %1").arg(QString::fromStdString(err)), true);
        return;
    }
    connect(recorder.get(), &Recorder::finished, this, &MainWindow::onRecordingFinished);
    m_recorder = recorder;
    m_stopping = false;
    m_engine->setSink(recorder);
    m_recordingStarted = QDateTime::currentDateTime();
    m_tick->start();
    updateRecordingUi();
    setStatus(QStringLiteral("Recording to %1").arg(QFileInfo(path).fileName()));
    m_status->setToolTip(QDir::toNativeSeparators(path));
}

void MainWindow::stopRecording()
{
    if (!m_recorder || m_stopping)
        return;
    m_stopping = true;
    m_engine->setSink(nullptr);
    m_recorder->requestStop();
    updateRecordingUi();
    setStatus("Finishing file…");
}

void MainWindow::onRecordingFinished(bool ok, const QString &message)
{
    if (!m_recorder)
        return;
    m_engine->setSink(nullptr);
    m_recorder->wait();
    const RecorderStats s = m_recorder->stats();
    m_recorder.reset();
    m_stopping = false;
    m_tick->stop();
    updateRecordingUi();
    if (!m_engine->isRunning())
        m_hotplug->start(); // the stream died during the recording: look for the camera again
    if (ok)
        setStatus(QStringLiteral("Saved %1  (%2 frames, %3 MB)")
                      .arg(QFileInfo(message).fileName())
                      .arg(s.framesWritten)
                      .arg(s.bytesWritten / 1048576.0, 0, 'f', 1));
    else
        setStatus(QStringLiteral("Recording failed: %1").arg(message), true);
}

void MainWindow::capturePhoto()
{
    FramePtr frame = m_engine->peekLatestFrame();
    if (!frame) {
        setStatus("No camera image to capture yet", true);
        return;
    }
    QString error;
    const QString path = nextOutputPath("pictures", "jpg", &error);
    if (path.isEmpty()) {
        setStatus(error, true);
        return;
    }
    m_preview->flash();
    // Encode and write off the UI thread; the preview never pauses.
    QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, frame, path] {
        std::vector<uint8_t> jpeg;
        std::string err;
        bool ok = encodeJpeg(frame->rgb, 95, &jpeg, &err);
        if (ok) {
            QSaveFile file(path);
            ok = file.open(QIODevice::WriteOnly)
                && file.write(reinterpret_cast<const char *>(jpeg.data()), qint64(jpeg.size())) == qint64(jpeg.size())
                && file.commit();
            if (!ok)
                err = file.errorString().toStdString();
        }
        if (ok)
            qCInfo(lcRecord, "photo saved: %s (%zu bytes)", qPrintable(path), jpeg.size());
        else
            qCWarning(lcRecord, "photo failed: %s", err.c_str());
        QMetaObject::invokeMethod(qApp, [self, ok, path, err] {
            if (self)
                self->setStatus(ok ? QStringLiteral("Saved %1").arg(QFileInfo(path).fileName())
                                   : QStringLiteral("Could not save photo: %1").arg(QString::fromStdString(err)),
                                !ok);
        });
    });
}

void MainWindow::updateRecordingUi()
{
    const bool active = m_recorder != nullptr;
    const bool timelapse = active ? m_recorder->config().mode == RecordingConfig::Mode::Timelapse
                                  : mode() == Mode::Timelapse;
    QString text;
    if (m_stopping)
        text = "Finishing…";
    else if (active)
        text = timelapse ? "Stop timelapse" : "Stop recording";
    else if (mode() == Mode::Photo)
        text = "Take photo";
    else
        text = timelapse ? "Start timelapse" : "Start recording";
    m_captureButton->setText(text);
    m_captureButton->setEnabled(!m_stopping);
    m_captureButton->setProperty("active", active);
    m_captureButton->style()->unpolish(m_captureButton);
    m_captureButton->style()->polish(m_captureButton);

    for (QAbstractButton *b : m_modeGroup->buttons())
        b->setEnabled(!active);
    m_interval->setEnabled(!active);
    m_devicePicker->setEnabled(!active);
    m_controls->setFormatLocked(active, active ? "Stream format is locked while recording." : QString());
    m_preview->setRecording(active, timelapse ? "TIMELAPSE" : "REC");
    if (active)
        tick();
}

void MainWindow::tick()
{
    if (m_recorder && m_recordingStarted.isValid()) {
        const qint64 secs = m_recordingStarted.secsTo(QDateTime::currentDateTime());
        QString text = QStringLiteral("%1:%2:%3")
                           .arg(secs / 3600, 2, 10, QChar('0'))
                           .arg((secs / 60) % 60, 2, 10, QChar('0'))
                           .arg(secs % 60, 2, 10, QChar('0'));
        if (m_recorder->config().mode == RecordingConfig::Mode::Timelapse) {
            const RecorderStats s = m_recorder->stats();
            text += QStringLiteral("  ·  %1 frames").arg(s.framesIn - s.framesDropped);
        }
        m_preview->setElapsed(text);
    }
    if (m_overlayAction->isChecked())
        m_preview->setOverlayText(statsText());
}

QString MainWindow::statsText() const
{
    if (!m_engine->isRunning())
        return QStringLiteral("No stream");
    const CaptureStats c = m_engine->stats();
    QString text = QStringLiteral("%1  %2\ncapture %3 fps  frames %4  driver drops %5  corrupt %6  convert %7 ms")
                       .arg(QString::fromStdString(m_engine->devicePath()), formatSummary(m_engine->format()))
                       .arg(c.fps, 0, 'f', 1)
                       .arg(c.frames)
                       .arg(c.droppedByDriver)
                       .arg(c.corrupt)
                       .arg(c.convertMs, 0, 'f', 2);
    if (m_recorder) {
        const RecorderStats r = m_recorder->stats();
        text += QStringLiteral("\nrecord %1  written %2  dropped %3  skipped %7  queue %4  encode %5 ms  %6 MB")
                    .arg(QString::fromLatin1(codecName(m_recorder->config().codec)))
                    .arg(r.framesWritten)
                    .arg(r.framesDropped)
                    .arg(r.queueDepth)
                    .arg(r.encodeMs, 0, 'f', 2)
                    .arg(r.bytesWritten / 1048576.0, 0, 'f', 1)
                    .arg(r.framesSkipped);
    }
    return text;
}

// ---------------------------------------------------------------------------------------------
// Panel, windows, files

void MainWindow::setControlsVisible(bool visible)
{
    if (visible) {
        positionControlsPanel();
        m_controls->show();
        m_controls->raise(); // always on top of the preview
        m_controls->setFocus();
    } else {
        m_controls->hide();
    }
    if (m_controlsButton->isChecked() != visible) {
        QSignalBlocker block(m_controlsButton);
        m_controlsButton->setChecked(visible);
    }
}

void MainWindow::positionControlsPanel()
{
    const int margin = 12;
    const int w = std::clamp(m_stage->width() * 2 / 5, 380, 520);
    m_controls->setGeometry(m_stage->width() - w - margin, margin, std::min(w, m_stage->width() - 2 * margin),
                            m_stage->height() - 2 * margin);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_stage && event->type() == QEvent::Resize && m_controls->isVisible())
        positionControlsPanel();
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::showDebugWindow()
{
    m_debug->show();
    m_debug->raise();
    m_debug->activateWindow();
}

void MainWindow::setStatus(const QString &message, bool isError)
{
    m_status->setText(message);
    m_status->setToolTip(message); // callers may override with a fuller tooltip
    m_status->setProperty("error", isError);
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    if (isError)
        qCWarning(lcUi, "%s", qPrintable(message));
    else
        qCDebug(lcUi, "status: %s", qPrintable(message));
}

QString MainWindow::outputDirectory(const QString &category, QString *error) const
{
    const QString configured = QSettings().value("capture/defaultLocation").toString();
    const QString directory = configured.isEmpty() ? QDir::home().filePath("kamkontroller/" + category) : configured;
    if (!QDir().mkpath(directory)) {
        if (error)
            *error = "Could not create output directory: " + directory;
        return {};
    }
    if (!QFileInfo(directory).isWritable()) {
        if (error)
            *error = "Output directory is not writable: " + directory;
        return {};
    }
    return QDir::cleanPath(directory);
}

QString MainWindow::nextOutputPath(const QString &category, const QString &extension, QString *error) const
{
    const QString directory = outputDirectory(category, error);
    if (directory.isEmpty())
        return {};
    const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss");
    QString path = QDir(directory).filePath(QStringLiteral("kamkontroller_%1.%2").arg(stamp, extension));
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QDir(directory).filePath(QStringLiteral("kamkontroller_%1_%2.%3").arg(stamp).arg(n).arg(extension));
    return path;
}

void MainWindow::chooseDefaultLocation()
{
    QSettings settings;
    const QString configured = settings.value("capture/defaultLocation").toString();
    const QString selected = QFileDialog::getExistingDirectory(
        this, "Choose default save location", configured.isEmpty() ? QDir::home().filePath("kamkontroller") : configured,
        QFileDialog::ShowDirsOnly);
    if (selected.isEmpty())
        return;
    settings.setValue("capture/defaultLocation", QDir::cleanPath(selected));
    setStatus("Captures will be saved to " + QDir::cleanPath(selected));
}

void MainWindow::openOutputFolder()
{
    const QString category = mode() == Mode::Photo ? "pictures" : (mode() == Mode::Timelapse ? "timelapse" : "videos");
    QString error;
    const QString dir = outputDirectory(category, &error);
    if (dir.isEmpty()) {
        setStatus(error, true);
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_recorder) {
        // Finalise the file synchronously so it is never left without an index/duration.
        qCInfo(lcRecord, "window closing: finalising active recording");
        setStatus("Finishing recording…");
        m_captureButton->setEnabled(false);
        QApplication::setOverrideCursor(Qt::WaitCursor);
        repaint();
        m_engine->setSink(nullptr);
        m_recorder->requestStop();
        m_recorder->wait();
        disconnect(m_recorder.get(), nullptr, this, nullptr);
        m_recorder.reset();
        QApplication::restoreOverrideCursor();
    }
    m_engine->stop();
    m_debug->close();
    event->accept();
}
