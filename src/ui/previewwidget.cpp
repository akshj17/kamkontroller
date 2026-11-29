#include "previewwidget.h"

#include <QFontInfo>
#include <QPainter>

#include <algorithm>
#include <QPainterPath>
#include <QTimer>

PreviewWidget::PreviewWidget(QWidget *parent)
    : QWidget(parent)
{
    setObjectName("preview");
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(320, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void PreviewWidget::setFrame(kam::FramePtr frame)
{
    m_frame = std::move(frame);
    m_message.clear();
    update();
}

void PreviewWidget::clearFrame(const QString &message)
{
    m_frame.reset();
    m_message = message;
    update();
}

void PreviewWidget::setMessage(const QString &message)
{
    m_message = message;
    update();
}

void PreviewWidget::setRecording(bool recording, const QString &label)
{
    m_recording = recording;
    m_recLabel = label;
    if (!recording)
        m_elapsed.clear();
    update();
}

void PreviewWidget::setElapsed(const QString &text)
{
    m_elapsed = text;
    update();
}

void PreviewWidget::setOverlayText(const QString &text)
{
    m_overlay = text;
    update();
}

void PreviewWidget::flash()
{
    m_flash.start();
    update();
    QTimer::singleShot(180, this, qOverload<>(&QWidget::update));
}

QImage PreviewWidget::currentImage() const
{
    return m_frame ? m_frame->rgb : QImage();
}

void PreviewWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(0x0b, 0x0e, 0x0d));

    if (m_frame && !m_frame->rgb.isNull()) {
        const QImage &img = m_frame->rgb;
        QSize target = img.size().scaled(size(), Qt::KeepAspectRatio);
        const QRect dst(QPoint((width() - target.width()) / 2, (height() - target.height()) / 2), target);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(dst, img);
    }

    if (!m_message.isEmpty()) {
        p.setPen(QColor(0x9a, 0xa8, 0xa0));
        QFont f = font();
        f.setPixelSize(QFontInfo(font()).pixelSize() * 115 / 100);
        p.setFont(f);
        p.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap, m_message);
    }

    p.setRenderHint(QPainter::Antialiasing, true);
    if (m_recording) {
        const QString text = m_elapsed.isEmpty() ? m_recLabel : QStringLiteral("%1  %2").arg(m_recLabel, m_elapsed);
        QFont f = font();
        f.setBold(true);
        f.setPixelSize(QFontInfo(font()).pixelSize() * 110 / 100);
        p.setFont(f);
        const QFontMetrics fm(f);
        const int h = fm.height() + 12;
        const int w = fm.horizontalAdvance(text) + h + 14;
        const QRect badge((width() - w) / 2, 14, w, h);
        QPainterPath path;
        path.addRoundedRect(badge, h / 2.0, h / 2.0);
        p.fillPath(path, QColor(0, 0, 0, 160));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xe5, 0x48, 0x3c));
        const int dot = h / 2 - 2;
        p.drawEllipse(QPoint(badge.left() + h / 2 + 2, badge.center().y() + 1), dot / 2 + 1, dot / 2 + 1);
        p.setPen(QColor(0xf6, 0xe7, 0xe4));
        p.drawText(badge.adjusted(h + 2, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
    }

    if (!m_overlay.isEmpty()) {
        QFont f(QStringLiteral("monospace"));
        f.setStyleHint(QFont::Monospace);
        f.setPixelSize(std::max(9, QFontInfo(font()).pixelSize() * 90 / 100));
        p.setFont(f);
        const QRect bounds = p.fontMetrics().boundingRect(QRect(0, 0, width(), height()), Qt::AlignLeft, m_overlay);
        const QRect box = bounds.translated(12, 12).adjusted(-8, -6, 8, 6);
        p.fillRect(box, QColor(0, 0, 0, 150));
        p.setPen(QColor(0xc6, 0xe3, 0x6b));
        p.drawText(box.adjusted(8, 6, -8, -6), Qt::AlignLeft, m_overlay);
    }

    if (m_flash.isValid() && m_flash.elapsed() < 160) {
        const int alpha = int(200 * (1.0 - m_flash.elapsed() / 160.0));
        p.fillRect(rect(), QColor(255, 255, 255, alpha));
    }
}
