#include "arp/front/control_audit_log.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMutexLocker>
#include <QtCore/QStringList>
#include <QtNetwork/QHostAddress>

#include <algorithm>

namespace arp {
namespace front {

QString formatPeerEndpoint(const QHostAddress& address, quint16 port)
{
    if (address.isNull()) {
        return QString();
    }
    bool v4Ok = false;
    const quint32 v4 = address.toIPv4Address(&v4Ok);
    const QString host = v4Ok ? QHostAddress(v4).toString() : address.toString();
    if (port == 0) {
        return host;
    }
    if (!v4Ok && host.contains(QLatin1Char(':'))) {
        return QStringLiteral("[%1]:%2").arg(host).arg(port);
    }
    return QStringLiteral("%1:%2").arg(host).arg(port);
}

QString formatAuditHex(const QByteArray& bytes)
{
    static const char kHex[] = "0123456789ABCDEF";
    if (bytes.isEmpty()) {
        return QString();
    }
    QString out;
    out.reserve(bytes.size() * 3);
    for (int i = 0; i < bytes.size(); ++i) {
        if (i > 0) {
            out.append(QLatin1Char(' '));
        }
        const unsigned char b = static_cast<unsigned char>(bytes.at(i));
        out.append(QLatin1Char(kHex[b >> 4]));
        out.append(QLatin1Char(kHex[b & 0x0F]));
    }
    return out;
}

QByteArray parseAuditHex(const QString& hexText)
{
    QByteArray clean;
    clean.reserve(hexText.size());
    for (int i = 0; i < hexText.size(); ++i) {
        const QChar ch = hexText.at(i);
        if (!ch.isSpace()) {
            clean.append(ch.toLatin1());
        }
    }
    return QByteArray::fromHex(clean);
}

ControlAuditLog::ControlAuditLog(const QString& directory)
    : m_mutex()
    , m_directory(directory.trimmed())
    , m_maxFileBytes(kDefaultMaxFileBytes)
    , m_lastFilePath()
{
}

void ControlAuditLog::setDirectory(const QString& directory)
{
    QMutexLocker locker(&m_mutex);
    m_directory = directory.trimmed();
}

QString ControlAuditLog::directory() const
{
    QMutexLocker locker(&m_mutex);
    return m_directory;
}

void ControlAuditLog::setMaxFileBytes(qint64 maxBytes)
{
    QMutexLocker locker(&m_mutex);
    m_maxFileBytes = maxBytes > 1024 ? maxBytes : 1024;
}

bool ControlAuditLog::isEnabled() const
{
    QMutexLocker locker(&m_mutex);
    return !m_directory.isEmpty();
}

QString ControlAuditLog::lastFilePath() const
{
    QMutexLocker locker(&m_mutex);
    return m_lastFilePath;
}

QString ControlAuditLog::resolveFilePathLocked(qint64 utcMs) const
{
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(utcMs, Qt::UTC);
    const QString day = dt.toString(QStringLiteral("yyyyMMdd"));
    const QDir dir(m_directory);
    const QString base = dir.filePath(QStringLiteral("control_audit_%1.jsonl").arg(day));
    const QFileInfo baseInfo(base);
    if (!baseInfo.exists() || baseInfo.size() < m_maxFileBytes) {
        return base;
    }
    for (int idx = 1; idx < 1000; ++idx) {
        const QString rotated =
            dir.filePath(QStringLiteral("control_audit_%1.%2.jsonl").arg(day).arg(idx));
        const QFileInfo info(rotated);
        if (!info.exists() || info.size() < m_maxFileBytes) {
            return rotated;
        }
    }
    return base;
}

bool ControlAuditLog::record(const ControlAuditRecord& entry)
{
    QMutexLocker locker(&m_mutex);
    if (m_directory.isEmpty()) {
        return false;
    }
    QDir dir(m_directory);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return false;
    }
    const qint64 utcMs = entry.utcMs > 0 ? entry.utcMs : QDateTime::currentMSecsSinceEpoch();
    const QString path = resolveFilePathLocked(utcMs);

