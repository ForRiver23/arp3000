#include "state_relay.h"

#include "standby_pair_node.h"

#include <QDataStream>
#include <QDateTime>
#include <QIODevice>
#include <QMap>
#include <QPair>

#include <cstring>
#include <vector>

namespace arp {
namespace standby {
namespace {

const char kTagAck = 'A';
const char kTagCommand = 'C';
const char kTagManual = 'M';
const char kTagHolds = 'H';
const char kTagResult = 'R';
const int kReadBatch = 64;
const int kInjectedMemory = 256;
const qint64 kHoldsScanMs = 250;
const qint64 kHoldsRefreshMs = 5000;
const quint32 kRelayMagic = 0x53524C31u;
const quint32 kHoldChunkMagic = 0x484C4431u;
// 单片字节上限（netbus 正文上限 60000，留出分片头与进程名余量）。
const int kHoldChunkBytes = 48000;
const quint32 kMaxHoldBytes = 8u * 1024u * 1024u;
const int kMaxFieldBytes = 256;

QByteArray textBytes(const char *field, std::size_t size)
{
    const std::string utf8 = rtdb::utf8Field(field, size);
    return QByteArray(utf8.data(), static_cast<int>(utf8.size()));
}

bool readField(QDataStream &in, char *field, std::size_t size)
{
    QByteArray bytes;
    in >> bytes;
    if (in.status() != QDataStream::Ok || bytes.size() > kMaxFieldBytes) {
        return false;
    }
    rtdb::copyUtf8Field(std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                        field, size);
    return true;
}

QByteArray encodeAck(const rtdb::AckValue &value)
{
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_6);
    stream << kRelayMagic << static_cast<qint64>(value.YXSIGNALID)
           << static_cast<qint64>(value.CURRENTTIMETAG)
           << textBytes(value.ackPerson, sizeof(value.ackPerson));
    return out;
}

bool decodeAck(const QByteArray &payload, rtdb::AckValue *out)
{
    *out = rtdb::AckValue();
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    qint64 yxId = 0;
    qint64 timeTag = 0;
    in >> magic >> yxId >> timeTag;
    if (in.status() != QDataStream::Ok || magic != kRelayMagic
        || !readField(in, out->ackPerson, sizeof(out->ackPerson)) || !in.atEnd()) {
        return false;
    }
    out->YXSIGNALID = yxId;
    out->CURRENTTIMETAG = timeTag;
    return true;
}

QByteArray encodeCommand(const rtdb::CommandValue &value)
{
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_6);
    stream << kRelayMagic << static_cast<qint64>(value.CTRLSIGNALID)
           << static_cast<qint64>(value.CONTROLTYPE) << static_cast<qint64>(value.OPERTYPE)
           << value.SETTINGVALUE << static_cast<qint64>(value.controlStep)
           << static_cast<qint64>(value.wfResult) << static_cast<qint64>(value.wfRuleId)
           << textBytes(value.operatorName, sizeof(value.operatorName))
           << textBytes(value.supervisorName, sizeof(value.supervisorName))
           << static_cast<qint64>(value.ticketId) << static_cast<qint64>(value.ticketItem)
           << static_cast<qint64>(value.requestId) << static_cast<qint64>(value.source)
           << static_cast<qint64>(value.sourcePort) << static_cast<qint64>(value.sourceChannel)
           << textBytes(value.sourceName, sizeof(value.sourceName));
    return out;
}

bool decodeCommand(const QByteArray &payload, rtdb::CommandValue *out)
{
    *out = rtdb::CommandValue();
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    qint64 ctrlId = 0;
    qint64 ctrlType = 0;
    qint64 operType = 0;
    double settingValue = 0.0;
    qint64 step = 0;
    qint64 wfResult = 0;
    qint64 wfRuleId = 0;
    in >> magic >> ctrlId >> ctrlType >> operType >> settingValue >> step >> wfResult >> wfRuleId;
    if (in.status() != QDataStream::Ok || magic != kRelayMagic
        || !readField(in, out->operatorName, sizeof(out->operatorName))
        || !readField(in, out->supervisorName, sizeof(out->supervisorName))) {
        return false;
    }
    qint64 ticketId = 0;
    qint64 ticketItem = 0;
    qint64 requestId = 0;
    qint64 source = 0;
    qint64 sourcePort = 0;
    qint64 sourceChannel = 0;
    in >> ticketId >> ticketItem >> requestId >> source >> sourcePort >> sourceChannel;
    if (in.status() != QDataStream::Ok
        || !readField(in, out->sourceName, sizeof(out->sourceName)) || !in.atEnd()) {
        return false;
    }
    out->CTRLSIGNALID = ctrlId;
    out->CONTROLTYPE = ctrlType;
    out->OPERTYPE = operType;
    out->SETTINGVALUE = settingValue;
    out->controlStep = step;
    out->wfResult = wfResult;
    out->wfRuleId = wfRuleId;
    out->ticketId = ticketId;
    out->ticketItem = ticketItem;
    out->requestId = requestId;
    out->source = source;
    out->sourcePort = sourcePort;
    out->sourceChannel = sourceChannel;
    return true;
}

QByteArray encodeManual(const rtdb::ManualCommand &value)
{
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_6);
    stream << kRelayMagic << static_cast<qint64>(value.action)
           << static_cast<qint64>(value.pointType) << static_cast<qint64>(value.pointId)
           << value.value << static_cast<qint64>(value.CURRENTTIMETAG)
           << textBytes(value.operatorName, sizeof(value.operatorName));
    return out;
}

