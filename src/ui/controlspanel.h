#pragma once

#include "core/v4l2device.h"

#include <QFrame>
#include <QHash>

#include <functional>
#include <memory>

class QComboBox;
class QLabel;
class QSocketNotifier;
class QVBoxLayout;

// Overlay panel listing the selected camera's stream formats and V4L2 controls.
// Controls are read and written with ioctls on a dedicated non-streaming file descriptor, and
// V4L2_EVENT_CTRL notifications keep the widgets in sync when the driver changes values or
// flags (e.g. enabling "auto exposure" makes "exposure time" inactive).
class ControlsPanel : public QFrame
{
    Q_OBJECT

public:
    explicit ControlsPanel(QWidget *parent = nullptr);
    ~ControlsPanel() override;

    // Opens the device for control access and rebuilds everything. Empty path clears the panel.
    void setDevice(const QString &path);
    // Populates the stream format pickers and selects `current`.
    void setFormats(const std::vector<kam::PixelFormat> &formats, const kam::NegotiatedFormat &current);
    void setFormatLocked(bool locked, const QString &reason = {});
    void resetToDefaults();

signals:
    void formatRequested(uint32_t fourcc, uint32_t width, uint32_t height, kam::Fraction interval);
    void statusMessage(const QString &message, bool isError);
    void closeRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    void rebuildControls();
    void refreshControl(uint32_t id);
    void applyControl(uint32_t id, int64_t value);
    void onControlEvents();
    void fillSizes();
    void fillRates();
    void emitFormatRequest();

    std::unique_ptr<kam::V4l2Device> m_device;
    QSocketNotifier *m_notifier = nullptr;
    QWidget *m_controlHost = nullptr;
    QVBoxLayout *m_controlLayout = nullptr;
    QComboBox *m_formatBox = nullptr;
    QComboBox *m_sizeBox = nullptr;
    QComboBox *m_rateBox = nullptr;
    QLabel *m_formatNote = nullptr;
    std::vector<kam::PixelFormat> m_formats;
    bool m_updatingFormats = false;

    struct Binding
    {
        kam::Control control;
        QWidget *row = nullptr;
        std::function<void(const kam::Control &)> update; // pushes value/flags into widgets
    };
    QHash<uint32_t, Binding> m_bindings;
};
