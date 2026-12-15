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
const int kMaxRetryQueue = 256;
const qint64 kDefaultCommandMaxAgeMs = 15000;
const qint64 kHoldsScanMs = 250;
const qint64 kHoldsFallbackScanMs = 5000;
const qint64 kHoldsActiveWindowMs = 1500;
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

QByteArray encodeCommand(const rtdb::CommandValue &value, qint64 relayedMs)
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
           << textBytes(value.sourceName, sizeof(value.sourceName))
           << static_cast<qint64>(value.CURRENTTIMETAG) << relayedMs
           << static_cast<qint64>(value.targetKind)
           << textBytes(value.peerEndpoint, sizeof(value.peerEndpoint))
           << QByteArray(reinterpret_cast<const char *>(value.rawFrame),
                         static_cast<int>(value.rawFrameLen <= sizeof(value.rawFrame)
                                              ? value.rawFrameLen
                                              : sizeof(value.rawFrame)));
    return out;
}

QByteArray commandSignature(const rtdb::CommandValue &value)
{
    // 指纹不包含转发时刻 relayedMs，保证角色翻转防回环匹配一致。
    return encodeCommand(value, 0);
}

bool decodeCommand(const QByteArray &payload, rtdb::CommandValue *out, qint64 *relayedMs)
{
    *out = rtdb::CommandValue();
    if (relayedMs != nullptr) {
        *relayedMs = 0;
    }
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
        || !readField(in, out->sourceName, sizeof(out->sourceName))) {
        return false;
    }
    qint64 currentTimeTag = 0;
    qint64 sentMs = 0;
    qint64 targetKind = 0;
    if (!in.atEnd()) {
        in >> currentTimeTag >> sentMs;
        if (in.status() != QDataStream::Ok) {
            return false;
        }
        if (!in.atEnd()) {
            in >> targetKind;
            if (in.status() != QDataStream::Ok) {
                return false;
            }
            if (!in.atEnd()) {
                if (!readField(in, out->peerEndpoint, sizeof(out->peerEndpoint))) {
                    return false;
                }
                QByteArray rawFrame;
                in >> rawFrame;
                if (in.status() != QDataStream::Ok || !in.atEnd()) {
                    return false;
                }
                out->rawFrameLen = rtdb::copyRawFrame(rawFrame.constData(),
                                                      static_cast<std::size_t>(rawFrame.size()),
                                                      out->rawFrame, sizeof(out->rawFrame));
            }
        }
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
    out->CURRENTTIMETAG = currentTimeTag;
    out->targetKind = targetKind;
    if (relayedMs != nullptr) {
        *relayedMs = sentMs;
    }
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
           << static_cast<qint64>(value.requestId)
           << static_cast<qint64>(value.targetKind)
           << textBytes(value.peerEndpoint, sizeof(value.peerEndpoint))
           << QByteArray(reinterpret_cast<const char *>(value.txFrame),
                         static_cast<int>(value.txFrameLen <= sizeof(value.txFrame)
                                              ? value.txFrameLen
                                              : sizeof(value.txFrame)))
           << QByteArray(reinterpret_cast<const char *>(value.rxFrame),
                         static_cast<int>(value.rxFrameLen <= sizeof(value.rxFrame)
                                              ? value.rxFrameLen
                                              : sizeof(value.rxFrame)));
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
    qint64 targetKind = 0;
    in >> requestId;
    if (in.status() != QDataStream::Ok) {
        return false;
    }
    if (!in.atEnd()) {
        in >> targetKind;
        if (in.status() != QDataStream::Ok) {
            return false;
        }
        if (!in.atEnd()) {
            if (!readField(in, out->peerEndpoint, sizeof(out->peerEndpoint))) {
                return false;
            }
            QByteArray tx;
            QByteArray rx;
            in >> tx >> rx;
            if (in.status() != QDataStream::Ok || !in.atEnd()) {
                return false;
            }
            out->txFrameLen = rtdb::copyRawFrame(tx.constData(), static_cast<std::size_t>(tx.size()),
                                                 out->txFrame, sizeof(out->txFrame));
            out->rxFrameLen = rtdb::copyRawFrame(rx.constData(), static_cast<std::size_t>(rx.size()),
                                                 out->rxFrame, sizeof(out->rxFrame));
        }
    }
    out->CTRLSIGNALID = ctrlId;
    out->controlStep = step;
    out->resultCode = resultCode;
    out->CURRENTTIMETAG = timeTag;
    out->source = source;
    out->ticketId = ticketId;
    out->ticketItem = ticketItem;
    out->requestId = requestId;
    out->targetKind = targetKind;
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
// 槽位已存在且设置成功返回 true；断面尚未到达导致暂时设不上时返回 false，供备机后续重试。
bool setHold(int type, qint64 id, int state)
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (type == rtdb::ManualPointAnalog) {
        rtdb::AnalogValue value;
        if (realtime.readYc(id, &value)) {
            return realtime.setManualYc(value, state) == rtdb::kOk;
        }
        return false;
    }
    if (type == rtdb::ManualPointDigital) {
        rtdb::DigitalValue value;
        if (realtime.readYx(id, &value)) {
            return realtime.setManualYx(value, state) == rtdb::kOk;
        }
        return false;
    }
    if (type == rtdb::ManualPointPower) {
        rtdb::PowerValue value;
        if (realtime.readPower(id, &value)) {
            return realtime.setManualPower(value, state) == rtdb::kOk;
        }
        return false;
    }
    return true;
}

}  // namespace

