#pragma once

#include "core/captureengine.h"
#include "media/recorder.h"

#include <QDateTime>
#include <QMainWindow>

#include <memory>

class ControlsPanel;
class DebugWindow;
class PreviewWidget;
class QAction;
class QButtonGroup;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QTimer;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    void showDebugWindow();
    void setControlsVisible(bool visible);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Mode { Video = 0, Photo = 1, Timelapse = 2 };

    void buildInterface();
    void buildMenus();
    void scanDevices();
    void selectDevice(int index);
    void startStream(const kam::StreamRequest &request);
    void changeFormat(uint32_t fourcc, uint32_t width, uint32_t height, kam::Fraction interval);
    kam::StreamRequest preferredRequest(const QString &device, const std::vector<kam::PixelFormat> &formats) const;
    void onFrameAvailable();
    void onStreamFailed(const QString &message);

    Mode mode() const;
    void onModeChanged();
    void onCaptureClicked();
    void startRecording(bool timelapse);
    void stopRecording();
    void onRecordingFinished(bool ok, const QString &message);
    void capturePhoto();
    void updateRecordingUi();
    void tick();

    void chooseDefaultLocation();
    void openOutputFolder();
    QString outputDirectory(const QString &category, QString *error = nullptr) const;
    QString nextOutputPath(const QString &category, const QString &extension, QString *error = nullptr) const;
    kam::Codec videoCodec() const;
    void setStatus(const QString &message, bool isError = false);
    void positionControlsPanel();
    QString statsText() const;

    kam::CaptureEngine *m_engine = nullptr;
    std::shared_ptr<kam::Recorder> m_recorder;
    bool m_stopping = false;
    QDateTime m_recordingStarted;
    QString m_currentDevice;
    std::vector<kam::PixelFormat> m_formats;

    QWidget *m_stage = nullptr;
    PreviewWidget *m_preview = nullptr;
    ControlsPanel *m_controls = nullptr;
    DebugWindow *m_debug = nullptr;
    QComboBox *m_devicePicker = nullptr;
    QLabel *m_formatLabel = nullptr;
    QPushButton *m_controlsButton = nullptr;
    QButtonGroup *m_modeGroup = nullptr;
    QPushButton *m_captureButton = nullptr;
    QWidget *m_intervalBox = nullptr;
    QDoubleSpinBox *m_interval = nullptr;
    QLabel *m_status = nullptr;
    QTimer *m_tick = nullptr;
    QTimer *m_hotplug = nullptr;
    QAction *m_overlayAction = nullptr;
    QAction *m_codecH264 = nullptr;
    QAction *m_codecMjpeg = nullptr;
};
