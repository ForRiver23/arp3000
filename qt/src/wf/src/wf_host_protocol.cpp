#include "arp/wf/wf_host_protocol.h"

#include "arp/wf/device_link.h"
#include "arp/wf/state_view.h"
#include "arp/wf/wf_config.h"

#include "arp/front/byte_transport.h"

#include <QDataStream>
#include <QHash>
#include <QIODevice>
#include <QPair>

namespace arp {
namespace wf {

namespace {

const quint8 kSync0 = 0xEBu;
const quint8 kSync1 = 0x90u;
const quint8 kProtoVersion = 0x01u;
const int kHeaderBytes = 6;  // 2 sync + 1 ver + 1 type + 2 len
const int kCrcBytes = 2;
const int kDefaultHeartbeatMs = 5000;

void putU16Be(QByteArray *out, quint16 v) {
    out->append(static_cast<char>((v >> 8) & 0xFFu));
    out->append(static_cast<char>(v & 0xFFu));
}

quint16 getU16Be(const QByteArray &buf, int pos) {
    return static_cast<quint16>((static_cast<quint8>(buf.at(pos)) << 8) |
                                static_cast<quint8>(buf.at(pos + 1)));
}

QByteArray encodeSingleAllDigitalChunk(const QList<WfMappedDigital> &chunk) {
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << static_cast<quint32>(chunk.size());
    for (int i = 0; i < chunk.size(); ++i) {
        const WfMappedDigital &p = chunk.at(i);
        const quint8 flags = static_cast<quint8>((p.closed ? 0x01u : 0x00u) |
                                                 (p.usable ? 0x02u : 0x00u));
        out << p.WFKEY << p.SEQNUM << flags;
    }
    return StandardWfCodec::wrapFrame(WfFrameType::AllDigitalSync, payload);
}

}  // namespace

quint16 wfCrc16Modbus(const char *data, int length) {
    quint16 crc = 0xFFFFu;
    for (int i = 0; i < length; ++i) {
        crc ^= static_cast<quint8>(data[i]);
        for (int b = 0; b < 8; ++b) {
            if ((crc & 0x0001u) != 0u) {
                crc = static_cast<quint16>((crc >> 1) ^ 0xA001u);
            } else {
                crc = static_cast<quint16>(crc >> 1);
            }
        }
    }
    return crc;
}

QByteArray StandardWfCodec::wrapFrame(WfFrameType type, const QByteArray &payload) {
    if (payload.size() < 0 || payload.size() > kMaxPayloadBytes) {
        return QByteArray();
    }
    QByteArray frame;
    frame.reserve(kHeaderBytes + payload.size() + kCrcBytes);
    frame.append(static_cast<char>(kSync0));
    frame.append(static_cast<char>(kSync1));
    frame.append(static_cast<char>(kProtoVersion));
    frame.append(static_cast<char>(static_cast<quint8>(type)));
    putU16Be(&frame, static_cast<quint16>(payload.size()));
    frame.append(payload);
    // CRC 覆盖 ver + type + len + payload。
    const quint16 crc = wfCrc16Modbus(frame.constData() + 2, frame.size() - 2);
    putU16Be(&frame, crc);
    return frame;
}

QList<QByteArray> StandardWfCodec::encodeAllDigitalSyncFrames(
    const QList<WfMappedDigital> &points) {
    QList<QByteArray> frames;
    if (points.isEmpty()) {
        const QByteArray emptyFrame = encodeSingleAllDigitalChunk(points);
        if (!emptyFrame.isEmpty()) {
            frames.append(emptyFrame);
        }
        return frames;
    }
    for (int offset = 0; offset < points.size(); offset += kMaxDigitalsPerSyncFrame) {
        const QList<WfMappedDigital> chunk = points.mid(offset, kMaxDigitalsPerSyncFrame);
        const QByteArray frame = encodeSingleAllDigitalChunk(chunk);
        if (frame.isEmpty()) {
            return QList<QByteArray>();
        }
        frames.append(frame);
    }
    return frames;
}

QByteArray StandardWfCodec::encodeAllDigitalSync(const QList<WfMappedDigital> &points) {
    const QList<QByteArray> frames = encodeAllDigitalSyncFrames(points);
    if (frames.isEmpty()) {
        return QByteArray();
    }
    if (frames.size() == 1) {
        return frames.first();
    }
    QByteArray combined;
    int totalBytes = 0;
    for (int i = 0; i < frames.size(); ++i) {
        totalBytes += frames.at(i).size();
    }
    combined.reserve(totalBytes);
    for (int i = 0; i < frames.size(); ++i) {
        combined.append(frames.at(i));
    }
    return combined;
}

bool StandardWfCodec::decodeAllDigitalSync(const QByteArray &payload,
                                           QList<WfMappedDigital> *out) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    quint32 count = 0;
    in >> count;
    if (in.status() != QDataStream::Ok || count > 20000u) {
        return false;
    }
    QList<WfMappedDigital> list;
    list.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        WfMappedDigital p;
        quint8 flags = 0;
        in >> p.WFKEY >> p.SEQNUM >> flags;
        if (in.status() != QDataStream::Ok) {
            return false;
        }
        p.closed = (flags & 0x01u) != 0u;
        p.usable = (flags & 0x02u) != 0u;
        list.append(p);
    }
    if (!in.atEnd()) {
        return false;
    }
    *out = list;
    return true;
}

