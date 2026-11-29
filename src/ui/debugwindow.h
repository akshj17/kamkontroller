#pragma once

#include "core/log.h"

#include <QDialog>
#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QTimer;

// Live debug console: all log output (capture, recording, controls, UI) with level filtering,
// plus a once-per-second pipeline statistics header supplied by the main window.
class DebugWindow : public QDialog
{
    Q_OBJECT

public:
    explicit DebugWindow(QWidget *parent = nullptr);
    void setStatsProvider(std::function<QString()> provider);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void append(const kam::LogEntry &entry);
    void reload();
    bool accepts(const kam::LogEntry &entry) const;
    QString formatEntry(const kam::LogEntry &entry) const;

    QPlainTextEdit *m_view = nullptr;
    QLabel *m_stats = nullptr;
    QComboBox *m_level = nullptr;
    QCheckBox *m_follow = nullptr;
    QTimer *m_statsTimer = nullptr;
    std::function<QString()> m_statsProvider;
    quint64 m_lastSequence = 0;
};