StateRelay::StateRelay()
    : m_rolesResolved(false)
    , m_localPrimary(false)
    , m_forwarding(false)
    , m_cursorsReady(false)
    , m_relaying(false)
    , m_primaryManualCursorReady(false)
    , m_holdsDirty(true)
    , m_holdsPendingReconcile(false)
    , m_holdsActiveUntilMs(0)
    , m_holdGeneration(0)
    , m_lastHoldsMs(-kHoldsRefreshMs)
    , m_lastHoldsScanMs(-kHoldsFallbackScanMs)
    , m_commandMaxAgeMs(kDefaultCommandMaxAgeMs)
    , m_retryQueue()
{
}

bool StateRelay::isRelayMessage(const QByteArray &payload)
{
    return payload.size() >= 2 && payload.at(0) == kPrefix;
}

void StateRelay::setCommandMaxAgeMs(qint64 maxAgeMs)
{
    if (maxAgeMs > 0) {
        m_commandMaxAgeMs = maxAgeMs;
    }
}

const StateRelayStats &StateRelay::stats() const
{
    return m_stats;
}

int StateRelay::pendingForwardCount() const
{
    return m_retryQueue.size();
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
    rtdb::WriteStatus ackSt = rtdb::kNotOpen;
    rtdb::WriteStatus cmdSt = rtdb::kNotOpen;
    rtdb::WriteStatus manSt = rtdb::kNotOpen;
    const rtdb::QueueCursor ackCur = realtime.cursorAtEnd(rtdb::kQueueAck, &ackSt);
    const rtdb::QueueCursor cmdCur = realtime.cursorAtEnd(rtdb::kQueueCommand, &cmdSt);
    const rtdb::QueueCursor manCur = realtime.cursorAtEnd(rtdb::kQueueManual, &manSt);
    // 加锁超时等错误时 cursorAtEnd 返回 next=0，决不能置就绪，防止从 0 重放整段历史遥控命令。
    if (ackSt != rtdb::kOk || cmdSt != rtdb::kOk || manSt != rtdb::kOk) {
        return;
    }
    m_ackCursor = ackCur;
    m_commandCursor = cmdCur;
    m_manualCursor = manCur;
    m_cursorsReady = true;
}

