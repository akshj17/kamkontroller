#include "debugwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using kam::LogBus;
using kam::LogEntry;

namespace {
int severity(QtMsgType t)
{
    switch (t) {
    case QtDebugMsg: return 0;
    case QtInfoMsg: return 1;
    case QtWarningMsg: return 2;
    case QtCriticalMsg: return 3;
    case QtFatalMsg: return 4;
    }
    return 0;
}
} // namespace

DebugWindow::DebugWindow(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle("KamKontroller Debug");
    setObjectName("debugWindow");
    resize(860, 460);

    auto *layout = new QVBoxLayout(this);
    m_stats = new QLabel(this);
    m_stats->setObjectName("debugStats");
    m_stats->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_stats->setText("No stream");
    layout->addWidget(m_stats);

    auto *bar = new QHBoxLayout;
    bar->addWidget(new QLabel("Level", this));
    m_level = new QComboBox(this);
    m_level->addItem("Debug", 0);
    m_level->addItem("Info", 1);
    m_level->addItem("Warnings", 2);
    m_level->addItem("Errors", 3);
    m_level->setCurrentIndex(0);
    bar->addWidget(m_level);
    m_follow = new QCheckBox("Follow", this);
    m_follow->setChecked(true);
    bar->addWidget(m_follow);
    bar->addStretch();
    auto *copy = new QPushButton("Copy all", this);
    auto *save = new QPushButton("Save…", this);
    auto *clear = new QPushButton("Clear", this);
    bar->addWidget(copy);
    bar->addWidget(save);
    bar->addWidget(clear);
    layout->addLayout(bar);

    m_view = new QPlainTextEdit(this);
    m_view->setObjectName("debugLog");
    m_view->setReadOnly(true);
    m_view->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_view->setMaximumBlockCount(5000);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    m_view->setFont(mono);
    layout->addWidget(m_view, 1);

    connect(m_level, &QComboBox::currentIndexChanged, this, &DebugWindow::reload);
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(m_view->toPlainText()); });
    connect(clear, &QPushButton::clicked, this, [this] {
        LogBus::instance()->clear();
        m_view->clear();
    });
    connect(save, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, "Save log", "kamkontroller.log", "Log files (*.log *.txt)");
        if (path.isEmpty())
            return;
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(m_view->toPlainText().toUtf8());
            file.commit();
        }
    });
    connect(LogBus::instance(), &LogBus::entryAdded, this, &DebugWindow::append);

    m_statsTimer = new QTimer(this);
    m_statsTimer->setInterval(500);
    connect(m_statsTimer, &QTimer::timeout, this, [this] {
        if (m_statsProvider)
            m_stats->setText(m_statsProvider());
    });
    reload();
}

void DebugWindow::setStatsProvider(std::function<QString()> provider)
{
    m_statsProvider = std::move(provider);
}

void DebugWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    m_statsTimer->start();
    if (m_statsProvider)
        m_stats->setText(m_statsProvider());
}

void DebugWindow::hideEvent(QHideEvent *event)
{
    QDialog::hideEvent(event);
    m_statsTimer->stop();
}

bool DebugWindow::accepts(const LogEntry &e) const
{
    return severity(e.type) >= m_level->currentData().toInt();
}

QString DebugWindow::formatEntry(const LogEntry &e) const
{
    return QStringLiteral("%1  %2  %3  %4")
        .arg(e.msecsSinceStart / 1000.0, 9, 'f', 3)
        .arg(kam::logTypeName(e.type), -5)
        .arg(e.category, -13)
        .arg(e.message);
}

void DebugWindow::append(const LogEntry &entry)
{
    if (entry.sequence <= m_lastSequence)
        return; // already shown via history()
    m_lastSequence = entry.sequence;
    if (!accepts(entry))
        return;
    QScrollBar *bar = m_view->verticalScrollBar();
    const bool atBottom = bar->value() >= bar->maximum() - 4;
    m_view->appendPlainText(formatEntry(entry));
    if (m_follow->isChecked() && atBottom)
        bar->setValue(bar->maximum());
}

void DebugWindow::reload()
{
    m_view->clear();
    QStringList lines;
    for (const LogEntry &e : LogBus::instance()->history()) {
        m_lastSequence = std::max(m_lastSequence, e.sequence);
        if (accepts(e))
            lines << formatEntry(e);
    }
    m_view->setPlainText(lines.join('\n'));
    m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->maximum());
}