bool decodeManual(const QByteArray &payload, rtdb::ManualCommand *out)
{
    *out = rtdb::ManualCommand();
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    qint64 action = 0;
    qint64 pointType = 0;
    qint64 pointId = 0;
    double value = 0.0;
    qint64 timeTag = 0;
    in >> magic >> action >> pointType >> pointId >> value >> timeTag;
    if (in.status() != QDataStream::Ok || magic != kRelayMagic
        || !readField(in, out->operatorName, sizeof(out->operatorName)) || !in.atEnd()) {
        return false;
    }
    out->action = action;
    out->pointType = pointType;
    out->pointId = pointId;
    out->value = value;
    out->CURRENTTIMETAG = timeTag;
    return true;
}

QByteArray encodeResult(const rtdb::ControlResult &value)
{
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_6);
    stream << kRelayMagic << static_cast<qint64>(value.CTRLSIGNALID)
           << static_cast<qint64>(value.controlStep) << static_cast<qint64>(value.resultCode)
           << static_cast<qint64>(value.CURRENTTIMETAG) << static_cast<qint64>(value.source)
           << static_cast<qint64>(value.ticketId) << static_cast<qint64>(value.ticketItem)
           << textBytes(value.reason, sizeof(value.reason))
           << static_cast<qint64>(value.requestId);
    return out;
}

bool decodeResult(const QByteArray &payload, rtdb::ControlResult *out)
{
    *out = rtdb::ControlResult();
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    qint64 ctrlId = 0;
    qint64 step = 0;
    qint64 resultCode = 0;
    qint64 timeTag = 0;
    qint64 source = 0;
    qint64 ticketId = 0;
    qint64 ticketItem = 0;
    in >> magic >> ctrlId >> step >> resultCode >> timeTag >> source >> ticketId >> ticketItem;
    if (in.status() != QDataStream::Ok || magic != kRelayMagic
        || !readField(in, out->reason, sizeof(out->reason))) {
        return false;
    }
    qint64 requestId = 0;
    in >> requestId;
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        return false;
    }
    out->CTRLSIGNALID = ctrlId;
    out->controlStep = step;
    out->resultCode = resultCode;
    out->CURRENTTIMETAG = timeTag;
    out->source = source;
    out->ticketId = ticketId;
    out->ticketItem = ticketItem;
    out->requestId = requestId;
    return true;
}

// 一个点表里人工状态非 0 的点，按点号排序后序列化，便于比较有没有变化。
typedef QMap<QPair<qint32, qint64>, qint32> HoldMap;

HoldMap readHolds()
{
    HoldMap holds;
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    const int types[] = {rtdb::ManualPointAnalog, rtdb::ManualPointDigital,
                         rtdb::ManualPointPower};
    for (const int type : types) {
        std::vector<std::int64_t> ids;
        std::vector<int> states;
        realtime.readManualPoints(type, &ids, &states);
        for (std::size_t i = 0; i < ids.size(); ++i) {
            holds.insert(qMakePair(static_cast<qint32>(type), static_cast<qint64>(ids[i])),
                         static_cast<qint32>(states[i]));
        }
    }
    return holds;
}

// 把一个点的人工状态设成 state，断面上的值与品质不变（值与品质由断面同步带过来）。
void setHold(int type, qint64 id, int state)
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (type == rtdb::ManualPointAnalog) {
        rtdb::AnalogValue value;
        if (realtime.readYc(id, &value)) {
            realtime.setManualYc(value, state);
        }
    } else if (type == rtdb::ManualPointDigital) {
        rtdb::DigitalValue value;
        if (realtime.readYx(id, &value)) {
            realtime.setManualYx(value, state);
        }
    } else if (type == rtdb::ManualPointPower) {
        rtdb::PowerValue value;
        if (realtime.readPower(id, &value)) {
            realtime.setManualPower(value, state);
        }
    }
}

}  // namespace