void StateRelay::writeLocalRefusal(const rtdb::CommandValue &command, const char *reason,
                                   bool timedOut)
{
    if (command.controlStep == kNodeCommandStep || command.requestId == 0) {
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (!realtime.isOpen()) {
        return;
    }
    rtdb::ControlResult refused = rtdb::ControlResult::empty();
    refused.CTRLSIGNALID = command.CTRLSIGNALID;
    refused.targetKind = command.targetKind;
    refused.controlStep = command.controlStep;
    refused.resultCode = timedOut ? 2 : 1;  // 2=Timeout, 1=Rejected
    refused.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    refused.source = rtdb::ControlResultSourceScada;
    refused.ticketId = command.ticketId;
    refused.ticketItem = command.ticketItem;
    refused.requestId = command.requestId;
    rtdb::copyUtf8Field(reason, refused.reason, sizeof(refused.reason));
    realtime.writeControlResult(refused);
}

void StateRelay::abortPendingCommands(const char *reason, bool timedOut)
{
    QQueue<PendingForward> kept;
    while (!m_retryQueue.isEmpty()) {
        const PendingForward item = m_retryQueue.dequeue();
        if (item.isCommand) {
            writeLocalRefusal(item.command, reason, timedOut);
            m_stats.lost += 1;
        } else {
            kept.enqueue(item);
        }
    }
    m_retryQueue = kept;
}

void StateRelay::enqueueRetry(const PendingForward &item)
{
    if (m_retryQueue.size() >= kMaxRetryQueue) {
        m_stats.lost += 1;
        if (item.isCommand) {
            writeLocalRefusal(item.command, "备机转发重发队列满，已拒绝", false);
        }
        return;
    }
    m_retryQueue.enqueue(item);
}

void StateRelay::drainRetryQueue(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    const qint64 nowWall = QDateTime::currentMSecsSinceEpoch();
    while (!m_retryQueue.isEmpty()) {
        PendingForward &head = m_retryQueue.head();
        if (head.isCommand) {
            const bool monoExpired = (nowMs >= head.enqueuedMs)
                && ((nowMs - head.enqueuedMs) > m_commandMaxAgeMs);
            const bool wallExpired = head.command.CURRENTTIMETAG > 0
                && (((nowWall >= head.command.CURRENTTIMETAG)
                     && ((nowWall - head.command.CURRENTTIMETAG) > m_commandMaxAgeMs))
                    || ((head.command.CURRENTTIMETAG > nowWall)
                        && ((head.command.CURRENTTIMETAG - nowWall) > m_commandMaxAgeMs)));
            if (monoExpired || wallExpired) {
                const PendingForward expired = m_retryQueue.dequeue();
                m_stats.expiredCommands += 1;
                writeLocalRefusal(expired.command, "备机转发遥控超时失效", true);
                continue;
            }
        }
        QByteArray wire = head.body;
        if (head.isCommand) {
            wire = encodeCommand(head.command, nowWall);
        }
        if (!send(head.tag, wire, bus, process)) {
            break;
        }
        const PendingForward sent = m_retryQueue.dequeue();
        m_stats.retriedForwards += 1;
        if (sent.tag == kTagAck) {
            m_stats.acksForwarded += 1;
        } else if (sent.tag == kTagCommand) {
            m_stats.commandsForwarded += 1;
        } else if (sent.tag == kTagManual) {
            m_stats.manualForwarded += 1;
        }
    }
}

void StateRelay::rejectStandbyCommands()
{
    abortPendingCommands("备机与主机同步通道未就绪", false);
    if (!m_cursorsReady) {
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (!realtime.isOpen()) {
        return;
    }
    std::uint64_t lost = 0;
    std::vector<rtdb::CommandValue> commands;
    realtime.readCommandSince(&m_commandCursor, &commands, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::CommandValue &command : commands) {
        writeLocalRefusal(command, "备机与主机同步通道未就绪", false);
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
    if (localPrimary && !wasPrimary) {
        // 本机升主：若之前备机有未发出的遥控重发项，立即拒掉并清空重发缓冲，由人机在主机重新发起。
        abortPendingCommands("节点主备角色已切换，请重新操作", false);
        m_retryQueue.clear();
        if (m_cursorsReady) {
            // 切为主机时跳过旧队列；必须核查返回状态，失败则退回未就绪并在下轮重试。
            rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
            rtdb::WriteStatus ackSt = rtdb::kNotOpen;
            rtdb::WriteStatus cmdSt = rtdb::kNotOpen;
            rtdb::WriteStatus manSt = rtdb::kNotOpen;
            const rtdb::QueueCursor ackCur = realtime.cursorAtEnd(rtdb::kQueueAck, &ackSt);
            const rtdb::QueueCursor cmdCur = realtime.cursorAtEnd(rtdb::kQueueCommand, &cmdSt);
            const rtdb::QueueCursor manCur = realtime.cursorAtEnd(rtdb::kQueueManual, &manSt);
            if (ackSt == rtdb::kOk && cmdSt == rtdb::kOk && manSt == rtdb::kOk) {
                m_ackCursor = ackCur;
                m_commandCursor = cmdCur;
                m_manualCursor = manCur;
            } else {
                m_cursorsReady = false;
            }
        }
    }
    m_forwarding = forwarding;
    const bool wantRelaying = rolesResolved && localPrimary;
    if (wantRelaying && !m_relaying) {
        // 刚成为主机：只转之后的结论；cursorAtEnd 失败时下轮重试，不从 0 重放旧结论。
        rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
        rtdb::WriteStatus resSt = rtdb::kNotOpen;
        rtdb::WriteStatus manSt = rtdb::kNotOpen;
        const rtdb::QueueCursor resCur = realtime.cursorAtEnd(rtdb::kQueueControlResult, &resSt);
        const rtdb::QueueCursor manCur = realtime.cursorAtEnd(rtdb::kQueueManual, &manSt);
        if (resSt == rtdb::kOk) {
            m_resultCursor = resCur;
            m_relaying = true;
            m_holdsDirty = true;
            m_lastHoldsScanMs = nowMs - kHoldsFallbackScanMs;
            if (manSt == rtdb::kOk) {
                m_primaryManualCursor = manCur;
                m_primaryManualCursorReady = true;
            } else {
                m_primaryManualCursorReady = false;
            }
        }
    } else if (!wantRelaying) {
        m_relaying = false;
        m_primaryManualCursorReady = false;
    }
    if (forwarding) {
        if (m_cursorsReady) {
            forward(nowMs, bus, process);
        }
        reconcileHolds(nowMs);
    } else if (m_relaying) {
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

void StateRelay::forward(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    drainRetryQueue(nowMs, bus, process);
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::uint64_t lost = 0;
    std::vector<rtdb::AckValue> acks;
    realtime.readAckSince(&m_ackCursor, &acks, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::AckValue &ack : acks) {
        const QByteArray bytes = encodeAck(ack);
        if (m_injected.contains(bytes)) {
            continue;
        }
        if (m_retryQueue.isEmpty() && send(kTagAck, bytes, bus, process)) {
            m_stats.acksForwarded += 1;
        } else {
            PendingForward item;
            item.tag = kTagAck;
            item.body = bytes;
            item.enqueuedMs = nowMs;
            enqueueRetry(item);
        }
    }
    std::vector<rtdb::CommandValue> commands;
    realtime.readCommandSince(&m_commandCursor, &commands, kReadBatch, &lost);
    m_stats.lost += lost;
    const qint64 nowWall = QDateTime::currentMSecsSinceEpoch();
    for (rtdb::CommandValue command : commands) {
        if (command.controlStep == kNodeCommandStep) {
            continue;
        }
        if (command.CURRENTTIMETAG == 0) {
            command.CURRENTTIMETAG = nowWall;
        }
        const QByteArray sig = commandSignature(command);
        if (m_injected.contains(sig)) {
            continue;
        }
        if (((nowWall >= command.CURRENTTIMETAG)
             && ((nowWall - command.CURRENTTIMETAG) > m_commandMaxAgeMs))
            || ((command.CURRENTTIMETAG > nowWall)
                && ((command.CURRENTTIMETAG - nowWall) > m_commandMaxAgeMs))) {
            m_stats.expiredCommands += 1;
            writeLocalRefusal(command, "备机转发遥控已过期，拒绝发送", true);
            continue;
        }
        const QByteArray wire = encodeCommand(command, nowWall);
        if (m_retryQueue.isEmpty() && send(kTagCommand, wire, bus, process)) {
            m_stats.commandsForwarded += 1;
        } else {
            PendingForward item;
            item.tag = kTagCommand;
            item.body = wire;
            item.enqueuedMs = nowMs;
            item.isCommand = true;
            item.command = command;
            enqueueRetry(item);
        }
    }
    std::vector<rtdb::ManualCommand> manuals;
    realtime.readManualSince(&m_manualCursor, &manuals, kReadBatch, &lost);
    m_stats.lost += lost;
    for (const rtdb::ManualCommand &manual : manuals) {
        const QByteArray bytes = encodeManual(manual);
        if (m_injected.contains(bytes)) {
            continue;
        }
        if (m_retryQueue.isEmpty() && send(kTagManual, bytes, bus, process)) {
            m_stats.manualForwarded += 1;
        } else {
            PendingForward item;
            item.tag = kTagManual;
            item.body = bytes;
            item.enqueuedMs = nowMs;
            enqueueRetry(item);
        }
    }
}

void StateRelay::sendHolds(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (!m_primaryManualCursorReady) {
        rtdb::WriteStatus st = rtdb::kNotOpen;
        const rtdb::QueueCursor cur = realtime.cursorAtEnd(rtdb::kQueueManual, &st);
        if (st == rtdb::kOk) {
            m_primaryManualCursor = cur;
            m_primaryManualCursorReady = true;
        }
    }
    if (m_primaryManualCursorReady) {
        std::vector<rtdb::ManualCommand> manuals;
        std::uint64_t lost = 0;
        realtime.readManualSince(&m_primaryManualCursor, &manuals, kReadBatch, &lost);
        if (!manuals.empty() || lost > 0) {
            m_holdsDirty = true;
            m_holdsActiveUntilMs = nowMs + kHoldsActiveWindowMs;
        }
    }
    const bool active = m_holdsDirty || (nowMs <= m_holdsActiveUntilMs);
    const qint64 minInterval = active ? kHoldsScanMs : kHoldsFallbackScanMs;
    if (nowMs - m_lastHoldsScanMs < minInterval) {
        return;
    }
    m_lastHoldsScanMs = nowMs;
    m_holdsDirty = false;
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
        qint64 relayedMs = 0;
        if (decodeCommand(payload, &command, &relayedMs)
            && command.controlStep != kNodeCommandStep) {
            const qint64 nowWall = QDateTime::currentMSecsSinceEpoch();
            const bool cmdExpired = command.CURRENTTIMETAG > 0
                && (((nowWall >= command.CURRENTTIMETAG)
                     && ((nowWall - command.CURRENTTIMETAG) > m_commandMaxAgeMs))
                    || ((command.CURRENTTIMETAG > nowWall)
                        && ((command.CURRENTTIMETAG - nowWall) > m_commandMaxAgeMs)));
            const bool relayExpired = relayedMs > 0
                && (((nowWall >= relayedMs) && ((nowWall - relayedMs) > m_commandMaxAgeMs))
                    || ((relayedMs > nowWall) && ((relayedMs - nowWall) > m_commandMaxAgeMs)));
            if (cmdExpired || relayExpired) {
                m_stats.expiredCommands += 1;
                // 主机侧直接回写超时拒绝结论（由 relayResults 经总线带回备机），不注入命令队列。
                writeLocalRefusal(command, "转发遥控命令已过期，拒绝执行", true);
                return;
            }
            if (acceptCommandRequestId(command.requestId)
                && realtime.writeCommand(command) == rtdb::kOk) {
                injected = true;
                signature = commandSignature(command);
            }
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
        const bool changed = m_wantedHolds.isEmpty() || (m_wantedHolds != m_holdAssembly.buffer);
        m_wantedHolds = m_holdAssembly.buffer;
        m_holdAssembly.buffer.clear();
        m_holdAssembly.spans.clear();
        m_holdAssembly.completed = true;
        if (changed) {
            m_holdsPendingReconcile = true;
            m_lastHoldsScanMs = -kHoldsScanMs;
        }
    }
}

void StateRelay::reconcileHolds(qint64 nowMs)
{
    if (m_wantedHolds.isEmpty()) {
        return;
    }
    const qint64 minInterval = m_holdsPendingReconcile ? kHoldsScanMs : kHoldsFallbackScanMs;
    if (nowMs - m_lastHoldsScanMs < minInterval) {
        return;
    }
    m_lastHoldsScanMs = nowMs;
    QDataStream in(m_wantedHolds);
    in.setVersion(QDataStream::Qt_5_6);
    HoldMap wanted;
    in >> wanted;
    if (in.status() != QDataStream::Ok) {
        m_wantedHolds.clear();
        m_holdsPendingReconcile = false;
        return;
    }
    const HoldMap current = readHolds();
    bool allApplied = true;
    for (HoldMap::const_iterator it = wanted.constBegin(); it != wanted.constEnd(); ++it) {
        if (current.value(it.key(), rtdb::ManualStateNone) != it.value()) {
            if (setHold(it.key().first, it.key().second, it.value())) {
                m_stats.holdChanges += 1;
            } else {
                allApplied = false;
            }
        }
    }
    for (HoldMap::const_iterator it = current.constBegin(); it != current.constEnd(); ++it) {
        if (!wanted.contains(it.key())) {
            if (setHold(it.key().first, it.key().second, rtdb::ManualStateNone)) {
                m_stats.holdChanges += 1;
            } else {
                allApplied = false;
            }
        }
    }
    m_holdsPendingReconcile = !allApplied;
}

}  // namespace standby
}  // namespace arp