QByteArray StandardWfCodec::encodeCosSync(const WfMappedDigital &point) {
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    const quint8 flags =
        static_cast<quint8>((point.closed ? 0x01u : 0x00u) | (point.usable ? 0x02u : 0x00u));
    out << point.WFKEY << point.SEQNUM << flags;
    return wrapFrame(WfFrameType::CosSync, payload);
}

bool StandardWfCodec::decodeCosSync(const QByteArray &payload, WfMappedDigital *out) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    WfMappedDigital p;
    quint8 flags = 0;
    in >> p.WFKEY >> p.SEQNUM >> flags;
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        return false;
    }
    p.closed = (flags & 0x01u) != 0u;
    p.usable = (flags & 0x02u) != 0u;
    *out = p;
    return true;
}

QByteArray StandardWfCodec::encodeInterlockQuery(const DeviceRequest &request) {
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << request.sequence << request.EQUIPID << request.WFEQUIPSN.toUtf8() << request.YXID
        << request.CTRLSIGNALID << request.OPERTYPE << static_cast<quint8>(request.rehearsal ? 1 : 0);
    return wrapFrame(WfFrameType::InterlockQuery, payload);
}

bool StandardWfCodec::decodeInterlockQuery(const QByteArray &payload, DeviceRequest *out) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    DeviceRequest req;
    QByteArray snBytes;
    quint8 reh = 0;
    in >> req.sequence >> req.EQUIPID >> snBytes >> req.YXID >> req.CTRLSIGNALID >> req.OPERTYPE >>
        reh;
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        return false;
    }
    req.WFEQUIPSN = QString::fromUtf8(snBytes);
    req.rehearsal = reh != 0u;
    *out = req;
    return true;
}

QByteArray StandardWfCodec::encodeInterlockReply(const DeviceAnswer &answer) {
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << answer.sequence << static_cast<quint8>(answer.allowed ? 1 : 0) << answer.code
        << answer.text.toUtf8();
    return wrapFrame(WfFrameType::InterlockReply, payload);
}

bool StandardWfCodec::decodeInterlockReply(const QByteArray &payload, DeviceAnswer *out) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    DeviceAnswer ans;
    quint8 ok = 0;
    QByteArray textBytes;
    in >> ans.sequence >> ok >> ans.code >> textBytes;
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        return false;
    }
    ans.allowed = ok != 0u;
    ans.text = QString::fromUtf8(textBytes);
    *out = ans;
    return true;
}

QByteArray StandardWfCodec::encodeHeartbeat(quint32 seq) {
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << seq;
    return wrapFrame(WfFrameType::Heartbeat, payload);
}

bool StandardWfCodec::decodeHeartbeat(const QByteArray &payload, quint32 *seq) {
    QDataStream in(payload);
    in.setVersion(QDataStream::Qt_5_6);
    quint32 v = 0;
    in >> v;
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        return false;
    }
    *seq = v;
    return true;
}

WfFrameStream::WfFrameStream() : m_badCrcCount(0) {}

void WfFrameStream::clear() { m_buffer.clear(); }

