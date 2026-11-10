#include "process_status_source.h"

#include "arp/launcher/status_server.h"

#include <QCoreApplication>

namespace arp {
namespace client {

namespace {

const char kSnapshotHeader[] = "arp_launcher_status 1";
const char kSnapshotEnd[] = "end";
const int kFieldCount = 6;
const int kTimeoutMs = 500;

QString notRunningText()
{
    return QCoreApplication::translate("arp::client::LauncherStatusSource", "进程守护未运行");
}

QString formatError(const QString &text)
{
    return QCoreApplication::translate("arp::client::LauncherStatusSource", "状态快照格式不符：") + text;
}

} // namespace

ProcessStatusSource::~ProcessStatusSource()
{
}

LauncherStatusSource::LauncherStatusSource(const QString &statusName)
    : m_statusName(statusName)
{
}

bool LauncherStatusSource::fetch(QList<ProcessEntry> *entries, QString *error) const
{
    QStringList lines;
    QString readError;
    if (!launcher::readStatus(m_statusName, kTimeoutMs, &lines, &readError)) {
        if (error != nullptr) {
            *error = notRunningText();
        }
        return false;
    }
    return parseLines(lines, entries, error);
}

bool LauncherStatusSource::parseLines(const QStringList &lines, QList<ProcessEntry> *entries,
                                      QString *error)
{
    if (entries == nullptr) {
        return false;
    }
    entries->clear();
    if (lines.isEmpty() || lines.first() != QString::fromLatin1(kSnapshotHeader)) {
        if (error != nullptr) {
            *error = formatError(QStringLiteral("缺少表头"));
        }
        return false;
    }
    for (int i = 1; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        if (line == QString::fromLatin1(kSnapshotEnd)) {
            return true;
        }
        const QStringList fields = line.split(QLatin1Char('\t'));
        if (fields.size() != kFieldCount) {
            if (error != nullptr) {
                *error = formatError(line);
            }
            return false;
        }
        ProcessEntry entry;
        entry.name = fields.at(0);
        entry.state = fields.at(1);
        entry.restarts = fields.at(2).toInt();
        entry.uptimeMs = fields.at(3).toLongLong();
        entry.lastExit = fields.at(4);
        entry.reason = fields.at(5);
        entries->append(entry);
    }
    if (error != nullptr) {
        *error = formatError(QStringLiteral("缺少结束行"));
    }
    return false;
}

} // namespace client
} // namespace arp
