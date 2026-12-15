#include "arp/protocol/iec104_slave_session.h"

#include <algorithm>

namespace arp {
namespace protocol {

namespace {

// 命令字节：SCO 的 S/E 位和 DCO 的 S/E 位都在 bit7；SCS 在 bit0；DCS 在 bit0 至 bit1，2 为合。
const quint8 kSelectBit = 0x80;
const quint8 kScsOn = 0x01;
const quint8 kDcsMask = 0x03;
const quint8 kDcsOn = 0x02;
const quint8 kInvalidBit = 0x80;
// 站召唤的 QOI 是 20，组召唤 21..36，应答的传送原因与 QOI 相同。
const quint8 kQoiStation = 20;
const quint8 kQoiLastGroup = 36;
// QCC 的低 6 位：5 为总请求计数量，1..4 为第 1..4 组，应答的传送原因为 37 + 组号。
const quint8 kQccRequestMask = 0x3F;
const quint8 kQccGeneral = 5;
// 流式总召/电度召唤灌入底层低优先级队列的水位，以及单向正向隔离每轮节流帧上限，
// 防止 30 万~100 万点大总召撞穿 8192 队列上限丢 COT 10，或正向隔离瞬时灌爆 1 MiB 套接字发送缓冲。
const int kStreamLowQueueWatermark = 256;
const int kSendOnlyMaxDrainFrames = 128;

int typeOf(const Iec104SlavePoint& point)
{
    switch (point.kind) {
        case Iec104PointSingle:
            return point.hasTime ? M_SP_TB_1 : M_SP_NA_1;
        case Iec104PointDouble:
            return point.hasTime ? M_DP_TB_1 : M_DP_NA_1;
        case Iec104PointNormalized:
            return point.hasTime ? M_ME_TD_1 : M_ME_NA_1;
        case Iec104PointScaled:
            return point.hasTime ? M_ME_TE_1 : M_ME_NB_1;
        case Iec104PointShortFloat:
            return point.hasTime ? M_ME_TF_1 : M_ME_NC_1;
        case Iec104PointIntegrated:
            return point.hasTime ? M_IT_TB_1 : M_IT_NA_1;
    }
    return 0;
}

Iec104Object objectOf(const Iec104SlavePoint& point, Qt::TimeSpec timeSpec, qint64 fallbackNowMs)
{
    Iec104Object object;
    object.pointId = point.pointId;
    const quint8 invalid = point.invalid ? kInvalidBit : 0;
    switch (point.kind) {
        case Iec104PointSingle:
            object.infoByte
                = static_cast<quint8>((point.on ? 0x01 : 0x00) | (point.quality & 0x70) | invalid);
            break;
        case Iec104PointDouble:
            object.infoByte = static_cast<quint8>((point.doublePoint & 0x03)
                                                  | (point.quality & 0x70) | invalid);
            break;
        case Iec104PointNormalized:
        case Iec104PointScaled:
            object.integerValue = point.kind == Iec104PointScaled ? point.scaled : point.normalized;
            object.infoByte = static_cast<quint8>((point.quality & 0x71) | invalid);
            break;
        case Iec104PointShortFloat:
            object.realValue = point.shortFloat;
            object.infoByte = static_cast<quint8>((point.quality & 0x71) | invalid);
            break;
        case Iec104PointIntegrated:
            // BCR 的第 5 字节：顺序号 0..31、CY 0x20、CA 0x40、IV 0x80。
            object.counterValue = point.counter;
            object.infoByte = static_cast<quint8>((point.quality & 0x7F) | invalid);
            break;
    }
    object.absoluteTime = point.time;
    if (point.hasTime) {
        quint8 probe[7];
        if (encodeCp56(point.time, timeSpec, probe) != SessionOk) {
            // 时标无效或超出 CP56Time2a 年份范围（2000..2099）时，用当前时间兜底并置 IV=1，不丢弃该点。
            QDateTime fallback = QDateTime::fromMSecsSinceEpoch(fallbackNowMs, Qt::UTC);
            if (encodeCp56(fallback, timeSpec, probe) != SessionOk) {
                fallback = QDateTime(QDate(2000, 1, 1), QTime(0, 0, 0), Qt::UTC);
            }
            object.absoluteTime = fallback;
            object.timeInvalid = true;
        }
    }
    return object;
}

// 按类型标识、再按信息体地址排序，同类型里地址连续的放在一起。
// 带 CP56Time2a 时标的类型（SOE 等）不按地址重排，配合 stable_sort 保持发生顺序。
struct PointOrder {
    const QVector<Iec104SlavePoint>* points;
    bool operator()(int left, int right) const
    {
        const Iec104SlavePoint& a = points->at(left);
        const Iec104SlavePoint& b = points->at(right);
        const int typeA = typeOf(a);
        const int typeB = typeOf(b);
        if (typeA != typeB) {
            return typeA < typeB;
        }
        if (iec104HasCp56(typeA)) {
            return false;
        }
        return a.pointId < b.pointId;
    }
};

// 一种类型的点组 ASDU：不带时标且地址连续的一段（至少两个）用 SQ=1，放不下就再开一个；
// 带时标的类型（IEC 60870-5-101/104 规定只用 SQ=0）与不连续的点合进 SQ=0 的 ASDU。
void packType(const QVector<Iec104SlavePoint>& points, const QVector<int>& order, int begin,
              int end, int typeId, quint8 cot, quint8 originator, quint16 commonAddress,
              Qt::TimeSpec timeSpec, qint64 nowMs, QVector<QByteArray>* asdus)
{
    const bool allowSequence = !iec104HasCp56(typeId);
    Iec104AsduBuilder singles(typeId, cot, commonAddress, false, timeSpec, originator);
    int i = begin;
    while (i < end) {
        int runEnd = i + 1;
        if (allowSequence) {
            while (runEnd < end
                   && points.at(order.at(runEnd)).pointId
                          == points.at(order.at(runEnd - 1)).pointId + 1) {
                ++runEnd;
            }
        }
        int at = i;
        while (allowSequence && runEnd - at >= 2) {
            Iec104AsduBuilder run(typeId, cot, commonAddress, true, timeSpec, originator);
            while (at < runEnd
                   && run.append(objectOf(points.at(order.at(at)), timeSpec, nowMs))) {
                ++at;
            }
            if (run.count() == 0) {
                ++at;
                continue;
            }
            asdus->append(run.asdu());
        }
        for (; at < runEnd; ++at) {
            const Iec104Object object = objectOf(points.at(order.at(at)), timeSpec, nowMs);
            if (object.pointId > 0xFFFFFFu) {
                continue;
            }
            if (!singles.fits(object)) {
                if (singles.count() > 0) {
                    asdus->append(singles.asdu());
                    singles =
                        Iec104AsduBuilder(typeId, cot, commonAddress, false, timeSpec, originator);
                }
            }
            singles.append(object);
        }
        i = runEnd;
    }
    if (singles.count() > 0) {
        asdus->append(singles.asdu());
    }
}

void packPoints(const QVector<Iec104SlavePoint>& points, quint8 cot, quint8 originator,
                quint16 commonAddress, Qt::TimeSpec timeSpec, qint64 nowMs,
                QVector<QByteArray>* asdus)
{
    QVector<int> order(points.size());
    for (int i = 0; i < points.size(); ++i) {
        order[i] = i;
    }
    PointOrder less;
    less.points = &points;
    std::stable_sort(order.begin(), order.end(), less);
    int begin = 0;
    while (begin < order.size()) {
        const int typeId = typeOf(points.at(order.at(begin)));
        int end = begin + 1;
        while (end < order.size() && typeOf(points.at(order.at(end))) == typeId) {
            ++end;
        }
        packType(points, order, begin, end, typeId, cot, originator, commonAddress, timeSpec,
                 nowMs, asdus);
        begin = end;
    }
}

bool isMonitorType(int typeId)
{
    return typeId < C_SC_NA_1 || typeId == M_EI_NA_1;
}

}  // namespace

Iec104SlavePoint::Iec104SlavePoint()
    : pointId(0)
    , kind(Iec104PointSingle)
    , on(false)
    , doublePoint(0)
    , normalized(0)
    , scaled(0)
    , shortFloat(0)
    , counter(0)
    , invalid(false)
    , quality(0)
    , hasTime(false)
    , time()
{
}

Iec104SlaveCommand::Iec104SlaveCommand()
    : typeId(0)
    , pointId(0)
    , infoByte(0)
    , select(false)
    , on(false)
    , integerValue(0)
    , hasInteger(false)
    , realValue(0)
    , hasReal(false)
    , deactivate(false)
    , originator(0)
    , hasTime(false)
    , timeInvalid(false)
    , asdu()
{
}

Iec104SlaveEvent::Iec104SlaveEvent()
    : kind(Iec104EventNone)
    , qoi(0)
    , command()
{}

Iec104SlaveSession::Iec104SlaveSession(const ProtocolName& name, const CommPortLink& port,
                                       quint16 commonAddress)
    : m_commonAddress(commonAddress)
    , m_session(name)
    , m_events()
    , m_streams()
{
    m_session.setCommPort(port);
    m_session.setCommonAddress(commonAddress);
    m_session.setControlledStation(true);
}

Iec104SlaveSession::~Iec104SlaveSession()
{
}

void Iec104SlaveSession::setTimeoutConfig(const TimeoutConfig& config)
{
    m_session.setTimeoutConfig(config);
}

SessionError Iec104SlaveSession::setWindow(int k, int w)
{
    return m_session.setWindow(k, w);
}

void Iec104SlaveSession::setTimeSpec(Qt::TimeSpec timeSpec)
{
    m_session.setTimeSpec(timeSpec);
}

void Iec104SlaveSession::setDirection(Iec104Direction direction)
{
    m_session.setDirection(direction);
}

bool Iec104SlaveSession::started() const
{
    return m_session.linkState() == LinkStateUp;
}

bool Iec104SlaveSession::connectionLost() const
{
    return m_session.linkState() == LinkStateTimeout;
}

int Iec104SlaveSession::queuedCount() const
{
    return m_session.queuedAsduCount() + pendingStreamCount();
}

int Iec104SlaveSession::highPriorityQueuedCount() const
{
    return m_session.highPriorityQueuedCount();
}

int Iec104SlaveSession::lowPriorityQueuedCount() const
{
    return m_session.lowPriorityQueuedCount() + pendingStreamCount();
}

const Iec104Session& Iec104SlaveSession::session() const
{
    return m_session;
}

int Iec104SlaveSession::pendingStreamCount() const
{
    int total = 0;
    for (std::size_t i = 0; i < m_streams.size(); ++i) {
        const PendingStream& stream = m_streams[i];
        if (stream.nextIndex < stream.asdus.size()) {
            total += stream.asdus.size() - stream.nextIndex;
        }
    }
    return total;
}

void Iec104SlaveSession::cancelStreamsOfType(int typeId)
{
    for (std::deque<PendingStream>::iterator it = m_streams.begin(); it != m_streams.end();) {
        if (it->typeId == typeId) {
            it = m_streams.erase(it);
        } else {
            ++it;
        }
    }
}

void Iec104SlaveSession::enqueueStream(int typeId, const QVector<QByteArray>& asdus, qint64 nowMs)
{
    cancelStreamsOfType(typeId);
    if (asdus.isEmpty()) {
        return;
    }
    PendingStream stream;
    stream.typeId = typeId;
    stream.asdus = asdus;
    stream.nextIndex = 0;
    m_streams.push_back(stream);
    drainStreams(nowMs);
}

void Iec104SlaveSession::drainStreams(qint64 nowMs)
{
    if (connectionLost()) {
        m_streams.clear();
        return;
    }
    if (m_streams.empty()) {
        return;
    }
    const bool sendOnly = m_session.direction() == Iec104SendOnly;
    int pumped = 0;
    while (!m_streams.empty()) {
        PendingStream& front = m_streams.front();
        while (front.nextIndex < front.asdus.size()) {
            if (sendOnly) {
                if (pumped >= kSendOnlyMaxDrainFrames) {
                    m_session.flushQueued(nowMs);
                    return;
                }
            } else if (m_session.lowPriorityQueuedCount() >= kStreamLowQueueWatermark) {
                m_session.flushQueued(nowMs);
                return;
            }
            const SessionError err = m_session.queueAsdu(front.asdus.at(front.nextIndex), nowMs);
            if (err != SessionOk) {
                m_session.flushQueued(nowMs);
                return;
            }
            ++front.nextIndex;
            ++pumped;
        }
        m_streams.pop_front();
    }
    m_session.flushQueued(nowMs);
}

SessionError Iec104SlaveSession::feed(const QByteArray& bytes, qint64 nowMs, int netSide, QVector<QByteArray>* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    const SessionError fed = m_session.feed(bytes, nowMs, netSide);
    Iec104Apdu apdu;
    while (m_session.takeApdu(&apdu)) {
        // STARTDT、STOPDT、TESTFR 的应答已经由会话按被控站角色排好，这里只处理 I 帧的内容。
        if (apdu.format == Iec104FormatI && apdu.error == SessionOk) {
            handleInformation(apdu, nowMs);
        }
    }
    // 处理完本批收到的 I 帧后，先按水位续灌流式总召/电度帧，再利用 N(R) 空位立即续发排队帧。
    drainStreams(nowMs);
    m_session.flushQueued(nowMs);
    appendOutgoing(out);
    return fed;
}

void Iec104SlaveSession::handleInformation(const Iec104Apdu& apdu, qint64 nowMs)
{
    if (apdu.commonAddress != m_commonAddress && apdu.commonAddress != kIec104BroadcastAddress) {
        mirror(apdu.asdu, Iec104CotUnknownCommonAddress, true, nowMs);
        return;
    }
    if (!apdu.knownType || isMonitorType(apdu.typeId) || apdu.typeId == C_RP_NA_1) {
        mirror(apdu.asdu, Iec104CotUnknownType, true, nowMs);
        return;
    }
    // 控制方向与系统命令在 IEC 60870-5-104 中固定为单信息体（SQ=0，数目=1）。
    if (apdu.sequence || apdu.objectCount != 1) {
        mirror(apdu.asdu, Iec104CotUnknownCause, true, nowMs);
        return;
    }
    const bool activation = apdu.cot == Iec104CotActivation;
    const bool deactivation = apdu.cot == Iec104CotDeactivation;
    Iec104SlaveEvent event;
    event.command.typeId = apdu.typeId;
    event.command.pointId = apdu.pointId;
    event.command.infoByte = apdu.infoByte;
    event.command.absoluteTime = apdu.absoluteTime;
    event.command.integerValue = apdu.integerValue;
    event.command.hasInteger = apdu.hasInteger;
    event.command.realValue = apdu.realValue;
    event.command.hasReal = apdu.hasReal;
    event.command.deactivate = deactivation;
    event.command.originator = apdu.originator;
    if (!apdu.objects.isEmpty()) {
        event.command.hasTime = apdu.objects.at(0).hasTime;
        event.command.timeInvalid = apdu.objects.at(0).timeInvalid;
    }
    event.command.asdu = apdu.asdu;
    switch (apdu.typeId) {
        case C_IC_NA_1:
            if (apdu.pointId != 0) {
                mirror(apdu.asdu, Iec104CotUnknownObjectAddress, true, nowMs);
                return;
            }
            if (deactivation) {
                // 撤销总召唤：取消尚未灌入的流式总召余段与已排入低优队列的余帧（含 COT=10 激活终止），并回撤销确认。
                cancelStreamsOfType(C_IC_NA_1);
                m_session.dropLowHeldByCotRange(20, 36);
                m_session.dropLowHeldByTypeAndCot(C_IC_NA_1, Iec104CotActivationTerm);
                mirror(apdu.asdu, Iec104CotDeactivationCon, false, nowMs);
                return;
            }
            if (!activation) {
                break;
            }
            event.kind = Iec104EventGi;
            event.qoi = apdu.infoByte;
            m_events.append(event);
            return;
        case C_CI_NA_1:
            if (apdu.pointId != 0) {
                mirror(apdu.asdu, Iec104CotUnknownObjectAddress, true, nowMs);
                return;
            }
            if (deactivation) {
                cancelStreamsOfType(C_CI_NA_1);
                m_session.dropLowHeldByCotRange(37, 41);
                m_session.dropLowHeldByTypeAndCot(C_CI_NA_1, Iec104CotActivationTerm);
                mirror(apdu.asdu, Iec104CotDeactivationCon, false, nowMs);
                return;
            }
            if (!activation) {
                break;
            }
            event.kind = Iec104EventCounterInterrogation;
            m_events.append(event);
            return;
        case C_CS_NA_1:
            if (apdu.pointId != 0) {
                mirror(apdu.asdu, Iec104CotUnknownObjectAddress, true, nowMs);
                return;
            }
            if (!activation) {
                break;
            }
            event.kind = Iec104EventTimeSync;
            m_events.append(event);
            return;
        case C_RD_NA_1:
            if (apdu.cot != Iec104CotRequest) {
                break;
            }
            event.kind = Iec104EventRead;
            m_events.append(event);
            return;
        case C_TS_TA_1:
            if (apdu.pointId != 0) {
                mirror(apdu.asdu, Iec104CotUnknownObjectAddress, true, nowMs);
                return;
            }
            if (!activation) {
                break;
            }
            // 测试命令按原样确认。
            mirror(apdu.asdu, Iec104CotActivationCon, false, nowMs);
            return;
        default:
            if (!iec104IsCommand(apdu.typeId) || (!activation && !deactivation)) {
                break;
            }
            // 按 IEC 60870-5-104，广播公共地址（0xFFFF）仅可用于总召/对时等系统命令，严禁接受广播遥控/遥调。
            if (apdu.commonAddress == kIec104BroadcastAddress) {
                mirror(apdu.asdu, Iec104CotUnknownCommonAddress, true, nowMs);
                return;
            }
            event.kind = Iec104EventCommand;
            event.command.select = (apdu.infoByte & kSelectBit) != 0;
            if (apdu.typeId == C_SC_NA_1 || apdu.typeId == C_SC_TA_1) {
                event.command.on = (apdu.infoByte & kScsOn) != 0;
            } else if (apdu.typeId == C_DC_NA_1 || apdu.typeId == C_DC_TA_1) {
                // 双命令 DCS 仅允许 1（分）与 2（合）；0 和 3 为 IEC 60870-5-101/104 禁止值，绝不能误判为分闸。
                const quint8 dcs = static_cast<quint8>(apdu.infoByte & kDcsMask);
                if (dcs != 1 && dcs != kDcsOn) {
                    mirror(apdu.asdu,
                           deactivation ? Iec104CotDeactivationCon : Iec104CotActivationCon, true,
                           nowMs);
                    return;
                }
                event.command.on = dcs == kDcsOn;
            } else if (apdu.typeId == C_RC_NA_1 || apdu.typeId == C_RC_TA_1) {
                // 步调节命令 RCS 仅允许 1（降）与 2（升）；0 和 3 为禁止值，协议层直接回否定确认。
                const quint8 rcs = static_cast<quint8>(apdu.infoByte & kDcsMask);
                if (rcs != 1 && rcs != kDcsOn) {
                    mirror(apdu.asdu,
                           deactivation ? Iec104CotDeactivationCon : Iec104CotActivationCon, true,
                           nowMs);
                    return;
                }
                event.command.on = rcs == kDcsOn;
            }
            m_events.append(event);
            return;
    }
    mirror(apdu.asdu, Iec104CotUnknownCause, true, nowMs);
}

SessionError Iec104SlaveSession::mirror(const QByteArray& asdu, quint8 cause, bool negative,
                                        qint64 nowMs)
{
    if (asdu.size() < 3) {
        return SessionBadLength;
    }
    // 回送原 ASDU，只换传送原因（保留测试位），否定时置 P/N 位；控制应答与异常否定走高优先级队列。
    QByteArray reply = asdu;
    const quint8 test = static_cast<quint8>(reply.at(2)) & kIec104CotTest;
    reply[2] = static_cast<char>((cause & 0x3F) | (negative ? kIec104CotNegative : 0) | test);
    return m_session.queueHighPriorityAsdu(reply, nowMs);
}

bool Iec104SlaveSession::takeEvent(Iec104SlaveEvent* out)
{
    if (out == 0 || m_events.isEmpty()) {
        return false;
    }
    *out = m_events.takeFirst();
    return true;
}

SessionError Iec104SlaveSession::onTick(qint64 nowMs, QVector<QByteArray>* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    const SessionTick tick = m_session.onTick(nowMs);
    *out = tick.sendFrames;
    if (m_session.linkState() == LinkStateTimeout) {
        m_streams.clear();
        return m_session.lastError() == SessionOk ? SessionRetryExceeded : m_session.lastError();
    }
    drainStreams(nowMs);
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SlaveSession::queueActivation(int typeId, quint8 qualifier, quint8 cot,
                                                 qint64 nowMs, quint8 originator,
                                                 bool highPriority)
{
    Iec104Object object;
    object.infoByte = qualifier;
    Iec104AsduBuilder builder(typeId, cot, m_commonAddress, false, m_session.timeSpec(),
                              originator);
    if (!builder.append(object)) {
        return SessionRejected;
    }
    return highPriority ? m_session.queueHighPriorityAsdu(builder.asdu(), nowMs)
                        : m_session.queueAsdu(builder.asdu(), nowMs);
}

SessionError Iec104SlaveSession::queuePoints(const QVector<Iec104SlavePoint>& points, quint8 cot,
                                             qint64 nowMs, quint8 originator, bool highPriority)
{
    QVector<QByteArray> asdus;
    packPoints(points, cot, originator, m_commonAddress, m_session.timeSpec(), nowMs, &asdus);
    for (int i = 0; i < asdus.size(); ++i) {
        const SessionError error = highPriority
                                       ? m_session.queueHighPriorityAsdu(asdus.at(i), nowMs)
                                       : m_session.queueAsdu(asdus.at(i), nowMs);
        if (error != SessionOk) {
            return error;
        }
    }
    return SessionOk;
}

SessionError Iec104SlaveSession::answerGeneralInterrogation(quint8 qoi,
                                                            const QVector<Iec104SlavePoint>& points,
                                                            qint64 nowMs, QVector<QByteArray>* out,
                                                            quint8 originator)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    if (qoi < kQoiStation || qoi > kQoiLastGroup) {
        SessionError error = queueActivation(
            C_IC_NA_1, qoi, static_cast<quint8>(Iec104CotActivationCon | kIec104CotNegative),
            nowMs, originator, true);
        appendOutgoing(out);
        return error;
    }
    // 激活确认走高优先级（确保主站立即收到 ACTCON）；数据帧与激活终止封装为流式批次，
    // 按低优先级队列水位逐步灌入，避免超大规模总召撞穿 8192 队列上限而丢弃 COT 10。
    SessionError error = queueActivation(C_IC_NA_1, qoi, Iec104CotActivationCon, nowMs, originator,
                                         true);
    if (error == SessionOk) {
        QVector<QByteArray> asdus;
        // 应答的传送原因与 QOI 相同：站召唤 20，第 n 组 20 + n。
        packPoints(points, qoi, originator, m_commonAddress, m_session.timeSpec(), nowMs, &asdus);
        Iec104Object termObj;
        termObj.infoByte = qoi;
        Iec104AsduBuilder termBuilder(C_IC_NA_1, Iec104CotActivationTerm, m_commonAddress, false,
                                      m_session.timeSpec(), originator);
        if (termBuilder.append(termObj)) {
            asdus.append(termBuilder.asdu());
        }
        enqueueStream(C_IC_NA_1, asdus, nowMs);
    }
    appendOutgoing(out);
    return error;
}

SessionError Iec104SlaveSession::answerCounterInterrogation(
    quint8 qcc, const QVector<Iec104SlavePoint>& counters, qint64 nowMs, QVector<QByteArray>* out,
    quint8 originator)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    const quint8 request = qcc & kQccRequestMask;
    if (request < 1 || request > kQccGeneral) {
        const SessionError error = queueActivation(
            C_CI_NA_1, qcc, static_cast<quint8>(Iec104CotActivationCon | kIec104CotNegative),
            nowMs, originator, true);
        appendOutgoing(out);
        return error;
    }
    SessionError error = queueActivation(C_CI_NA_1, qcc, Iec104CotActivationCon, nowMs, originator,
                                         true);
    if (error == SessionOk) {
        const quint8 cot
            = static_cast<quint8>(request == kQccGeneral ? Iec104CotCounterRequested
                                                         : Iec104CotCounterRequested + request);
        QVector<QByteArray> asdus;
        packPoints(counters, cot, originator, m_commonAddress, m_session.timeSpec(), nowMs, &asdus);
        Iec104Object termObj;
        termObj.infoByte = qcc;
        Iec104AsduBuilder termBuilder(C_CI_NA_1, Iec104CotActivationTerm, m_commonAddress, false,
                                      m_session.timeSpec(), originator);
        if (termBuilder.append(termObj)) {
            asdus.append(termBuilder.asdu());
        }
        enqueueStream(C_CI_NA_1, asdus, nowMs);
    }
    appendOutgoing(out);
    return error;
}

SessionError Iec104SlaveSession::answerRead(const Iec104SlavePoint& point, qint64 nowMs,
                                            QVector<QByteArray>* out, quint8 originator)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    QVector<Iec104SlavePoint> one;
    one.append(point);
    // 单点读应答属于主站显式点名请求，走高优先级避免被自发风暴阻塞。
    const SessionError error = queuePoints(one, Iec104CotRequest, nowMs, originator, true);
    appendOutgoing(out);
    return error;
}