StateRelay::StateRelay()
    : m_rolesResolved(false)
    , m_localPrimary(false)
    , m_forwarding(false)
    , m_cursorsReady(false)
    , m_relaying(false)
    , m_holdGeneration(0)
    , m_lastHoldsMs(-kHoldsRefreshMs)
    , m_lastHoldsScanMs(-kHoldsScanMs)
{
}

bool StateRelay::isRelayMessage(const QByteArray &payload)
{
    return payload.size() >= 2 && payload.at(0) == kPrefix;
}

const StateRelayStats &StateRelay::stats() const
{
    return m_stats;
}

bool StateRelay::send(char tag, const QByteArray &body, netbus::NetBus *bus,
                      const QString &process)
{
    QByteArray payload;
    payload.reserve(body.size() + 2);
    payload.append(kPrefix);
    payload.append(tag);
    payload.append(body);
    return bus->send(process, process, netbus::kBusTcp,
                     netbus::NodeEndpoint::fieldNamePlaceholder(), payload);
}

void StateRelay::remember(const QByteArray &signature)
{
    if (m_injected.contains(signature)) {
        return;
    }
    m_injected.insert(signature);
    m_injectedOrder.enqueue(signature);
    while (m_injectedOrder.size() > kInjectedMemory) {
        m_injected.remove(m_injectedOrder.dequeue());
    }
}

bool StateRelay::acceptCommandRequestId(qint64 requestId)
{
    if (requestId == 0) {
        return true;
    }
    if (m_seenRequestIds.contains(requestId)) {
        return false;
    }
    m_seenRequestIds.insert(requestId);
    m_seenRequestOrder.enqueue(requestId);
    while (m_seenRequestOrder.size() > kInjectedMemory) {
        m_seenRequestIds.remove(m_seenRequestOrder.dequeue());
    }
    return true;
}

void StateRelay::ensureCursorsReady()
{
    if (m_cursorsReady) {
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (!realtime.isOpen()) {
        return;
    }
    m_ackCursor = realtime.cursorAtEnd(rtdb::kQueueAck);
    m_commandCursor = realtime.cursorAtEnd(rtdb::kQueueCommand);
    m_manualCursor = realtime.cursorAtEnd(rtdb::kQueueManual);
    m_cursorsReady = true;
}

void StateRelay::rejectStandbyCommands()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (!realtime.isOpen()) {
        return;
    }
    std::uint64_t lost = 0;
    std::vector<rtdb::CommandValue> commands;
    realtime.readCommandSince(&m_commandCursor, &commands, kReadBatch, &lost);
    m_stats.lost += lost;
    const qint64 nowWall = QDateTime::currentMSecsSinceEpoch();
    for (const rtdb::CommandValue &command : commands) {
        if (command.controlStep == kNodeCommandStep || command.requestId == 0) {
            continue;
        }
        rtdb::ControlResult refused = rtdb::ControlResult::empty();
        refused.CTRLSIGNALID = command.CTRLSIGNALID;
        refused.controlStep = command.controlStep;
        refused.resultCode = 1; // Rejected
        refused.CURRENTTIMETAG = nowWall;
        refused.source = rtdb::ControlResultSourceScada;
        refused.ticketId = command.ticketId;
        refused.ticketItem = command.ticketItem;
        refused.requestId = command.requestId;
        rtdb::copyUtf8Field("备机与主机同步通道未就绪", refused.reason, sizeof(refused.reason));
        realtime.writeControlResult(refused);
    }
}