    QJsonObject obj;
    obj.insert(QStringLiteral("utcMs"), static_cast<double>(utcMs));
    obj.insert(QStringLiteral("utc"),
               QDateTime::fromMSecsSinceEpoch(utcMs, Qt::UTC)
                   .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzzZ")));
    obj.insert(QStringLiteral("monoMs"), static_cast<double>(entry.monoMs));
    obj.insert(QStringLiteral("event"), entry.event);
    obj.insert(QStringLiteral("lane"), entry.lane);
    obj.insert(QStringLiteral("portId"), static_cast<double>(entry.portId));
    if (entry.channelId != 0) {
        obj.insert(QStringLiteral("channelId"), static_cast<double>(entry.channelId));
    }
    if (entry.requestId != 0) {
        obj.insert(QStringLiteral("requestId"), QString::number(entry.requestId));
    }
    if (entry.autoReqSeq != 0) {
        obj.insert(QStringLiteral("autoReqSeq"), QString::number(entry.autoReqSeq));
    }
    obj.insert(QStringLiteral("targetKind"), entry.targetKind);
    obj.insert(QStringLiteral("signalId"), static_cast<double>(entry.signalId));
    if (entry.controlType >= 0) {
        obj.insert(QStringLiteral("controlType"), entry.controlType);
    }
    if (entry.operType >= 0) {
        obj.insert(QStringLiteral("operType"), entry.operType);
    }
    if (entry.controlStep >= 0) {
        obj.insert(QStringLiteral("controlStep"), entry.controlStep);
    }
    obj.insert(QStringLiteral("value"), entry.value);
    if (entry.originator >= 0) {
        obj.insert(QStringLiteral("oa"), entry.originator);
    }
    if (entry.resultCode >= 0) {
        obj.insert(QStringLiteral("resultCode"), entry.resultCode);
    }
    if (!entry.peerEndpoint.isEmpty()) {
        obj.insert(QStringLiteral("peer"), entry.peerEndpoint);
    }
    if (!entry.sourceName.isEmpty()) {
        obj.insert(QStringLiteral("sourceName"), entry.sourceName);
    }
    if (!entry.rawFrame.isEmpty()) {
        obj.insert(QStringLiteral("rawHex"), formatAuditHex(entry.rawFrame));
    }
    if (!entry.note.isEmpty()) {
        obj.insert(QStringLiteral("note"), entry.note);
    }

    QByteArray line = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    line.append('\n');

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        return false;
    }
    const qint64 written = file.write(line);
    file.flush();
    file.close();
    if (written == line.size()) {
        m_lastFilePath = path;
        return true;
    }
    return false;
}

QVector<ControlAuditRecord> ControlAuditLog::readRecent(const QString& directory, int maxCount)
{
    QVector<ControlAuditRecord> out;
    if (directory.trimmed().isEmpty() || maxCount <= 0) {
        return out;
    }
    const QDir dir(directory);
    if (!dir.exists()) {
        return out;
    }
    QStringList files = dir.entryList(QStringList() << QStringLiteral("control_audit_*.jsonl"),
                                      QDir::Files, QDir::NoSort);
    // 按 (日期, 轮换序号) 正序排序：control_audit_YYYYMMDD.jsonl(0) < .1.jsonl(1) < .2.jsonl(2) < .10.jsonl(10)。
    auto parseAuditFileKey = [](const QString& fileName, QString* dayOut, int* seqOut) {
        *dayOut = fileName;
        *seqOut = 0;
        const QString prefix = QStringLiteral("control_audit_");
        const QString suffix = QStringLiteral(".jsonl");
        if (!fileName.startsWith(prefix) || !fileName.endsWith(suffix)) {
            return;
        }
        const QString stem =
            fileName.mid(prefix.size(), fileName.size() - prefix.size() - suffix.size());
        const int dot = stem.indexOf(QLatin1Char('.'));
        if (dot < 0) {
            *dayOut = stem;
            *seqOut = 0;
        } else {
            *dayOut = stem.left(dot);
            bool ok = false;
            const int seq = stem.mid(dot + 1).toInt(&ok);
            *seqOut = ok ? seq : 0;
        }
    };
    std::sort(files.begin(), files.end(),
              [&parseAuditFileKey](const QString& a, const QString& b) {
                  QString dayA;
                  QString dayB;
                  int seqA = 0;
                  int seqB = 0;
                  parseAuditFileKey(a, &dayA, &seqA);
                  parseAuditFileKey(b, &dayB, &seqB);
                  if (dayA != dayB) {
                      return dayA < dayB;
                  }
                  if (seqA != seqB) {
                      return seqA < seqB;
                  }
                  return a < b;
              });
    QVector<ControlAuditRecord> all;
    for (int f = 0; f < files.size(); ++f) {
        QFile file(dir.filePath(files.at(f)));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        while (!file.atEnd()) {
            const QByteArray line = file.readLine().trimmed();
            if (line.isEmpty()) {
                continue;
            }
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (!doc.isObject()) {
                continue;
            }
            const QJsonObject obj = doc.object();
            ControlAuditRecord rec;
            rec.utcMs = static_cast<qint64>(obj.value(QStringLiteral("utcMs")).toDouble(0.0));
            rec.monoMs = static_cast<qint64>(obj.value(QStringLiteral("monoMs")).toDouble(0.0));
            rec.event = obj.value(QStringLiteral("event")).toString();
            rec.lane = obj.value(QStringLiteral("lane")).toString();
            rec.portId = static_cast<qint64>(obj.value(QStringLiteral("portId")).toDouble(0.0));
            rec.channelId =
                static_cast<qint64>(obj.value(QStringLiteral("channelId")).toDouble(0.0));
            rec.requestId = obj.value(QStringLiteral("requestId")).toString().toLongLong();
            rec.autoReqSeq = obj.value(QStringLiteral("autoReqSeq")).toString().toULongLong();
            rec.targetKind = obj.value(QStringLiteral("targetKind")).toInt(0);
            rec.signalId =
                static_cast<qint64>(obj.value(QStringLiteral("signalId")).toDouble(0.0));
            rec.controlType = obj.value(QStringLiteral("controlType")).toInt(-1);
            rec.operType = obj.value(QStringLiteral("operType")).toInt(-1);
            rec.controlStep = obj.value(QStringLiteral("controlStep")).toInt(-1);
            rec.value = obj.value(QStringLiteral("value")).toDouble(0.0);
            rec.originator = obj.value(QStringLiteral("oa")).toInt(-1);
            rec.resultCode = obj.value(QStringLiteral("resultCode")).toInt(-1);
            rec.peerEndpoint = obj.value(QStringLiteral("peer")).toString();
            rec.sourceName = obj.value(QStringLiteral("sourceName")).toString();
            rec.rawFrame = parseAuditHex(obj.value(QStringLiteral("rawHex")).toString());
            rec.note = obj.value(QStringLiteral("note")).toString();
            all.append(rec);
        }
    }
    if (all.size() <= maxCount) {
        return all;
    }
    out.reserve(maxCount);
    for (int i = all.size() - maxCount; i < all.size(); ++i) {
        out.append(all.at(i));
    }
    return out;
}

}  // namespace front
}  // namespace arp
