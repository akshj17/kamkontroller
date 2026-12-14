#include "controlspanel.h"

#include "core/log.h"
#include "core/platform_fourcc.h"
#ifdef __linux__
#include <QSocketNotifier>
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <limits>

using kam::Control;

namespace {

QLabel *sectionLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text.toUpper(), parent);
    label->setObjectName("eyebrow");
    label->setContentsMargins(0, 10, 0, 4);
    return label;
}

QString formatLabel(const kam::PixelFormat &f)
{
    QString text = QString::fromStdString(kam::fourccToString(f.fourcc));
    if (!f.description.empty())
        text += QStringLiteral("  (%1)").arg(QString::fromStdString(f.description));
    return text;
}

bool fitsInt(const Control &c)
{
    return c.minimum >= std::numeric_limits<int>::min() && c.maximum <= std::numeric_limits<int>::max()
        && c.minimum <= c.maximum;
}

} // namespace

ControlsPanel::ControlsPanel(QWidget *parent)
    : QFrame(parent)
{
    setObjectName("overlayPanel");
    setFocusPolicy(Qt::StrongFocus);
    // Clicks on the panel's background must not fall through to the preview underneath.
    setAttribute(Qt::WA_NoMousePropagation);
    setAutoFillBackground(true);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 10, 12);
    layout->setSpacing(6);

    auto *header = new QHBoxLayout;
    auto *title = new QLabel("Camera controls", this);
    title->setObjectName("pageTitle");
    header->addWidget(title);
    header->addStretch();
    auto *reset = new QPushButton("Reset defaults", this);
    reset->setToolTip("Restore every writable control to the default reported by the driver");
    header->addWidget(reset);
    auto *close = new QPushButton("Close", this);
    close->setToolTip("Close (Esc)");
    header->addWidget(close);
    layout->addLayout(header);
    connect(reset, &QPushButton::clicked, this, &ControlsPanel::resetToDefaults);
    connect(close, &QPushButton::clicked, this, &ControlsPanel::closeRequested);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget;
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 8, 0);
    contentLayout->setSpacing(0);

    // Stream format
    contentLayout->addWidget(sectionLabel("Stream format", content));
    auto *formatGrid = new QWidget(content);
    auto *fg = new QHBoxLayout(formatGrid);
    fg->setContentsMargins(0, 2, 0, 2);
    fg->setSpacing(6);
    m_formatBox = new QComboBox(formatGrid);
    m_sizeBox = new QComboBox(formatGrid);
    m_rateBox = new QComboBox(formatGrid);
    m_formatBox->setToolTip("Pixel format delivered by the camera. MJPEG allows higher resolutions over USB 2.");
    m_sizeBox->setToolTip("Capture resolution");
    m_rateBox->setToolTip("Frame rate requested from the camera");
    fg->addWidget(m_formatBox, 3);
    fg->addWidget(m_sizeBox, 2);
    fg->addWidget(m_rateBox, 1);
    contentLayout->addWidget(formatGrid);
    m_formatNote = new QLabel(content);
    m_formatNote->setObjectName("hint");
    m_formatNote->setWordWrap(true);
    m_formatNote->hide();
    contentLayout->addWidget(m_formatNote);

    connect(m_formatBox, &QComboBox::currentIndexChanged, this, [this] {
        if (m_updatingFormats)
            return;
        fillSizes();
        emitFormatRequest();
    });
    connect(m_sizeBox, &QComboBox::currentIndexChanged, this, [this] {
        if (m_updatingFormats)
            return;
        fillRates();
        emitFormatRequest();
    });
    connect(m_rateBox, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_updatingFormats)
            emitFormatRequest();
    });

    m_controlHost = new QWidget(content);
    m_controlLayout = new QVBoxLayout(m_controlHost);
    m_controlLayout->setContentsMargins(0, 0, 0, 0);
    m_controlLayout->setSpacing(0);
    contentLayout->addWidget(m_controlHost);
    contentLayout->addStretch();
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);

    rebuildControls();
}

ControlsPanel::~ControlsPanel() = default;

void ControlsPanel::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit closeRequested();
        return;
    }
    QFrame::keyPressEvent(event);
}