void StateRelay::tick(qint64 nowMs, bool rolesResolved, bool localPrimary, netbus::NetBus *bus,
                      const QString &process)
{
    ensureCursorsReady();
    const bool wasPrimary = m_localPrimary;
    m_rolesResolved = rolesResolved;
    m_localPrimary = localPrimary;
    const bool forwarding = rolesResolved && !localPrimary;
    if (!forwarding) {
        m_wantedHolds.clear();
        m_holdAssembly.reset();
    }
    if (localPrimary && !wasPrimary && m_cursorsReady) {
        // 切为主机时跳过旧队列；由未定/断链切回备机时不盲跳队尾，避免吞掉窗口期内备机人机发出的请求。
        rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
        m_ackCursor = realtime.cursorAtEnd(rtdb::kQueueAck);
        m_commandCursor = realtime.cursorAtEnd(rtdb::kQueueCommand);
        m_manualCursor = realtime.cursorAtEnd(rtdb::kQueueManual);
    }
    m_forwarding = forwarding;
    const bool relaying = rolesResolved && localPrimary;
    if (relaying && !m_relaying) {
        // 刚成为主机：只转之后的结论。
        m_resultCursor = rtdb::RtdbMng::instance().cursorAtEnd(rtdb::kQueueControlResult);
    }
    m_relaying = relaying;
    if (forwarding) {
        forward(bus, process);
        reconcileHolds(nowMs);
    } else if (relaying) {
        sendHolds(nowMs, bus, process);
        relayResults(bus, process);
    } else if (!localPrimary && rtdb::RtdbMng::instance().nodeRole() == rtdb::NodeRoleStandby) {
        // 本机为备机但与主机同步链路暂未就绪：对备机下发的遥控立即写回拒绝结论，防止人机静默挂死。
        rejectStandbyCommands();
    }
}

void StateRelay::relayResults(netbus::NetBus *bus, const QString &process)
{
    std::uint64_t lost = 0;
    std::vector<rtdb::ControlResult> results;
    rtdb::RtdbMng::instance().readControlResultSince(&m_resultCursor, &results, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::ControlResult &result : results) {
        // 只转 scada 写的、带请求编号的结论；前置的回执是给本机 scada 的。
        if (result.source != rtdb::ControlResultSourceScada || result.requestId == 0) {
            continue;
        }
        if (send(kTagResult, encodeResult(result), bus, process)) {
            m_stats.resultsRelayed += 1;
        }
    }
}

void StateRelay::forward(netbus::NetBus *bus, const QString &process)
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::uint64_t lost = 0;
    std::vector<rtdb::AckValue> acks;
    realtime.readAckSince(&m_ackCursor, &acks, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::AckValue &ack : acks) {
        const QByteArray bytes = encodeAck(ack);
        if (!m_injected.contains(bytes) && send(kTagAck, bytes, bus, process)) {
            m_stats.acksForwarded += 1;
        }
    }
    std::vector<rtdb::CommandValue> commands;
    realtime.readCommandSince(&m_commandCursor, &commands, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::CommandValue &command : commands) {
        const QByteArray bytes = encodeCommand(command);
        if (command.controlStep != kNodeCommandStep && !m_injected.contains(bytes)
            && send(kTagCommand, bytes, bus, process)) {
            m_stats.commandsForwarded += 1;
        }
    }
    std::vector<rtdb::ManualCommand> manuals;
    realtime.readManualSince(&m_manualCursor, &manuals, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::ManualCommand &manual : manuals) {
        const QByteArray bytes = encodeManual(manual);
        if (!m_injected.contains(bytes) && send(kTagManual, bytes, bus, process)) {
            m_stats.manualForwarded += 1;
        }
    }
}