QList<WfRawFrame> WfFrameStream::feed(const QByteArray &bytes) {
    m_buffer.append(bytes);
    QList<WfRawFrame> out;
    for (;;) {
        int syncPos = -1;
        for (int i = 0; i + 1 < m_buffer.size(); ++i) {
            if (static_cast<quint8>(m_buffer.at(i)) == kSync0 &&
                static_cast<quint8>(m_buffer.at(i + 1)) == kSync1) {
                syncPos = i;
                break;
            }
        }
        if (syncPos < 0) {
            if (!m_buffer.isEmpty() &&
                static_cast<quint8>(m_buffer.at(m_buffer.size() - 1)) == kSync0) {
                m_buffer = m_buffer.right(1);
            } else {
                m_buffer.clear();
            }
            break;
        }
        if (syncPos > 0) {
            m_buffer.remove(0, syncPos);
        }
        if (m_buffer.size() < kHeaderBytes + kCrcBytes) {
            break;
        }
        const quint8 ver = static_cast<quint8>(m_buffer.at(2));
        const quint8 rawType = static_cast<quint8>(m_buffer.at(3));
        const int len = static_cast<int>(getU16Be(m_buffer, 4));
        if (ver != kProtoVersion || len > StandardWfCodec::kMaxPayloadBytes) {
            m_buffer.remove(0, 2);
            continue;
        }
        const int totalLen = kHeaderBytes + len + kCrcBytes;
        if (m_buffer.size() < totalLen) {
            break;
        }
        const quint16 expectedCrc = wfCrc16Modbus(m_buffer.constData() + 2, totalLen - 4);
        const quint16 wireCrc = getU16Be(m_buffer, totalLen - 2);
        if (expectedCrc != wireCrc) {
            ++m_badCrcCount;
            m_buffer.remove(0, 2);
            continue;
        }
        WfRawFrame frame;
        frame.version = ver;
        frame.type = static_cast<WfFrameType>(rawType);
        frame.payload = m_buffer.mid(kHeaderBytes, len);
        out.append(frame);
        m_buffer.remove(0, totalLen);
    }
    return out;
}

StandardWfDeviceDriver::StandardWfDeviceDriver(front::ByteTransport *transport, QObject *parent)
    : DeviceDriver(parent),
      m_transport(transport),
      m_heartbeatIntervalMs(kDefaultHeartbeatMs),
      m_heartbeatTimeoutMs(0),
      m_heartbeatSeq(0),
      m_started(false) {
    m_transport->setParent(this);
    m_heartbeatTimeoutTimer.setSingleShot(true);
    connect(&m_heartbeatTimer, &QTimer::timeout, this, &StandardWfDeviceDriver::sendHeartbeat);
    connect(&m_heartbeatTimeoutTimer, &QTimer::timeout, this,
            &StandardWfDeviceDriver::onHeartbeatTimeout);
    connect(m_transport, &front::ByteTransport::opened, this, [this]() {
        if (m_heartbeatIntervalMs > 0) {
            m_heartbeatTimer.start(m_heartbeatIntervalMs);
        }
        restartHeartbeatTimeout();
        emit connected();
    });
    connect(m_transport, &front::ByteTransport::disconnected, this, [this]() {
        m_heartbeatTimer.stop();
        m_heartbeatTimeoutTimer.stop();
        m_stream.clear();
        emit disconnected();
    });
    connect(m_transport, &front::ByteTransport::bytesReceived, this,
            &StandardWfDeviceDriver::onBytes);
}

StandardWfDeviceDriver::~StandardWfDeviceDriver() { stop(); }

void StandardWfDeviceDriver::setHeartbeatIntervalMs(int ms) {
    m_heartbeatIntervalMs = ms;
    if (m_transport != nullptr && m_transport->isOpen()) {
        if (ms > 0) {
            m_heartbeatTimer.start(ms);
        } else {
            m_heartbeatTimer.stop();
        }
        restartHeartbeatTimeout();
    }
}

void StandardWfDeviceDriver::setHeartbeatTimeoutMs(int ms) {
    m_heartbeatTimeoutMs = ms > 0 ? ms : 0;
    if (m_transport != nullptr && m_transport->isOpen()) {
        restartHeartbeatTimeout();
    }
}

int StandardWfDeviceDriver::effectiveHeartbeatTimeoutMs() const {
    if (m_heartbeatTimeoutMs > 0) {
        return m_heartbeatTimeoutMs;
    }
    if (m_heartbeatIntervalMs > 0) {
        return m_heartbeatIntervalMs * 3;
    }
    return 0;
}

void StandardWfDeviceDriver::restartHeartbeatTimeout() {
    const int timeoutMs = effectiveHeartbeatTimeoutMs();
    if (timeoutMs > 0 && m_transport != nullptr && m_transport->isOpen()) {
        m_heartbeatTimeoutTimer.start(timeoutMs);
    } else {
        m_heartbeatTimeoutTimer.stop();
    }
}

void StandardWfDeviceDriver::onHeartbeatTimeout() {
    if (!m_started || m_transport == nullptr || !m_transport->isOpen()) {
        return;
    }
    // 心跳接收静默超时：双网传输直接切至对侧网口，单网/串口先断链清状态再主动重连。
    if (DualDeviceTransport *dual = qobject_cast<DualDeviceTransport *>(m_transport)) {
        dual->failover();
        return;
    }
    m_transport->close();
    if (m_started) {
        m_transport->open();
    }
}

void StandardWfDeviceDriver::start() {
    m_started = true;
    m_transport->open();
}