SessionError Iec104SlaveSession::sendChange(const Iec104SlavePoint& point, qint64 nowMs,
                                            QVector<QByteArray>* out)
{
    QVector<Iec104SlavePoint> one;
    one.append(point);
    return sendChanges(one, nowMs, out);
}

SessionError Iec104SlaveSession::sendChanges(const QVector<Iec104SlavePoint>& points, qint64 nowMs,
                                             QVector<QByteArray>* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    const SessionError error = queuePoints(points, Iec104CotSpontaneous, nowMs);
    appendOutgoing(out);
    return error;
}

void Iec104SlaveSession::packChanges(const QVector<Iec104SlavePoint>& points, quint16 commonAddress,
                                     Qt::TimeSpec timeSpec, qint64 nowMs,
                                     QVector<QByteArray>* asdus)
{
    if (asdus == 0) {
        return;
    }
    asdus->clear();
    if (points.isEmpty()) {
        return;
    }
    packPoints(points, Iec104CotSpontaneous, 0, commonAddress, timeSpec, nowMs, asdus);
}

SessionError Iec104SlaveSession::sendPrepackedAsdus(const QVector<QByteArray>& asdus, qint64 nowMs,
                                                    QVector<QByteArray>* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    for (int i = 0; i < asdus.size(); ++i) {
        const SessionError error = m_session.queueAsdu(asdus.at(i), nowMs);
        if (error != SessionOk) {
            appendOutgoing(out);
            return error;
        }
    }
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SlaveSession::sendSinglePointTime(quint32 pointId, bool on,
                                                     const QDateTime& time, qint64 nowMs,
                                                     QVector<QByteArray>* out)
{
    Iec104SlavePoint point;
    point.pointId = pointId;
    point.kind = Iec104PointSingle;
    point.on = on;
    point.hasTime = true;
    point.time = time;
    return sendChange(point, nowMs, out);
}

SessionError Iec104SlaveSession::confirmCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                                QVector<QByteArray>* out)
{
    const quint8 cause = command.deactivate ? Iec104CotDeactivationCon : Iec104CotActivationCon;
    return commandReply(command, static_cast<quint8>(cause | (positive ? 0 : kIec104CotNegative)),
                        nowMs, out);
}

