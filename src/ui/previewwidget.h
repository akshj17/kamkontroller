#pragma once

#include "core/frame.h"

#include <QElapsedTimer>
#include <QWidget>

// Paints the latest camera frame scaled to fit (letterboxed), plus a recording badge and an
// optional diagnostic overlay. Painting directly avoids the per-frame QPixmap scaling that a
// QLabel-based preview needs.
class PreviewWidget : public QWidget
{
    Q_OBJECT

public:
    explicit PreviewWidget(QWidget *parent = nullptr);

    void setFrame(kam::FramePtr frame);
    void clearFrame(const QString &message);
    void setMessage(const QString &message);
    void setRecording(bool recording, const QString &label = {});
    void setElapsed(const QString &text);
    void setOverlayText(const QString &text); // diagnostic text, top-left; empty hides it
    void flash();                              // brief white flash for photo feedback
    QImage currentImage() const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    kam::FramePtr m_frame;
    QString m_message;
    QString m_overlay;
    QString m_recLabel;
    QString m_elapsed;
    bool m_recording = false;
    QElapsedTimer m_flash;
};
