#include "log.h"

#include <QElapsedTimer>
#include <QMetaObject>

#include <cstdio>

Q_LOGGING_CATEGORY(lcCapture, "kam.capture")
Q_LOGGING_CATEGORY(lcRecord, "kam.record")
Q_LOGGING_CATEGORY(lcControls, "kam.controls")
Q_LOGGING_CATEGORY(lcUi, "kam.ui")

namespace kam {
namespace {
constexpr size_t kMaxEntries = 5000;
QElapsedTimer &clock()
{
    static QElapsedTimer timer;
    return timer;
}
} // namespace

QString logTypeName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg: return QStringLiteral("DEBUG");
    case QtInfoMsg: return QStringLiteral("INFO");
    case QtWarningMsg: return QStringLiteral("WARN");
    case QtCriticalMsg: return QStringLiteral("ERROR");
    case QtFatalMsg: return QStringLiteral("FATAL");
    }
    return QStringLiteral("?");
}

LogBus::LogBus(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<kam::LogEntry>();
}

LogBus *LogBus::instance()
{
    static LogBus *bus = new LogBus;
    return bus;
}

void LogBus::install(bool verbose)
{
    clock().start();
    instance();
    QLoggingCategory::setFilterRules(verbose ? QStringLiteral("kam.*.debug=true")
                                             : QStringLiteral("kam.*.debug=false"));
    qInstallMessageHandler(&LogBus::handler);
}

void LogBus::handler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    LogEntry entry;
    entry.msecsSinceStart = clock().isValid() ? clock().elapsed() : 0;
    entry.type = type;
    entry.category = QString::fromLatin1(context.category ? context.category : "default");
    entry.message = message;
    std::fprintf(stderr, "[%8.3f] %-5s %-13s %s\n", entry.msecsSinceStart / 1000.0,
                 qPrintable(logTypeName(type)), qPrintable(entry.category), qPrintable(message));
    std::fflush(stderr);
    instance()->append(std::move(entry));
    if (type == QtFatalMsg)
        std::abort();
}

void LogBus::append(LogEntry entry)
{
    {
        std::lock_guard lock(m_mutex);
        entry.sequence = m_nextSequence++;
        m_entries.push_back(entry);
        if (m_entries.size() > kMaxEntries)
            m_entries.erase(m_entries.begin(), m_entries.begin() + (m_entries.size() - kMaxEntries));
    }
    QMetaObject::invokeMethod(this, [this, entry] { emit entryAdded(entry); }, Qt::QueuedConnection);
}

std::vector<LogEntry> LogBus::history() const
{
    std::lock_guard lock(m_mutex);
    return m_entries;
}

void LogBus::clear()
{
    std::lock_guard lock(m_mutex);
    m_entries.clear();
}

} // namespace kam