SessionError Iec104SlaveSession::terminateCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                                  QVector<QByteArray>* out)
{
    return commandReply(
        command, static_cast<quint8>(Iec104CotActivationTerm | (positive ? 0 : kIec104CotNegative)),
        nowMs, out);
}

SessionError Iec104SlaveSession::rejectCommand(const Iec104SlaveCommand& command, quint8 cause,
                                               qint64 nowMs, QVector<QByteArray>* out)
{
    return commandReply(command, static_cast<quint8>((cause & 0x3F) | kIec104CotNegative), nowMs,
                        out);
}

SessionError Iec104SlaveSession::commandReply(const Iec104SlaveCommand& command, quint8 cot, qint64 nowMs,
                                              QVector<QByteArray>* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    if (!command.asdu.isEmpty()) {
        const SessionError error = mirror(command.asdu, static_cast<quint8>(cot & 0x3F),
                                          (cot & kIec104CotNegative) != 0, nowMs);
        appendOutgoing(out);
        return error;
    }
    // 没有原始 ASDU（上层自己构造的命令）时按字段重新编，并走高优先级队列。
    Iec104Object object;
    object.pointId = command.pointId;
    object.infoByte = command.infoByte;
    object.integerValue = command.integerValue;
    object.realValue = command.realValue;
    object.absoluteTime = command.absoluteTime;
    Iec104AsduBuilder builder(command.typeId, cot, m_commonAddress, false, m_session.timeSpec(),
                              command.originator);
    if (!builder.append(object)) {
        return SessionRejected;
    }
    const SessionError error = m_session.queueHighPriorityAsdu(builder.asdu(), nowMs);
    appendOutgoing(out);
    return error;
}

void Iec104SlaveSession::appendOutgoing(QVector<QByteArray>* out)
{
    const QVector<QByteArray> queued = m_session.pullOutgoing();
    for (int i = 0; i < queued.size(); ++i) {
        out->append(queued.at(i));
    }
}

}  // namespace protocol
}  // namespace arp