void StateRelay::sendHolds(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    if (nowMs - m_lastHoldsScanMs < kHoldsScanMs) {
        return;
    }
    m_lastHoldsScanMs = nowMs;
    QByteArray body;
    QDataStream out(&body, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << readHolds();
    if (body == m_lastHolds && nowMs - m_lastHoldsMs < kHoldsRefreshMs) {
        return;
    }
    m_holdGeneration += 1;
    const quint32 total = static_cast<quint32>(body.size());
    bool allSent = true;
    for (int offset = 0; offset < body.size(); offset += kHoldChunkBytes) {
        const int length = qMin(kHoldChunkBytes, body.size() - offset);
        QByteArray frame;
        QDataStream chunkOut(&frame, QIODevice::WriteOnly);
        chunkOut.setVersion(QDataStream::Qt_5_6);
        chunkOut << kHoldChunkMagic << m_holdGeneration << total << static_cast<quint32>(offset)
                 << body.mid(offset, length);
        if (!send(kTagHolds, frame, bus, process)) {
            allSent = false;
            break;
        }
    }
    if (allSent) {
        m_lastHolds = body;
        m_lastHoldsMs = nowMs;
        m_stats.holdListsSent += 1;
    }
}

void StateRelay::handleMessage(const QByteArray &payload)
{
    if (!isRelayMessage(payload) || !m_rolesResolved) {
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    const char tag = payload.at(1);
    if (tag == kTagHolds) {
        if (!m_localPrimary) {
            applyHolds(payload);
        }
        return;
    }
    if (tag == kTagResult) {
        // 主机的遥控结论写进备机的结果队列，人机按请求编号读。备机的 scada 取到时跳过（source 为 scada）。
        rtdb::ControlResult result;
        if (!m_localPrimary && decodeResult(payload, &result)
            && result.source == rtdb::ControlResultSourceScada
            && realtime.writeControlResult(result) == rtdb::kOk) {
            m_stats.resultsInjected += 1;
        }
        return;
    }
    // 转来的请求只由主机收下。
    if (!m_localPrimary) {
        return;
    }
    bool injected = false;
    QByteArray signature;
    if (tag == kTagAck) {
        rtdb::AckValue ack;
        if (decodeAck(payload, &ack) && realtime.writeAck(ack) == rtdb::kOk) {
            injected = true;
            signature = encodeAck(ack);
        }
    } else if (tag == kTagCommand) {
        rtdb::CommandValue command;
        if (decodeCommand(payload, &command) && command.controlStep != kNodeCommandStep
            && acceptCommandRequestId(command.requestId)
            && realtime.writeCommand(command) == rtdb::kOk) {
            injected = true;
            signature = encodeCommand(command);
        }
    } else if (tag == kTagManual) {
        rtdb::ManualCommand manual;
        if (decodeManual(payload, &manual) && realtime.writeManual(manual) == rtdb::kOk) {
            injected = true;
            signature = encodeManual(manual);
        }
    }
    if (injected) {
        remember(signature);
        m_stats.requestsInjected += 1;
    }
}

void StateRelay::applyHolds(const QByteArray &payload)
{
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint64 generation = 0;
    quint32 total = 0;
    quint32 offset = 0;
    QByteArray chunk;
    in >> magic >> generation >> total >> offset >> chunk;
    if (in.status() != QDataStream::Ok || !in.atEnd() || magic != kHoldChunkMagic
        || generation == 0 || total == 0 || total > kMaxHoldBytes || chunk.isEmpty()
        || offset > total || static_cast<quint32>(chunk.size()) > total - offset) {
        return;
    }
    if (generation < m_holdAssembly.generation) {
        return;
    }
    if (generation > m_holdAssembly.generation) {
        m_holdAssembly.reset();
        m_holdAssembly.generation = generation;
        m_holdAssembly.total = total;
        m_holdAssembly.buffer = QByteArray(static_cast<int>(total), '\0');
    }
    if (m_holdAssembly.completed || total != m_holdAssembly.total) {
        return;
    }
    const quint32 end = offset + static_cast<quint32>(chunk.size());
    const QMap<quint32, quint32>::const_iterator next = m_holdAssembly.spans.upperBound(offset);
    if (next != m_holdAssembly.spans.constBegin()) {
        QMap<quint32, quint32>::const_iterator prev = next;
        --prev;
        if (prev.value() > offset) {
            return;
        }
    }
    if (next != m_holdAssembly.spans.constEnd() && next.key() < end) {
        return;
    }
    std::memcpy(m_holdAssembly.buffer.data() + offset, chunk.constData(),
                static_cast<std::size_t>(chunk.size()));
    m_holdAssembly.spans.insert(offset, end);
    m_holdAssembly.received += static_cast<quint32>(chunk.size());
    if (m_holdAssembly.received == m_holdAssembly.total) {
        m_wantedHolds = m_holdAssembly.buffer;
        m_holdAssembly.buffer.clear();
        m_holdAssembly.spans.clear();
        m_holdAssembly.completed = true;
        m_lastHoldsScanMs = -kHoldsScanMs;
    }
}

void StateRelay::reconcileHolds(qint64 nowMs)
{
    if (m_wantedHolds.isEmpty() || nowMs - m_lastHoldsScanMs < kHoldsScanMs) {
        return;
    }
    m_lastHoldsScanMs = nowMs;
    QDataStream in(m_wantedHolds);
    in.setVersion(QDataStream::Qt_5_6);
    HoldMap wanted;
    in >> wanted;
    if (in.status() != QDataStream::Ok) {
        m_wantedHolds.clear();
        return;
    }
    const HoldMap current = readHolds();
    for (HoldMap::const_iterator it = wanted.constBegin(); it != wanted.constEnd(); ++it) {
        if (current.value(it.key(), rtdb::ManualStateNone) != it.value()) {
            setHold(it.key().first, it.key().second, it.value());
            m_stats.holdChanges += 1;
        }
    }
    for (HoldMap::const_iterator it = current.constBegin(); it != current.constEnd(); ++it) {
        if (!wanted.contains(it.key())) {
            setHold(it.key().first, it.key().second, rtdb::ManualStateNone);
            m_stats.holdChanges += 1;
        }
    }
}

}  // namespace standby
}  // namespace arp
