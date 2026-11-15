#include "state_relay.h"

#include "standby_pair_node.h"

#include <QDataStream>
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

template <typename T>
QByteArray bytesOf(const T &value)
{
    return QByteArray(reinterpret_cast<const char *>(&value), static_cast<int>(sizeof(T)));
}

template <typename T>
bool valueOf(const QByteArray &payload, T *out)
{
    if (payload.size() != 2 + static_cast<int>(sizeof(T))) {
        return false;
    }
    std::memcpy(out, payload.constData() + 2, sizeof(T));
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
    , m_relaying(false)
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

void StateRelay::tick(qint64 nowMs, bool rolesResolved, bool localPrimary, netbus::NetBus *bus,
                      const QString &process)
{
    m_rolesResolved = rolesResolved;
    m_localPrimary = localPrimary;
    const bool forwarding = rolesResolved && !localPrimary;
    if (!forwarding) {
        m_wantedHolds.clear();
    }
    if (forwarding && !m_forwarding) {
        // 刚成为备机：只转之后的请求。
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
        if (send(kTagResult, bytesOf(result), bus, process)) {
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
        const QByteArray bytes = bytesOf(ack);
        if (!m_injected.contains(bytes) && send(kTagAck, bytes, bus, process)) {
            m_stats.acksForwarded += 1;
        }
    }
    std::vector<rtdb::CommandValue> commands;
    realtime.readCommandSince(&m_commandCursor, &commands, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::CommandValue &command : commands) {
        const QByteArray bytes = bytesOf(command);
        if (command.controlStep != kNodeCommandStep && !m_injected.contains(bytes)
            && send(kTagCommand, bytes, bus, process)) {
            m_stats.commandsForwarded += 1;
        }
    }
    std::vector<rtdb::ManualCommand> manuals;
    realtime.readManualSince(&m_manualCursor, &manuals, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::ManualCommand &manual : manuals) {
        const QByteArray bytes = bytesOf(manual);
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
    m_lastHolds = body;
    m_lastHoldsMs = nowMs;
    if (send(kTagHolds, body, bus, process)) {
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
        if (!m_localPrimary && valueOf(payload, &result)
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
    if (tag == kTagAck) {
        rtdb::AckValue ack;
        injected = valueOf(payload, &ack) && realtime.writeAck(ack) == rtdb::kOk;
    } else if (tag == kTagCommand) {
        rtdb::CommandValue command;
        injected = valueOf(payload, &command) && command.controlStep != kNodeCommandStep
            && realtime.writeCommand(command) == rtdb::kOk;
    } else if (tag == kTagManual) {
        rtdb::ManualCommand manual;
        injected = valueOf(payload, &manual) && realtime.writeManual(manual) == rtdb::kOk;
    }
    if (injected) {
        remember(payload.mid(2));
        m_stats.requestsInjected += 1;
    }
}

void StateRelay::applyHolds(const QByteArray &payload)
{
    m_wantedHolds = payload.mid(2);
    m_lastHoldsScanMs = -kHoldsScanMs;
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