void StandardWfDeviceDriver::stop() {
    m_started = false;
    m_heartbeatTimer.stop();
    m_heartbeatTimeoutTimer.stop();
    m_stream.clear();
    m_transport->close();
}

bool StandardWfDeviceDriver::isConnected() const { return m_transport->isOpen(); }

bool StandardWfDeviceDriver::send(const DeviceRequest &request) {
    if (!m_transport->isOpen()) {
        return false;
    }
    const QByteArray frame = StandardWfCodec::encodeInterlockQuery(request);
    return !frame.isEmpty() && m_transport->write(frame) == frame.size();
}

bool StandardWfDeviceDriver::sendAllDigitals(const WfConfig &config, const StateView &view) {
    if (!m_transport->isOpen()) {
        return false;
    }
    QHash<QPair<qint64, qint64>, qint64> byUnitChannel;
    const QList<arp::RTDIGITAL> &digitals = config.tables().digitals;
    byUnitChannel.reserve(digitals.size());
    for (int i = 0; i < digitals.size(); ++i) {
        const arp::RTDIGITAL &d = digitals.at(i);
        if (d.UNITID > 0 && d.POINTID >= 0) {
            const QPair<qint64, qint64> key(d.UNITID, d.POINTID);
            if (!byUnitChannel.contains(key)) {
                byUnitChannel.insert(key, d.YXSIGNALID);
            }
        }
    }

    const QList<arp::WFSIGMAP> maps = config.signalMaps();
    QList<WfMappedDigital> points;
    points.reserve(maps.size());
    for (int i = 0; i < maps.size(); ++i) {
        const arp::WFSIGMAP &m = maps.at(i);
        WfMappedDigital item;
        item.WFKEY = m.WFKEY;
        item.SEQNUM = m.SEQNUM;
        // 优先按 (UNITID, CHANNELID) 在 RTDIGITAL 中精确匹配，避免 WFKEY 与 YXSIGNALID 撞号错点；
        // 未配置或未命中 (UNITID, CHANNELID) 时再回退按 WFKEY 查 RTDIGITAL.YXSIGNALID。
        qint64 yxId = 0;
        if (m.UNITID > 0 && m.CHANNELID >= 0) {
            const auto it = byUnitChannel.constFind(QPair<qint64, qint64>(m.UNITID, m.CHANNELID));
            if (it != byUnitChannel.constEnd()) {
                yxId = it.value();
            }
        }
        if (yxId <= 0 && config.findDigital(m.WFKEY) != nullptr) {
            yxId = m.WFKEY;
        }
        PointState st;
        if (yxId > 0 && view.readDigital(yxId, &st) && st.usable) {
            item.usable = true;
            item.closed = st.value > 0.5;
        }
        points.append(item);
    }

    const QList<QByteArray> frames = StandardWfCodec::encodeAllDigitalSyncFrames(points);
    if (frames.isEmpty()) {
        return false;
    }
    for (int i = 0; i < frames.size(); ++i) {
        const QByteArray &frame = frames.at(i);
        if (frame.isEmpty() || m_transport->write(frame) != frame.size()) {
            return false;
        }
    }
    return true;
}

bool StandardWfDeviceDriver::sendCosChange(const WfMappedDigital &point) {
    if (!m_transport->isOpen()) {
        return false;
    }
    const QByteArray frame = StandardWfCodec::encodeCosSync(point);
    return !frame.isEmpty() && m_transport->write(frame) == frame.size();
}

void StandardWfDeviceDriver::sendHeartbeat() {
    if (!m_transport->isOpen()) {
        return;
    }
    ++m_heartbeatSeq;
    const QByteArray frame = StandardWfCodec::encodeHeartbeat(m_heartbeatSeq);
    if (!frame.isEmpty()) {
        m_transport->write(frame);
    }
}

void StandardWfDeviceDriver::onBytes(const QByteArray &bytes) {
    const QList<WfRawFrame> frames = m_stream.feed(bytes);
    if (!frames.isEmpty()) {
        restartHeartbeatTimeout();
    }
    for (int i = 0; i < frames.size(); ++i) {
        const WfRawFrame &f = frames.at(i);
        if (f.type == WfFrameType::InterlockReply) {
            DeviceAnswer ans;
            if (StandardWfCodec::decodeInterlockReply(f.payload, &ans)) {
                emit answered(ans);
            }
        } else if (f.type == WfFrameType::HeartbeatAck) {
            quint32 seq = 0;
            if (StandardWfCodec::decodeHeartbeat(f.payload, &seq)) {
                emit heartbeatAcked(seq);
            }
        }
    }
}

}  // namespace wf
}  // namespace arp