void ControlsPanel::setDevice(const QString &path)
{
    delete m_notifier;
    m_notifier = nullptr;
    m_device.reset();
    if (!path.isEmpty()) {
        auto device = std::make_unique<kam::V4l2Device>();
        std::string error;
        if (device->open(path.toStdString(), &error)) {
            m_device = std::move(device);
            if (m_device->subscribeControlEvents()) {
                m_notifier = new QSocketNotifier(m_device->fd(), QSocketNotifier::Exception, this);
                connect(m_notifier, &QSocketNotifier::activated, this, &ControlsPanel::onControlEvents);
            } else {
                qCDebug(lcControls, "driver does not support control events; values refresh after each change");
            }
        } else {
            qCWarning(lcControls, "cannot open %s for controls: %s", qPrintable(path), error.c_str());
            emit statusMessage(QString::fromStdString(error), true);
        }
    }
    rebuildControls();
}

void ControlsPanel::setFormats(const std::vector<kam::PixelFormat> &formats, const kam::NegotiatedFormat &current)
{
    m_formats = formats;
    m_updatingFormats = true;
    m_formatBox->clear();
    for (size_t i = 0; i < formats.size(); ++i) {
        if (!formats[i].supported || formats[i].sizes.empty())
            continue;
        m_formatBox->addItem(formatLabel(formats[i]), int(i));
        if (formats[i].fourcc == current.fourcc)
            m_formatBox->setCurrentIndex(m_formatBox->count() - 1);
    }
    fillSizes();
    for (int i = 0; i < m_sizeBox->count(); ++i) {
        const QSize s = m_sizeBox->itemData(i).toSize();
        if (uint32_t(s.width()) == current.width && uint32_t(s.height()) == current.height)
            m_sizeBox->setCurrentIndex(i);
    }
    fillRates();
    double best = 1e9;
    for (int i = 0; i < m_rateBox->count(); ++i) {
        const QPoint frac = m_rateBox->itemData(i).toPoint();
        const double fps = frac.x() ? double(frac.y()) / frac.x() : 0;
        const double diff = std::abs(fps - current.interval.fps());
        if (diff < best) {
            best = diff;
            m_rateBox->setCurrentIndex(i);
        }
    }
    m_updatingFormats = false;
}

void ControlsPanel::setFormatLocked(bool locked, const QString &reason)
{
    m_formatBox->setEnabled(!locked);
    m_sizeBox->setEnabled(!locked);
    m_rateBox->setEnabled(!locked);
    m_formatNote->setText(reason);
    m_formatNote->setVisible(locked && !reason.isEmpty());
}

void ControlsPanel::fillSizes()
{
    const bool wasUpdating = m_updatingFormats;
    m_updatingFormats = true;
    const QSize previous = m_sizeBox->currentData().toSize();
    m_sizeBox->clear();
    const int fi = m_formatBox->currentData().toInt();
    if (fi >= 0 && size_t(fi) < m_formats.size() && m_formatBox->count()) {
        for (const auto &s : m_formats[size_t(fi)].sizes)
            m_sizeBox->addItem(QStringLiteral("%1 × %2").arg(s.width).arg(s.height), QSize(int(s.width), int(s.height)));
    }
    const int keep = m_sizeBox->findData(previous);
    if (keep >= 0)
        m_sizeBox->setCurrentIndex(keep);
    fillRates();
    m_updatingFormats = wasUpdating;
}

void ControlsPanel::fillRates()
{
    const bool wasUpdating = m_updatingFormats;
    m_updatingFormats = true;
    const QPoint previous = m_rateBox->currentData().toPoint();
    m_rateBox->clear();
    const int fi = m_formatBox->currentData().toInt();
    const QSize size = m_sizeBox->currentData().toSize();
    if (fi >= 0 && size_t(fi) < m_formats.size()) {
        for (const auto &s : m_formats[size_t(fi)].sizes) {
            if (int(s.width) != size.width() || int(s.height) != size.height())
                continue;
            for (const auto &iv : s.intervals)
                m_rateBox->addItem(QStringLiteral("%1 fps").arg(iv.fps(), 0, 'g', 4), QPoint(int(iv.num), int(iv.den)));
        }
    }
    const int keep = m_rateBox->findData(previous);
    if (keep >= 0)
        m_rateBox->setCurrentIndex(keep);
    m_updatingFormats = wasUpdating;
}

void ControlsPanel::emitFormatRequest()
{
    const int fi = m_formatBox->currentData().toInt();
    if (fi < 0 || size_t(fi) >= m_formats.size() || m_sizeBox->count() == 0)
        return;
    const QSize size = m_sizeBox->currentData().toSize();
    const QPoint rate = m_rateBox->currentData().toPoint();
    emit formatRequested(m_formats[size_t(fi)].fourcc, uint32_t(size.width()), uint32_t(size.height()),
                         kam::Fraction {uint32_t(rate.x()), uint32_t(rate.y())});
}

