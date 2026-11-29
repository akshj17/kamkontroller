#pragma once

#include <QLoggingCategory>
#include <QObject>
#include <QString>

#include <mutex>
#include <vector>

Q_DECLARE_LOGGING_CATEGORY(lcCapture)
Q_DECLARE_LOGGING_CATEGORY(lcRecord)
Q_DECLARE_LOGGING_CATEGORY(lcControls)
Q_DECLARE_LOGGING_CATEGORY(lcUi)

namespace kam {

struct LogEntry
{
    quint64 sequence = 0; // monotonically increasing, lets views de-duplicate
    qint64 msecsSinceStart = 0;
    QtMsgType type = QtDebugMsg;
    QString category;
    QString message;
};

// Process-wide log sink. Installs a Qt message handler that mirrors every message to stderr
// and keeps a bounded in-memory history that the debug window displays. Thread-safe.
class LogBus : public QObject
{
    Q_OBJECT

public:
    static LogBus *instance();
    static void install(bool verbose);

    std::vector<LogEntry> history() const;
    void clear();

signals:
    void entryAdded(const kam::LogEntry &entry); // queued to the GUI thread

private:
    explicit LogBus(QObject *parent = nullptr);
    void append(LogEntry entry);
    static void handler(QtMsgType type, const QMessageLogContext &context, const QString &message);

    mutable std::mutex m_mutex;
    std::vector<LogEntry> m_entries;
    quint64 m_nextSequence = 1;
};

QString logTypeName(QtMsgType type);

} // namespace kam

Q_DECLARE_METATYPE(kam::LogEntry)
