#include "arp/proto_debug/monitor_channel.h"

#include <QDataStream>
#include <QIODevice>
#include <QtEndian>

#include <limits>

namespace arp {
namespace proto_debug {
namespace {

const quint8 kWireVersion = 1;
// 端口状态的第一个字节，与报文记录的版本号错开。
const quint8 kPortStatusTag = 2;
const qint64 kNoTime = std::numeric_limits<qint64>::min();
const int kProfileCount = kProfileDirectIec103 + 1;

bool inRange(qint32 value, int count) {
    return value >= 0 && value < count;
}

// 前面加 4 字节大端长度。
QByteArray framed(const QByteArray& payload) {
    QByteArray frame(4, '\0');
    qToBigEndian<quint32>(static_cast<quint32>(payload.size()),
                          reinterpret_cast<uchar*>(frame.data()));
    frame.append(payload);
    return frame;
}

}  // namespace

QString monitorChannelName(const QString& instanceName) {
    return QStringLiteral("arp_monitor_") + instanceName;
}

QByteArray encodeRecord(const DebugRecord& record) {
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    const qint64 time = record.time.isValid() ? record.time.toMSecsSinceEpoch() : kNoTime;
    out << kWireVersion << time << static_cast<qint32>(record.direction)
        << static_cast<qint32>(record.module) << static_cast<qint32>(record.category);
    const DualNetChannel& net = record.dualNet;
    out << net.bDoubleNet << net.abFlag << net.card1Status << net.card2Status << net.boundNet
        << net.ifOpened;
    const PortNodeRef& end = record.endpoint;
    out << end.portId << end.portLogicId << end.portInSectId << end.nodeId << end.nodeAliaId
        << end.sectId << end.protocolId << end.portModelId;
    out << record.raw << record.briefParse << record.parseOk << record.iec61850
        << static_cast<qint32>(record.iec61850Item) << static_cast<qint32>(record.profile);
    if (!record.peerEndpoint.isEmpty()) {
        out << record.peerEndpoint;
    }
    return bytes;
}

bool decodeRecord(const QByteArray& bytes, DebugRecord* record) {
    if (record == nullptr) {
        return false;
    }
    QDataStream in(bytes);
    in.setVersion(QDataStream::Qt_5_6);
    quint8 version = 0;
    in >> version;
    if (version != kWireVersion) {
        return false;
    }
    DebugRecord decoded;
    qint64 time = kNoTime;
    qint32 direction = -1;
    qint32 module = -1;
    qint32 category = -1;
    in >> time >> direction >> module >> category;
    DualNetChannel& net = decoded.dualNet;
    in >> net.bDoubleNet >> net.abFlag >> net.card1Status >> net.card2Status >> net.boundNet
        >> net.ifOpened;
    PortNodeRef& end = decoded.endpoint;
    in >> end.portId >> end.portLogicId >> end.portInSectId >> end.nodeId >> end.nodeAliaId
        >> end.sectId >> end.protocolId >> end.portModelId;
    qint32 item = -1;
    qint32 profile = -1;
    in >> decoded.raw >> decoded.briefParse >> decoded.parseOk >> decoded.iec61850 >> item
        >> profile;
    if (in.status() != QDataStream::Ok) {
        return false;
    }
    if (!in.atEnd()) {
        in >> decoded.peerEndpoint;
        if (in.status() != QDataStream::Ok || !in.atEnd()) {
            return false;
        }
    }
    if (!inRange(direction, 2) || !inRange(module, kModuleCount) || !inRange(category, kCatCount)
        || !inRange(item, kIec61850DebugCount) || !inRange(profile, kProfileCount)) {
        return false;
    }
    decoded.time = time == kNoTime ? QDateTime() : QDateTime::fromMSecsSinceEpoch(time, Qt::UTC);
    decoded.direction = static_cast<MessageDirection>(direction);
    decoded.module = static_cast<MonitorModule>(module);
    decoded.category = static_cast<MessageCategory>(category);
    decoded.iec61850Item = static_cast<Iec61850DebugItem>(item);
    decoded.profile = static_cast<WatchProfile>(profile);
    retainOriginal(&decoded);
    *record = decoded;
    return true;
}

QByteArray frameRecord(const DebugRecord& record) {
    return framed(encodeRecord(record));
}

QByteArray encodePortStatus(const PortStatus& status) {
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    const qint64 downSince =
        status.downSince.isValid() ? status.downSince.toMSecsSinceEpoch() : kNoTime;
    const qint64 time = status.time.isValid() ? status.time.toMSecsSinceEpoch() : kNoTime;
    out << kPortStatusTag << status.portId << static_cast<qint32>(status.link) << downSince
        << status.receivedTotal << status.sentTotal << time;
    return bytes;
}

bool decodePortStatus(const QByteArray& bytes, PortStatus* status) {
    if (status == nullptr) {
        return false;
    }
    QDataStream in(bytes);
    in.setVersion(QDataStream::Qt_5_6);
    quint8 tag = 0;
    in >> tag;
    if (tag != kPortStatusTag) {
        return false;
    }
    PortStatus decoded;
    qint32 link = -1;
    qint64 downSince = kNoTime;
    qint64 time = kNoTime;
    in >> decoded.portId >> link >> downSince >> decoded.receivedTotal >> decoded.sentTotal
        >> time;
    if (in.status() != QDataStream::Ok || !in.atEnd() || !inRange(link, kPortLinkDown + 1)) {
        return false;
    }
    decoded.link = static_cast<PortLinkState>(link);
    decoded.downSince =
        downSince == kNoTime ? QDateTime() : QDateTime::fromMSecsSinceEpoch(downSince, Qt::UTC);
    decoded.time = time == kNoTime ? QDateTime() : QDateTime::fromMSecsSinceEpoch(time, Qt::UTC);
    *status = decoded;
    return true;
}

QByteArray framePortStatus(const PortStatus& status) {
    return framed(encodePortStatus(status));
}

}  // namespace proto_debug
}  // namespace arp