void ControlsPanel::rebuildControls()
{
    m_bindings.clear();
    while (QLayoutItem *item = m_controlLayout->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    std::vector<Control> controls;
    if (m_device)
        controls = m_device->queryControls();
    if (controls.empty()) {
        auto *empty = new QLabel(m_device ? "This camera does not report any adjustable controls."
                                          : "Connect a camera to see its controls here.",
                                 m_controlHost);
        empty->setObjectName("emptyState");
        empty->setWordWrap(true);
        m_controlLayout->addWidget(empty);
        return;
    }
    qCDebug(lcControls, "%zu controls on %s", controls.size(), m_device->info().path.c_str());

    QString category;
    for (const Control &control : controls) {
        const QString cat = QString::fromStdString(control.category);
        if (cat != category) {
            category = cat;
            m_controlLayout->addWidget(sectionLabel(category, m_controlHost));
        }

        auto *row = new QWidget(m_controlHost);
        row->setObjectName("controlRow");
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 5, 0, 5);
        rowLayout->setSpacing(10);
        auto *name = new QLabel(QString::fromStdString(control.name), row);
        name->setObjectName("controlName");
        name->setFixedWidth(150);
        name->setWordWrap(true);
        rowLayout->addWidget(name);

        Binding binding;
        binding.control = control;
        binding.row = row;
        const uint32_t id = control.id;

        switch (control.type) {
        case V4L2_CTRL_TYPE_BOOLEAN: {
            auto *box = new QCheckBox(row);
            rowLayout->addWidget(box);
            rowLayout->addStretch();
            connect(box, &QCheckBox::toggled, this, [this, id](bool on) { applyControl(id, on ? 1 : 0); });
            binding.update = [box](const Control &c) {
                QSignalBlocker block(box);
                box->setChecked(c.value != 0);
                box->setEnabled(c.writable());
            };
            break;
        }
        case V4L2_CTRL_TYPE_MENU:
        case V4L2_CTRL_TYPE_INTEGER_MENU: {
            auto *combo = new QComboBox(row);
            for (const auto &item : control.menu)
                combo->addItem(QString::fromStdString(item.name), qlonglong(item.index));
            rowLayout->addWidget(combo, 1);
            connect(combo, &QComboBox::activated, this, [this, id, combo](int) {
                applyControl(id, combo->currentData().toLongLong());
            });
            binding.update = [combo](const Control &c) {
                QSignalBlocker block(combo);
                const int i = combo->findData(qlonglong(c.value));
                if (i >= 0)
                    combo->setCurrentIndex(i);
                combo->setEnabled(c.writable());
            };
            break;
        }
        case V4L2_CTRL_TYPE_BUTTON: {
            auto *button = new QPushButton("Run", row);
            rowLayout->addWidget(button);
            rowLayout->addStretch();
            connect(button, &QPushButton::clicked, this, [this, id] { applyControl(id, 1); });
            binding.update = [button](const Control &c) { button->setEnabled(c.writable()); };
            break;
        }
        case V4L2_CTRL_TYPE_INTEGER:
        case V4L2_CTRL_TYPE_INTEGER64:
        case V4L2_CTRL_TYPE_BITMASK:
        default: {
            if ((control.type == V4L2_CTRL_TYPE_INTEGER || control.type == V4L2_CTRL_TYPE_INTEGER64) && fitsInt(control)) {
                auto *spin = new QSpinBox(row);
                spin->setRange(int(control.minimum), int(control.maximum));
                spin->setSingleStep(int(std::min<uint64_t>(control.step, std::numeric_limits<int>::max())));
                spin->setKeyboardTracking(false);
                spin->setFixedWidth(76);
                auto *slider = new QSlider(Qt::Horizontal, row);
                slider->setRange(spin->minimum(), spin->maximum());
                slider->setSingleStep(spin->singleStep());
                slider->setPageStep(std::max<int>(spin->singleStep(), int((control.maximum - control.minimum) / 10)));
                rowLayout->addWidget(slider, 1);
                rowLayout->addWidget(spin);
                // Live updates while dragging, throttled to ~30 Hz: every UVC control write is a
                // USB control transfer, and flooding them makes the driver lag behind.
                auto *throttle = new QTimer(slider);
                throttle->setSingleShot(true);
                throttle->setInterval(33);
                connect(throttle, &QTimer::timeout, this, [this, id, slider] { applyControl(id, slider->value()); });
                connect(slider, &QSlider::valueChanged, this, [spin, throttle](int v) {
                    QSignalBlocker block(spin);
                    spin->setValue(v);
                    if (!throttle->isActive())
                        throttle->start();
                });
                connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, [this, id, slider](int v) {
                    QSignalBlocker block(slider);
                    slider->setValue(v);
                    applyControl(id, v);
                });
                binding.update = [spin, slider](const Control &c) {
                    QSignalBlocker b1(spin), b2(slider);
                    spin->setValue(int(c.value));
                    slider->setValue(int(c.value));
                    spin->setEnabled(c.writable());
                    slider->setEnabled(c.writable());
                };
            } else {
                auto *edit = new QLineEdit(row);
                auto *apply = new QPushButton("Set", row);
                rowLayout->addWidget(edit, 1);
                rowLayout->addWidget(apply);
                auto commit = [this, id, edit] {
                    bool ok = false;
                    const qlonglong v = edit->text().toLongLong(&ok, 0);
                    if (ok)
                        applyControl(id, v);
                    else
                        emit statusMessage("Enter a whole number", true);
                };
                connect(apply, &QPushButton::clicked, this, commit);
                connect(edit, &QLineEdit::returnPressed, this, commit);
                binding.update = [edit, apply](const Control &c) {
                    edit->setText(QString::number(c.value));
                    edit->setEnabled(c.writable());
                    apply->setEnabled(c.writable());
                };
            }
            break;
        }
        }

        QString tip = QStringLiteral("%1\nDefault: %2").arg(QString::fromStdString(control.name)).arg(control.defaultValue);
        if (control.type == V4L2_CTRL_TYPE_INTEGER)
            tip += QStringLiteral("\nRange: %1 … %2, step %3").arg(control.minimum).arg(control.maximum).arg(control.step);
        row->setToolTip(tip);
        if (binding.update)
            binding.update(control);
        m_controlLayout->addWidget(row);
        m_bindings.insert(id, binding);
    }
}

void ControlsPanel::refreshControl(uint32_t id)
{
    auto it = m_bindings.find(id);
    if (it == m_bindings.end() || !m_device)
        return;
    Control fresh;
    if (!m_device->queryControl(id, &fresh))
        return;
    fresh.category = it->control.category;
    fresh.menu = it->control.menu;
    it->control = fresh;
    if (it->update)
        it->update(fresh);
}

void ControlsPanel::applyControl(uint32_t id, int64_t value)
{
    if (!m_device)
        return;
    auto it = m_bindings.find(id);
    const QString name = it != m_bindings.end() ? QString::fromStdString(it->control.name) : QString::number(id, 16);
    std::string error;
    if (!m_device->setControl(id, value, &error)) {
        qCWarning(lcControls, "set %s = %lld failed: %s", qPrintable(name), (long long)value, error.c_str());
        emit statusMessage(QStringLiteral("Could not set %1: %2").arg(name, QString::fromStdString(error)), true);
        refreshControl(id);
        return;
    }
    qCDebug(lcControls, "set %s = %lld", qPrintable(name), (long long)value);
    emit statusMessage(QStringLiteral("%1 set to %2").arg(name).arg(value), false);
    if (!m_notifier) {
        // No event support: dependent controls may have changed, re-read them all.
        for (auto b = m_bindings.begin(); b != m_bindings.end(); ++b)
            refreshControl(b.key());
    }
}

void ControlsPanel::onControlEvents()
{
    if (!m_device)
        return;
    bool gone = false;
    for (uint32_t id : m_device->readControlEvents(&gone))
        refreshControl(id);
    if (gone) {
        // An unplugged device keeps signalling POLLPRI|ERR forever; stop watching it.
        qCInfo(lcControls, "control device disappeared");
        setDevice({});
    }
}

void ControlsPanel::resetToDefaults()
{
    if (!m_device)
        return;
    int changed = 0;
    int failed = 0;
    // Two passes: auto-modes first re-enable/disable their dependants, then the rest succeed.
    for (int pass = 0; pass < 2; ++pass) {
        for (const Control &c : m_device->queryControls()) {
            if (!c.writable() || c.type == V4L2_CTRL_TYPE_BUTTON || c.value == c.defaultValue)
                continue;
            std::string error;
            if (m_device->setControl(c.id, c.defaultValue, &error))
                ++changed;
            else if (pass == 1)
                ++failed;
        }
    }
    for (auto b = m_bindings.begin(); b != m_bindings.end(); ++b)
        refreshControl(b.key());
    qCInfo(lcControls, "reset to defaults: %d changed, %d failed", changed, failed);
    emit statusMessage(failed ? QStringLiteral("Reset %1 controls; %2 could not be changed").arg(changed).arg(failed)
                              : QStringLiteral("Reset %1 controls to their defaults").arg(changed),
                       failed > 0);
}
