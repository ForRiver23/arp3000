#include "arp/protocol/iec61850_session.h"

#include <QtCore/QDateTime>
#include <QtCore/QSet>

#include <cmath>

namespace arp {
namespace protocol {

namespace {

// NS3000-S RCB 8 步使能顺序：
// 0: RptEna=0, 1: RptID, 2: OptFlds(0x53,0x40), 3: TrgOps(0x44),
// 4: IntgPd, 5: EntryID(仅 BRCB 且有缓存), 6: RptEna=1, 7: GI=1。
enum RcbEnableStep {
    StepDisable = 0,
    StepRptId = 1,
    StepOptFlds = 2,
    StepTrgOps = 3,
    StepIntgPd = 4,
    StepEntryId = 5,
    StepEnable = 6,
    StepGi = 7,
    StepDone = 8
};

// 控制阶段常量（与 arp::scada::control_phase 一致，规约层不依赖 scada 模块）。
const int kControlStepIdle = 0;
const int kControlStepSelected = 1;
const int kControlStepExecuting = 2;
const int kControlStepCancel = 3;
// MMS Initiate 协商并发在途请求数上限（与 encodeMmsInitiateRequest 的 proposedMaxServOutstandingCalling=10 对齐）。
const int kMaxOutstandingRequests = 10;
// BRCB BufOvfl 触发自动 $GI=1 的最小冷却时间（毫秒），防止溢出报告突发引发 GI 风暴。
const qint64 kOvflGiCooldownMs = 1000;

QString stripControlLeaf(const QString& ref)
{
    static const char* const kServices[3] = {"$SBOw", "$Oper", "$Cancel"};
    const QString trimmed = ref.trimmed();
    const int coIdx = trimmed.indexOf(QStringLiteral("$CO$"));
    const int searchFrom = coIdx >= 0 ? (coIdx + 3) : 0;
    for (int i = 0; i < 3; ++i) {
        const QString token = QLatin1String(kServices[i]);
        const int pos = trimmed.indexOf(token, searchFrom);
        if (pos >= 0
            && (pos + token.size() == trimmed.size()
                || trimmed.at(pos + token.size()) == QLatin1Char('$'))) {
            return trimmed.left(pos);
        }
    }
    return trimmed;
}

bool controlObjectMatches(const QString& targetRef, const QString& reportedObj)
{
    if (targetRef.isEmpty() || reportedObj.isEmpty()) {
        return true;
    }
    const QString baseTarget = stripControlLeaf(targetRef);
    const QString baseReported = stripControlLeaf(reportedObj);
    if (baseTarget == baseReported) {
        return true;
    }
    return baseTarget.endsWith(QLatin1Char('/') + baseReported)
           || baseReported.endsWith(QLatin1Char('/') + baseTarget);
}

bool isSgcbTargetRef(const QString& ref)
{
    return ref.contains(QStringLiteral("$SP$SGCB")) || ref.contains(QStringLiteral("$SGCB$"))
           || ref.endsWith(QStringLiteral("$ActSG")) || ref.endsWith(QStringLiteral("$SGCB"));
}

bool normalizeSgcbTarget(const QString& ref, QString* domOut, QString* baseItemOut)
{
    QString dom;
    QString item;
    if (!splitMmsObjectRef(ref.trimmed(), &dom, &item)) {
        return false;
    }
    const int innerSlash = item.lastIndexOf(QLatin1Char('/'));
    if (innerSlash >= 0) {
        item = item.mid(innerSlash + 1);
    }
    const QString suffixes[4] = {QStringLiteral("$ActSG"), QStringLiteral("$NumOfSG"),
                                 QStringLiteral("$EditSG"), QStringLiteral("$CnfEdit")};
    for (int i = 0; i < 4; ++i) {
        if (item.endsWith(suffixes[i])) {
            item = item.left(item.size() - suffixes[i].size());
            break;
        }
    }
    if (item.isEmpty()) {
        return false;
    }
    *domOut = dom;
    *baseItemOut = item;
    return true;
}

bool decodeMmsSgUint(const BerNode& node, quint32* out)
{
    if (out == nullptr || node.isContext(0)) {
        return false;
    }
    if (node.isContext(MmsDataUnsigned)) {
        quint64 v = 0;
        if (node.asUint64(&v) && v <= 0xFFFFFFFFULL) {
            *out = static_cast<quint32>(v);
            return true;
        }
    } else if (node.isContext(MmsDataInteger)) {
        qint64 v = 0;
        if (node.asInt64(&v) && v >= 0 && v <= 0xFFFFFFFFLL) {
            *out = static_cast<quint32>(v);
            return true;
        }
    }
    return false;
}

}  // namespace

Iec61850ClientSession::Iec61850ClientSession(const ProtocolName& name)
    : Session(name)
    , m_ctlNumSeq(0)
{
    m_sides[0].netSide = NetSideA;
    m_sides[1].netSide = NetSideB;
}

Iec61850ClientSession::~Iec61850ClientSession()
{
}

void Iec61850ClientSession::setConfig(const Iec61850SessionConfig& config)
{
    m_config = config;
    resetSide(&m_sides[0]);
    resetSide(&m_sides[1]);
    updateOverallLinkState();
}

const Iec61850SessionConfig& Iec61850ClientSession::config() const
{
    return m_config;
}

void Iec61850ClientSession::setInitialEntryIds(const QHash<QString, QByteArray>& entryIds)
{
    m_entryIds = entryIds;
}

QHash<QString, QByteArray> Iec61850ClientSession::entryIds() const
{
    return m_entryIds;
}

int Iec61850ClientSession::sideIndexOf(int netSide) const
{
    return netSide == NetSideB ? 1 : 0;
}

void Iec61850ClientSession::resetSide(SideState* side)
{
    side->phase = AssocDown;
    side->framer.reset();
    side->cotpReassembly.clear();
    side->maxTpduSize = 1024;
    side->maxOutstandingReqs = kMaxOutstandingRequests;
    side->nextInvokeId = 1;
    side->phaseStartedMs = 0;
    side->lastKeepaliveMs = 0;
    side->missedKeepalives = 0;
    side->currentRcbIndex = 0;
    side->currentRcbStep = StepDisable;
    side->singleRcbTarget = -1;
    side->pendingReqs.clear();
    buildSideRcbs(side);
}

void Iec61850ClientSession::buildSideRcbs(SideState* side)
{
    side->rcbs.clear();
    side->rptIdToRcb.clear();
    const int rcbNo = side->netSide == NetSideB ? m_config.bRcbNo : m_config.aRcbNo;
    QSet<QString> seenRcbKeys;
    for (int i = 0; i < m_config.rcbs.size(); ++i) {
        const Iec61850RcbConfig& src = m_config.rcbs.at(i);
        QString ldName = src.ldName.trimmed();
        QString rawRcb = src.rcbName.trimmed();
        const int slash = rawRcb.lastIndexOf(QLatin1Char('/'));
        if (slash >= 0) {
            if (ldName.isEmpty()) {
                ldName = rawRcb.left(slash).trimmed();
            }
            rawRcb = rawRcb.mid(slash + 1).trimmed();
        }
        if (ldName.isEmpty() || rawRcb.isEmpty()) {
            continue;
        }
        RcbRuntime rt;
        rt.ldName = ldName;
        rt.rcbName = rewriteRcbInstanceName(rawRcb, rcbNo);
        rt.rcbKey = rt.ldName + QLatin1Char('/') + rt.rcbName;
        if (seenRcbKeys.contains(rt.rcbKey)) {
            continue;
        }
        seenRcbKeys.insert(rt.rcbKey);
        rt.dataSetName = src.dataSetName;
        rt.rptId = buildRcbRptId(rt.rcbName, rcbNo);
        rt.buffered = src.buffered;
        rt.intgPdMs = src.intgPdMs > 0 ? src.intgPdMs : (src.buffered ? 180000 : 120000);
        side->rptIdToRcb.insert(rt.rptId, side->rcbs.size());
        side->rcbs.append(rt);
    }
}

void Iec61850ClientSession::queueFrame(int netSide, const QByteArray& tpktFrame)
{
    m_outFrames.append(tpktFrame);
    m_outSides.append(netSide);
}

void Iec61850ClientSession::sendOsiMms(SideState* side, const QByteArray& mmsPdu)
{
    const QByteArray spdu = encodeOsiData(mmsPdu);
    const QVector<QByteArray> frames = encodeSegmentedTpktCotpDt(spdu, side->maxTpduSize);
    for (int i = 0; i < frames.size(); ++i) {
        queueFrame(side->netSide, frames.at(i));
    }
}

quint32 Iec61850ClientSession::allocInvokeId(SideState* side)
{
    for (int guard = 0; guard < 32; ++guard) {
        const quint32 id = side->nextInvokeId++;
        if (side->nextInvokeId == 0) {
            side->nextInvokeId = 1;
        }
        if (!side->pendingReqs.contains(id)) {
            return id;
        }
    }
    return side->nextInvokeId++;
}

bool Iec61850ClientSession::hasPendingKind(const SideState& side, PendingReqKind kind) const
{
    for (QHash<quint32, PendingReq>::const_iterator it = side.pendingReqs.constBegin();
         it != side.pendingReqs.constEnd(); ++it) {
        if (it.value().kind == kind) {
            return true;
        }
    }
    return false;
}

bool Iec61850ClientSession::hasPendingControl(const SideState& side) const
{
    if (m_recentControl.active && m_recentControl.awaitingTermination
        && m_recentControl.netSide == side.netSide) {
        return true;
    }
    for (QHash<quint32, PendingReq>::const_iterator it = side.pendingReqs.constBegin();
         it != side.pendingReqs.constEnd(); ++it) {
        const PendingReqKind k = it.value().kind;
        if (k == ReqControlAttr || k == ReqControlWrite || k == ReqSboRead
            || k == ReqSgcbReadNum || k == ReqSgcbWriteAct || k == ReqSgcbVerifyAct) {
            return true;
        }
    }
    return false;
}

bool Iec61850ClientSession::hasAnyPendingControl() const
{
    if (m_recentControl.active && m_recentControl.awaitingTermination) {
        return true;
    }
    return hasPendingControl(m_sides[0]) || hasPendingControl(m_sides[1]);
}

bool Iec61850ClientSession::hasOutstanding() const
{
    return hasAnyPendingControl();
}

void Iec61850ClientSession::cancelOutstanding()
{
    for (int i = 0; i < 2; ++i) {
        SideState& side = m_sides[i];
        QHash<quint32, PendingReq>::iterator it = side.pendingReqs.begin();
        while (it != side.pendingReqs.end()) {
            const PendingReqKind k = it.value().kind;
            if (k == ReqControlAttr || k == ReqControlWrite || k == ReqSboRead
                || k == ReqSgcbReadNum || k == ReqSgcbWriteAct || k == ReqSgcbVerifyAct) {
                it = side.pendingReqs.erase(it);
            } else {
                ++it;
            }
        }
    }
    m_selection = ControlSelection();
    m_recentControl = RecentControl();
}

void Iec61850ClientSession::readBackRcbRptId(SideState* side, int rcbIndex, qint64 nowMs)
{
    if (rcbIndex < 0 || rcbIndex >= side->rcbs.size()) {
        advanceRcbStep(side, nowMs);
        return;
    }
    const RcbRuntime& rcb = side->rcbs.at(rcbIndex);
    const quint32 inv = allocInvokeId(side);
    PendingReq req;
    req.kind = ReqRcbReadRptId;
    req.invokeId = inv;
    req.sentAtMs = nowMs;
    req.rcbIndex = rcbIndex;
    req.rcbStep = StepRptId;
    side->pendingReqs.insert(inv, req);
    sendOsiMms(side,
               encodeMmsReadRequest(inv, rcb.ldName, rcb.rcbName + QStringLiteral("$RptID")));
}

void Iec61850ClientSession::handleRcbEnableFailure(SideState* side, int rcbIndex, qint64 nowMs)
{
    if (rcbIndex >= 0 && rcbIndex < side->rcbs.size()) {
        side->rcbs[rcbIndex].enabled = false;
        side->rcbs[rcbIndex].lastReportMs = nowMs;
        side->rcbs[rcbIndex].giRetries = 0;
    }
    if (side->singleRcbTarget >= 0) {
        side->singleRcbTarget = -1;
        return;
    }
    ++side->currentRcbIndex;
    side->currentRcbStep = StepDisable;
    startNextRcbStep(side, nowMs);
}

bool Iec61850ClientSession::hasPendingSilentGi(const SideState& side, int rcbIndex) const
{
    for (QHash<quint32, PendingReq>::const_iterator it = side.pendingReqs.constBegin();
         it != side.pendingReqs.constEnd(); ++it) {
        if (it.value().kind == ReqSilentGi && (rcbIndex < 0 || it.value().rcbIndex == rcbIndex)) {
            return true;
        }
    }
    return false;
}

bool Iec61850ClientSession::findPendingControlWrite(const SideState& side,
                                                    quint32* invokeIdOut) const
{
    for (QHash<quint32, PendingReq>::const_iterator it = side.pendingReqs.constBegin();
         it != side.pendingReqs.constEnd(); ++it) {
        if (it.value().kind == ReqControlWrite) {
            if (invokeIdOut != nullptr) {
                *invokeIdOut = it.key();
            }
            return true;
        }
    }
    return false;
}

void Iec61850ClientSession::tryTriggerOverflowGi(SideState* side, int rcbIndex, qint64 nowMs)
{
    if (side->phase != AssocReady || rcbIndex < 0 || rcbIndex >= side->rcbs.size()) {
        return;
    }
    RcbRuntime& rt = side->rcbs[rcbIndex];
    if (!rt.enabled || !rt.pendingOvflGi) {
        return;
    }
    if (hasPendingSilentGi(*side, rcbIndex)
        || side->pendingReqs.size() >= side->maxOutstandingReqs) {
        return;
    }
    if (rt.lastOvflGiMs != 0 && !deadlineReached(nowMs, rt.lastOvflGiMs, kOvflGiCooldownMs)) {
        return;
    }
    rt.pendingOvflGi = false;
    rt.lastOvflGiMs = nowMs;
    rt.lastReportMs = nowMs;
    const quint32 inv = allocInvokeId(side);
    PendingReq req;
    req.kind = ReqSilentGi;
    req.invokeId = inv;
    req.sentAtMs = nowMs;
    req.rcbIndex = rcbIndex;
    side->pendingReqs.insert(inv, req);
    sendOsiMms(side, encodeMmsWriteRequest(inv, rt.ldName, rt.rcbName + QStringLiteral("$GI"),
                                           encodeMmsBool(true)));
}

void Iec61850ClientSession::startAssociation(int netSide, qint64 nowMs)
{
    SideState* side = &m_sides[sideIndexOf(netSide)];
    if (side->phase != AssocDown) {
        return;
    }
    resetSide(side);
    side->phase = AssocWaitCotpCc;
    side->phaseStartedMs = nowMs;
    const quint16 srcRef = static_cast<quint16>(netSide == NetSideB ? 0x0002 : 0x0001);
    queueFrame(side->netSide, encodeTpkt(encodeCotpCr(m_config.osi, srcRef)));
    updateOverallLinkState();
}

void Iec61850ClientSession::startNextRcbStep(SideState* side, qint64 nowMs)
{
    while (side->currentRcbIndex < side->rcbs.size()) {
        const RcbRuntime& rcb = side->rcbs.at(side->currentRcbIndex);
        if (side->currentRcbStep == StepEntryId) {
            const QByteArray saved = m_entryIds.value(rcb.rcbKey);
            if (!rcb.buffered || saved.isEmpty()) {
                side->currentRcbStep = StepEnable;
            }
        }
        if (side->currentRcbStep >= StepDone) {
            side->rcbs[side->currentRcbIndex].enabled = true;
            side->rcbs[side->currentRcbIndex].lastReportMs = nowMs;
            side->rcbs[side->currentRcbIndex].giRetries = 0;
            if (side->singleRcbTarget >= 0) {
                side->singleRcbTarget = -1;
                return;
            }
            ++side->currentRcbIndex;
            side->currentRcbStep = StepDisable;
            continue;
        }

        QString attr;
        QByteArray value;
        switch (side->currentRcbStep) {
            case StepDisable:
                attr = QStringLiteral("$RptEna");
                value = encodeMmsBool(false);
                break;
            case StepRptId:
                attr = QStringLiteral("$RptID");
                value = encodeMmsVisibleString(rcb.rptId);
                break;
            case StepOptFlds:
                attr = QStringLiteral("$OptFlds");
                // BRCB 写完整 10 位掩码 0x7BC0；URCB 按 IEC 61850-8-1 省略 BufOvfl 与 EntryID 位（0x78C0）。
                {
                    quint16 optMask = kOptFldSeqNum | kOptFldTimeOfEntry | kOptFldReasonCode
                                      | kOptFldDataSet | kOptFldConfRev | kOptFldSegmentation;
                    if (rcb.buffered) {
                        optMask |= (kOptFldBufOvfl | kOptFldEntryId);
                    }
                    QByteArray optBytes(2, '\0');
                    optBytes[0] = static_cast<char>((optMask >> 8) & 0xFF);
                    optBytes[1] = static_cast<char>(optMask & 0xFF);
                    value = encodeMmsBitString(optBytes, 6);
                }
                break;
            case StepTrgOps:
                attr = QStringLiteral("$TrgOps");
                // 启用 dchg(0x40) | qchg(0x20) | integrity(0x08) | gi(0x04) = 0x6C，确保品质变化与周期完整性均上送。
                value = encodeMmsBitString(QByteArray::fromHex("6C"), 2);
                break;
            case StepIntgPd:
                attr = QStringLiteral("$IntgPd");
                value = encodeMmsUnsigned(static_cast<quint64>(rcb.intgPdMs));
                break;
            case StepEntryId:
                attr = QStringLiteral("$EntryID");
                value = encodeMmsOctetString(m_entryIds.value(rcb.rcbKey));
                break;
            case StepEnable:
                attr = QStringLiteral("$RptEna");
                value = encodeMmsBool(true);
                break;
            case StepGi:
                attr = QStringLiteral("$GI");
                value = encodeMmsBool(true);
                break;
            default:
                break;
        }
        const quint32 inv = allocInvokeId(side);
        PendingReq req;
        req.kind = ReqRcbStep;
        req.invokeId = inv;
        req.sentAtMs = nowMs;
        req.rcbIndex = side->currentRcbIndex;
        req.rcbStep = side->currentRcbStep;
        side->pendingReqs.insert(inv, req);
        sendOsiMms(side, encodeMmsWriteRequest(inv, rcb.ldName, rcb.rcbName + attr, value));
        return;
    }

    side->phase = AssocReady;
    side->lastKeepaliveMs = nowMs;
    side->missedKeepalives = 0;
    updateOverallLinkState();
}

void Iec61850ClientSession::advanceRcbStep(SideState* side, qint64 nowMs)
{
    ++side->currentRcbStep;
    startNextRcbStep(side, nowMs);
}

void Iec61850ClientSession::handleSpdu(SideState* side, const QByteArray& spdu, qint64 nowMs)
{
    if (side->phase == AssocWaitAssociate) {
        bool accepted = false;
        QByteArray mmsInitResp;
        qint32 maxPdu = 0;
        qint32 maxOut = kMaxOutstandingRequests;
        if (!decodeOsiAssociateResponse(spdu, &accepted, &mmsInitResp) || !accepted
            || !decodeMmsInitiateResponse(mmsInitResp, &maxPdu, &maxOut)) {
            setLastError(SessionRejected);
            failSide(side, nowMs);
            return;
        }
        side->maxOutstandingReqs = qBound(1, static_cast<int>(maxOut), 64);
        side->phase = AssocEnablingRcb;
        side->currentRcbIndex = 0;
        side->currentRcbStep = StepDisable;
        startNextRcbStep(side, nowMs);
        return;
    }

    QByteArray mmsPdu;
    if (!decodeOsiData(spdu, &mmsPdu)) {
        setLastError(SessionBadFrame);
        return;
    }
    handleMmsPdu(side, mmsPdu, nowMs);
}

void Iec61850ClientSession::handleMmsPdu(SideState* side, const QByteArray& mmsPdu, qint64 nowMs)
{
    MmsPduKind kind = MmsUnknown;
    MmsConfirmedRespInfo resp;
    MmsConfirmedErrorInfo err;
    MmsReport report;
    bool isReport = false;
    MmsLastApplError applErr;
    bool isApplError = false;
    MmsCommandTermination cmdTerm;
    bool isCmdTerm = false;
    if (!decodeMmsPdu(mmsPdu, &kind, &resp, &err, &report, &isReport, &applErr, &isApplError,
                      &cmdTerm, &isCmdTerm)) {
        setLastError(SessionBadFrame);
        return;
    }

    if (kind == MmsConfirmedResp) {
        handleConfirmedResp(side, resp, nowMs);
        return;
    }
    if (kind == MmsConfirmedError) {
        handleConfirmedError(side, err, nowMs);
        return;
    }
    if (kind == MmsUnconfirmed) {
        if (isReport) {
            QString rcbKey;
            int matchedRcbIdx = -1;
            const QHash<QString, int>::const_iterator it = side->rptIdToRcb.constFind(report.rptId);
            if (it != side->rptIdToRcb.constEnd()) {
                matchedRcbIdx = it.value();
            } else if (!report.rptId.isEmpty()) {
                for (int r = 0; r < side->rcbs.size(); ++r) {
                    if (side->rcbs.at(r).rcbKey == report.rptId
                        || side->rcbs.at(r).rcbName == report.rptId) {
                        matchedRcbIdx = r;
                        break;
                    }
                }
            }
            if (matchedRcbIdx >= 0 && matchedRcbIdx < side->rcbs.size()) {
                RcbRuntime& rt = side->rcbs[matchedRcbIdx];
                rt.lastReportMs = nowMs;
                rt.giRetries = 0;
                rcbKey = rt.rcbKey;
                if (report.dataSetRef.isEmpty() && !rt.dataSetName.isEmpty()) {
                    report.dataSetRef = rt.dataSetName;
                }
            }
            if (!rcbKey.isEmpty() && !report.entryId.isEmpty() && !report.moreSegmentsFollow) {
                if (m_entryIds.value(rcbKey) != report.entryId) {
                    m_entryIds.insert(rcbKey, report.entryId);
                    Iec61850EntryIdUpdate upd;
                    upd.rcbKey = rcbKey;
                    upd.entryId = report.entryId;
                    m_entryIdUpdates.push_back(upd);
                }
            }
            Iec61850ReportEvent ev;
            ev.netSide = side->netSide;
            ev.rcbKey = rcbKey;
            ev.report = report;
            m_reports.push_back(ev);
            // BRCB 缓存溢出（BufOvfl=true）表明装置已丢弃部分历史事件：按冷却节流自动补发 $GI=1 全量对账。
            if (matchedRcbIdx >= 0 && report.bufOvfl && side->rcbs[matchedRcbIdx].buffered) {
                side->rcbs[matchedRcbIdx].pendingOvflGi = true;
                tryTriggerOverflowGi(side, matchedRcbIdx, nowMs);
            }
        } else if (isApplError) {
            handleApplError(side, applErr, nowMs);
        } else if (isCmdTerm) {
            if (cmdTerm.hasApplError) {
                handleApplError(side, cmdTerm.applError, nowMs);
            } else if (m_recentControl.active && m_recentControl.netSide == side->netSide
                       && controlObjectMatches(m_recentControl.controlFullRef, cmdTerm.cntrlObj)
                       && (cmdTerm.ctlNum == 0 || m_recentControl.ctlNum == 0
                           || cmdTerm.ctlNum == m_recentControl.ctlNum)) {
                // 正向 CommandTermination+ 到达，增强安全控制闭环结束。
                if (m_recentControl.awaitingTermination) {
                    Iec61850ControlEvent ev;
                    ev.ctrlSignalId = m_recentControl.ctrlSignalId;
                    ev.controlStep = m_recentControl.controlStep;
                    ev.success = true;
                    m_controlEvents.push_back(ev);
                }
                m_recentControl = RecentControl();
            }
        }
    }
}

void Iec61850ClientSession::handleApplError(SideState* side, const MmsLastApplError& applErr,
                                            qint64 nowMs)
{
    const QString errDetail = QStringLiteral("LastApplError error=%1 addCause=%2")
                                  .arg(applErr.error)
                                  .arg(applErr.addCause);
    quint32 ctrlInvokeId = 0;
    if (findPendingControlWrite(*side, &ctrlInvokeId)) {
        const PendingReq& pending = side->pendingReqs.value(ctrlInvokeId);
        if ((applErr.cntrlObj.isEmpty()
             || controlObjectMatches(pending.controlFullRef, applErr.cntrlObj))
            && (applErr.ctlNum == 0 || pending.ctlNum == 0
                || applErr.ctlNum == pending.ctlNum)) {
            const PendingReq req = side->pendingReqs.take(ctrlInvokeId);
            m_recentControl.active = false;
            emitControlFailure(req, applErr.addCause, errDetail);
            return;
        }
    }
    const int reqTimeout = m_config.requestTimeoutMs > 0 ? m_config.requestTimeoutMs : 5000;
    if (m_recentControl.active && m_recentControl.netSide == side->netSide
        && !deadlineReached(nowMs, m_recentControl.writtenAtMs, reqTimeout)
        && controlObjectMatches(m_recentControl.controlFullRef, applErr.cntrlObj)
        && (applErr.ctlNum == 0 || m_recentControl.ctlNum == 0
            || applErr.ctlNum == m_recentControl.ctlNum)) {
        // 增强安全控制下 WriteResponse(ok) 之后到达的 LastApplError：补发否定事件并清除选择态。
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = m_recentControl.ctrlSignalId;
        ev.controlStep = m_recentControl.controlStep;
        ev.success = false;
        ev.addCause = applErr.addCause;
        ev.detail = errDetail;
        m_recentControl = RecentControl();
        m_selection.active = false;
        m_controlEvents.push_back(ev);
    } else if (m_selection.active && m_selection.netSide == side->netSide
               && controlObjectMatches(m_selection.baseVarRef, applErr.cntrlObj)) {
        m_selection.active = false;
    }
}

void Iec61850ClientSession::handleConfirmedResp(SideState* side, const MmsConfirmedRespInfo& resp,
                                                qint64 nowMs)
{
    if (!side->pendingReqs.contains(resp.invokeId)) {
        return;
    }
    const PendingReq req = side->pendingReqs.take(resp.invokeId);

    if (req.kind == ReqRcbStep) {
        if (!resp.writeOk) {
            // EntryID 过期或 RptEna=0 失败时清除无效 EntryID 并继续下一步，避免卡死订阅。
            if (req.rcbStep == StepEntryId && req.rcbIndex >= 0
                && req.rcbIndex < side->rcbs.size()) {
                m_entryIds.remove(side->rcbs.at(req.rcbIndex).rcbKey);
            } else if (req.rcbStep == StepRptId) {
                // 装置 $RptID 只读拒绝写入：回读采用装置原 RptID 并注册映射，避免后续报告失配触发静默重订死循环。
                readBackRcbRptId(side, req.rcbIndex, nowMs);
                return;
            } else if (req.rcbStep == StepEnable) {
                // RptEna=1 拒绝则跳过此 RCB 继续下一个，待静默巡检局部重试。
                handleRcbEnableFailure(side, req.rcbIndex, nowMs);
                return;
            }
        }
        advanceRcbStep(side, nowMs);
        return;
    }

    if (req.kind == ReqRcbReadRptId) {
        if (req.rcbIndex >= 0 && req.rcbIndex < side->rcbs.size()) {
            RcbRuntime& rt = side->rcbs[req.rcbIndex];
            QString actualRptId;
            if (!resp.readResults.isEmpty() && !resp.readResults.at(0).isContext(0)) {
                actualRptId = resp.readResults.at(0).asVisibleString().trimmed();
            }
            if (actualRptId.isEmpty()) {
                actualRptId = rt.rcbKey;
            }
            if (actualRptId != rt.rptId) {
                if (side->rptIdToRcb.value(rt.rptId, -1) == req.rcbIndex) {
                    side->rptIdToRcb.remove(rt.rptId);
                }
                rt.rptId = actualRptId;
            }
            side->rptIdToRcb.insert(rt.rptId, req.rcbIndex);
        }
        advanceRcbStep(side, nowMs);
        return;
    }

    if (req.kind == ReqKeepalive) {
        side->missedKeepalives = 0;
        side->lastKeepaliveMs = nowMs;
        return;
    }

    if (req.kind == ReqSilentGi) {
        if (req.rcbIndex >= 0 && req.rcbIndex < side->rcbs.size()) {
            side->rcbs[req.rcbIndex].lastReportMs = nowMs;
        }
        return;
    }

    if (req.kind == ReqSboRead) {
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = req.ctrlSignalId;
        ev.controlStep = req.controlStep;
        QString sboText;
        if (!resp.readResults.isEmpty() && !resp.readResults.at(0).isContext(0)) {
            sboText = resp.readResults.at(0).asVisibleString().trimmed();
        }
        if (!sboText.isEmpty()) {
            ev.success = true;
            m_selection.active = true;
            m_selection.ctrlSignalId = req.ctrlSignalId;
            m_selection.baseVarRef = req.controlFullRef;
            m_selection.netSide = side->netSide;
            m_selection.selectedAtMs = nowMs;
        } else {
            m_selection.active = false;
            ev.success = false;
            ev.addCause = -1;
            ev.detail = QStringLiteral("常规 SBO 读取 $SBO 返回空引用，选择被装置拒绝");
        }
        m_controlEvents.push_back(ev);
        return;
    }

    if (req.kind == ReqControlAttr) {
        const quint8 ctlNum = ++m_ctlNumSeq == 0 ? (m_ctlNumSeq = 1) : m_ctlNumSeq;
        if (req.controlStep == kControlStepSelected) {
            m_selection.ctlNum = ctlNum;
        }
        sendControlWrite(side, req.ctrlSignalId, req.controlStep, req.controlFullRef,
                         req.ctlBoolVal, req.ctlValMode, req.numericVal, ctlNum, req.checkBits,
                         req.controlStep == kControlStepCancel, nowMs);
        return;
    }

    if (req.kind == ReqControlWrite) {
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = req.ctrlSignalId;
        ev.controlStep = req.controlStep;
        if (resp.writeOk) {
            const bool isOperExec =
                (req.controlStep == kControlStepExecuting || req.controlStep == kControlStepIdle)
                && req.controlFullRef.endsWith(QStringLiteral("$Oper"));
            const bool deferForTerm = m_config.awaitCommandTermination && isOperExec;
            ev.success = true;
            m_recentControl.active = true;
            m_recentControl.awaitingTermination = deferForTerm;
            m_recentControl.ctrlSignalId = req.ctrlSignalId;
            m_recentControl.controlStep = req.controlStep;
            m_recentControl.netSide = side->netSide;
            m_recentControl.ctlNum = req.ctlNum;
            m_recentControl.writtenAtMs = nowMs;
            m_recentControl.controlFullRef = req.controlFullRef;
            if (req.controlStep == kControlStepSelected) {
                m_selection.active = true;
                m_selection.ctrlSignalId = req.ctrlSignalId;
                m_selection.baseVarRef = req.controlFullRef;
                m_selection.netSide = side->netSide;
                m_selection.selectedAtMs = nowMs;
            } else {
                m_selection.active = false;
            }
            if (!deferForTerm) {
                m_controlEvents.push_back(ev);
            }
        } else {
            ev.success = false;
            ev.addCause = resp.dataAccessError;
            ev.detail = QStringLiteral("MMS Write DataAccessError=%1").arg(resp.dataAccessError);
            m_selection.active = false;
            m_recentControl = RecentControl();
            m_controlEvents.push_back(ev);
        }
        return;
    }

    if (req.kind == ReqSgcbReadNum) {
        quint32 numOfSg = 0;
        const bool decoded = !resp.readResults.isEmpty()
                             && decodeMmsSgUint(resp.readResults.at(0), &numOfSg);
        if (!decoded || numOfSg == 0u) {
            emitControlFailure(req, -4, QStringLiteral("读取装置定值区总数 NumOfSG 失败"));
            return;
        }
        if (req.targetSg == 0u || req.targetSg > numOfSg) {
            emitControlFailure(req, 11,
                               QStringLiteral("目标定值区 %1 超过装置总数 %2")
                                   .arg(req.targetSg)
                                   .arg(numOfSg));
            return;
        }
        m_selection.active = true;
        m_selection.ctrlSignalId = req.ctrlSignalId;
        m_selection.baseVarRef = req.controlFullRef;
        m_selection.netSide = side->netSide;
        m_selection.selectedAtMs = nowMs;
        if (req.emitControlEvent) {
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = req.ctrlSignalId;
            ev.controlStep = req.controlStep;
            ev.success = true;
            ev.detail = QStringLiteral("定值区选择通过(NumOfSG=%1)").arg(numOfSg);
            m_controlEvents.push_back(ev);
        }
        return;
    }

    if (req.kind == ReqSgcbWriteAct) {
        if (!resp.writeOk) {
            const QString errMsg =
                QStringLiteral("定值区 ActSG 写入拒绝 DataAccessError=%1")
                    .arg(resp.dataAccessError);
            failControlOrSgcbReq(req, resp.dataAccessError, errMsg);
            return;
        }
        // ActSG 写成功后立即发起 MMS Read 回读确认，防止虚假切换。
        const quint32 inv = allocInvokeId(side);
        PendingReq verifyReq = req;
        verifyReq.kind = ReqSgcbVerifyAct;
        verifyReq.invokeId = inv;
        verifyReq.sentAtMs = nowMs;
        side->pendingReqs.insert(inv, verifyReq);
        sendOsiMms(side, encodeMmsReadRequest(inv, req.sgcbDomain,
                                              req.sgcbBaseItem + QStringLiteral("$ActSG")));
        return;
    }

    if (req.kind == ReqSgcbVerifyAct) {
        m_selection.active = false;
        quint32 readAct = 0;
        const bool decoded = !resp.readResults.isEmpty()
                             && decodeMmsSgUint(resp.readResults.at(0), &readAct);
        const bool matched = decoded && (readAct == req.targetSg);
        const QString detail =
            matched ? QStringLiteral("定值区切换返校成功(ActSG=%1)").arg(readAct)
                    : (decoded ? QStringLiteral("定值区返校不一致(期望%1 实读%2)")
                                     .arg(req.targetSg)
                                     .arg(readAct)
                               : QStringLiteral("定值区 ActSG 回读失败"));
        const int cause = matched ? 0 : -4;
        if (req.emitControlEvent) {
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = req.ctrlSignalId;
            ev.controlStep = req.controlStep;
            ev.success = matched;
            ev.addCause = cause;
            ev.detail = detail;
            m_controlEvents.push_back(ev);
        }
        emitSgEvent(req, matched, readAct, cause, detail);
        return;
    }
}

void Iec61850ClientSession::handleConfirmedError(SideState* side, const MmsConfirmedErrorInfo& err,
                                                 qint64 nowMs)
{
    if (!side->pendingReqs.contains(err.invokeId)) {
        return;
    }
    const PendingReq req = side->pendingReqs.take(err.invokeId);

    if (req.kind == ReqRcbStep) {
        if (req.rcbStep == StepEntryId && req.rcbIndex >= 0 && req.rcbIndex < side->rcbs.size()) {
            m_entryIds.remove(side->rcbs.at(req.rcbIndex).rcbKey);
        } else if (req.rcbStep == StepRptId) {
            readBackRcbRptId(side, req.rcbIndex, nowMs);
            return;
        } else if (req.rcbStep == StepEnable) {
            handleRcbEnableFailure(side, req.rcbIndex, nowMs);
            return;
        }
        advanceRcbStep(side, nowMs);
        return;
    }
    if (req.kind == ReqRcbReadRptId) {
        if (req.rcbIndex >= 0 && req.rcbIndex < side->rcbs.size()) {
            RcbRuntime& rt = side->rcbs[req.rcbIndex];
            if (!side->rptIdToRcb.contains(rt.rcbKey)) {
                side->rptIdToRcb.insert(rt.rcbKey, req.rcbIndex);
            }
        }
        advanceRcbStep(side, nowMs);
        return;
    }
    if (req.kind == ReqControlAttr || req.kind == ReqControlWrite || req.kind == ReqSboRead
        || req.kind == ReqSgcbReadNum || req.kind == ReqSgcbWriteAct
        || req.kind == ReqSgcbVerifyAct) {
        const QString errText = QStringLiteral("MMS ConfirmedError class=%1 code=%2")
                                    .arg(err.errorClass)
                                    .arg(err.errorCode);
        failControlOrSgcbReq(req, err.errorCode, errText);
    }
}

void Iec61850ClientSession::emitControlFailure(const PendingReq& req, int addCause,
                                               const QString& detail)
{
    m_selection.active = false;
    Iec61850ControlEvent ev;
    ev.ctrlSignalId = req.ctrlSignalId;
    ev.controlStep = req.controlStep;
    ev.success = false;
    ev.addCause = addCause;
    ev.detail = detail;
    m_controlEvents.push_back(ev);
}

void Iec61850ClientSession::emitSgEvent(const PendingReq& req, bool success, quint32 activeSg,
                                        int addCause, const QString& detail)
{
    Iec61850SgEvent sgEv;
    sgEv.ctrlSignalId = req.ctrlSignalId;
    sgEv.ldName = req.sgcbDomain;
    sgEv.sgcbName = req.sgcbBaseItem;
    sgEv.success = success;
    sgEv.activeSg = activeSg;
    sgEv.addCause = addCause;
    sgEv.detail = detail;
    m_sgEvents.push_back(sgEv);
}

void Iec61850ClientSession::failControlOrSgcbReq(const PendingReq& req, int addCause,
                                                 const QString& detail)
{
    if (req.emitControlEvent) {
        emitControlFailure(req, addCause, detail);
    } else {
        m_selection.active = false;
    }
    if (req.kind == ReqSgcbWriteAct || req.kind == ReqSgcbVerifyAct) {
        emitSgEvent(req, false, 0u, addCause, detail);
    }
}

void Iec61850ClientSession::failSideControlRequests(SideState* side, int addCause,
                                                    const QString& detail)
{
    for (QHash<quint32, PendingReq>::const_iterator it = side->pendingReqs.constBegin();
         it != side->pendingReqs.constEnd(); ++it) {
        const PendingReqKind k = it.value().kind;
        if (k == ReqControlAttr || k == ReqControlWrite || k == ReqSboRead
            || k == ReqSgcbReadNum || k == ReqSgcbWriteAct || k == ReqSgcbVerifyAct) {
            failControlOrSgcbReq(it.value(), addCause, detail);
        }
    }
}

void Iec61850ClientSession::failSide(SideState* side, qint64 nowMs)
{
    Q_UNUSED(nowMs);
    failSideControlRequests(side, -1, QStringLiteral("关联中断"));
    const int netSide = side->netSide;
    if (m_selection.active && m_selection.netSide == netSide) {
        // 清理已断网侧上的 SBOw 选择态，防止后续执行被错误转发到从未选择过的另一网。
        m_selection = ControlSelection();
    }
    if (m_recentControl.active && m_recentControl.netSide == netSide) {
        if (m_recentControl.awaitingTermination) {
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = m_recentControl.ctrlSignalId;
            ev.controlStep = m_recentControl.controlStep;
            ev.success = false;
            ev.addCause = -1;
            ev.detail = QStringLiteral("等待 CommandTermination 期间关联中断");
            m_controlEvents.push_back(ev);
        }
        m_recentControl = RecentControl();
    }
    resetSide(side);
    if (dualNet().enabled()) {
        dualNetPath().markDown(netSide);
        const QVector<YxFieldWrite> writes = dualNetPath().takeWrites();
        for (int i = 0; i < writes.size(); ++i) {
            m_immediateYxWrites.append(writes.at(i));
        }
        m_immediateCloseSides.append(netSide);
    } else {
        setLinkState(LinkStateTimeout);
        return;
    }
    updateOverallLinkState();
}

void Iec61850ClientSession::updateOverallLinkState()
{
    if (m_sides[0].phase == AssocReady || m_sides[1].phase == AssocReady) {
        setLinkState(LinkStateUp);
        return;
    }
    if (m_sides[0].phase != AssocDown || m_sides[1].phase != AssocDown) {
        setLinkState(LinkStateOpening);
        return;
    }
    if (linkState() != LinkStateTimeout) {
        setLinkState(LinkStateDown);
    }
}

int Iec61850ClientSession::pickControlSide() const
{
    if (dualNet().enabled()) {
        const int active = dualNet().active();
        if (sideReady(active)) {
            return active;
        }
        const int other = DualNetPath::other(active);
        if (sideReady(other)) {
            return other;
        }
        return NetSideNone;
    }
    return sideReady(NetSideA) ? NetSideA : NetSideNone;
}

bool Iec61850ClientSession::sideReady(int netSide) const
{
    return m_sides[sideIndexOf(netSide)].phase == AssocReady;
}

void Iec61850ClientSession::sendControlWrite(SideState* side, qint64 ctrlSignalId, int controlStep,
                                             const QString& targetVarRef, bool ctlBoolVal,
                                             int ctlValMode, double numericVal, quint8 ctlNum,
                                             quint8 checkBits, bool isCancel, qint64 nowMs)
{
    QString dom;
    QString item;
    if (!splitMmsObjectRef(targetVarRef, &dom, &item)) {
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = ctrlSignalId;
        ev.controlStep = controlStep;
        ev.success = false;
        ev.detail = QStringLiteral("非法 MMS 控制变量名：%1").arg(targetVarRef);
        m_controlEvents.push_back(ev);
        return;
    }
    // 控制报文里的 UtcTime 字段必须为真实墙上 UTC 毫秒，而超时计算沿用调用方传入的单调时钟 nowMs。
    const qint64 utcWallMs = QDateTime::currentMSecsSinceEpoch();
    const QByteArray payload = encodeMmsControlStruct(
        ctlBoolVal, ctlValMode, numericVal, 2 /* station-control */, QByteArray("arp3000"), ctlNum,
        utcWallMs, false, checkBits, isCancel);
    const quint32 inv = allocInvokeId(side);
    PendingReq req;
    req.kind = ReqControlWrite;
    req.invokeId = inv;
    req.sentAtMs = nowMs;
    req.ctrlSignalId = ctrlSignalId;
    req.controlStep = controlStep;
    req.controlFullRef = targetVarRef;
    req.ctlBoolVal = ctlBoolVal;
    req.ctlValMode = ctlValMode;
    req.numericVal = numericVal;
    req.checkBits = checkBits;
    req.ctlNum = ctlNum;
    side->pendingReqs.insert(inv, req);
    sendOsiMms(side, encodeMmsWriteRequest(inv, dom, item, payload));
}

bool Iec61850ClientSession::requestSgcbControl(qint64 ctrlSignalId, const QString& mmsVarName,
                                               int controlStep, double numericVal, qint64 nowMs)
{
    const bool reuseSide = (controlStep == kControlStepExecuting
                            || controlStep == kControlStepCancel)
                           && m_selection.active && sideReady(m_selection.netSide);
    const int sideId = reuseSide ? m_selection.netSide : pickControlSide();
    if (sideId == NetSideNone) {
        return false;
    }
    SideState* side = &m_sides[sideIndexOf(sideId)];
    if (hasAnyPendingControl() || side->pendingReqs.size() >= side->maxOutstandingReqs) {
        return false;
    }
    if (controlStep == kControlStepCancel) {
        m_selection.active = false;
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = ctrlSignalId;
        ev.controlStep = controlStep;
        ev.success = true;
        m_controlEvents.push_back(ev);
        return true;
    }
    QString dom;
    QString baseItem;
    if (!normalizeSgcbTarget(mmsVarName, &dom, &baseItem)) {
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = ctrlSignalId;
        ev.controlStep = controlStep;
        ev.success = false;
        ev.addCause = -4;
        ev.detail = QStringLiteral("非法 61850 定值区引用：%1").arg(mmsVarName);
        m_controlEvents.push_back(ev);
        return true;
    }
    if (!std::isfinite(numericVal) || std::floor(numericVal) != numericVal || numericVal < 1.0
        || numericVal > 255.0) {
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = ctrlSignalId;
        ev.controlStep = controlStep;
        ev.success = false;
        ev.addCause = -4;
        ev.detail = QStringLiteral("非法定值区号（需 1~255 整数）");
        m_controlEvents.push_back(ev);
        return true;
    }
    const quint32 targetSg = static_cast<quint32>(numericVal);
    const quint32 inv = allocInvokeId(side);
    PendingReq req;
    req.invokeId = inv;
    req.sentAtMs = nowMs;
    req.ctrlSignalId = ctrlSignalId;
    req.controlStep = controlStep;
    req.controlFullRef = dom + QLatin1Char('/') + baseItem + QStringLiteral("$ActSG");
    req.targetSg = targetSg;
    req.sgcbDomain = dom;
    req.sgcbBaseItem = baseItem;
    req.emitControlEvent = true;
    if (controlStep == kControlStepSelected) {
        req.kind = ReqSgcbReadNum;
        side->pendingReqs.insert(inv, req);
        sendOsiMms(side, encodeMmsReadRequest(inv, dom, baseItem + QStringLiteral("$NumOfSG")));
        return true;
    }
    if (controlStep == kControlStepExecuting || controlStep == kControlStepIdle) {
        req.kind = ReqSgcbWriteAct;
        side->pendingReqs.insert(inv, req);
        sendOsiMms(side, encodeMmsWriteRequest(inv, dom, baseItem + QStringLiteral("$ActSG"),
                                               encodeMmsUnsigned(targetSg)));
        return true;
    }
    return false;
}

bool Iec61850ClientSession::requestControl(qint64 ctrlSignalId, const QString& mmsVarName,
                                           int controlStep, bool ctlBoolVal, int ctlValMode,
                                           double numericVal, quint8 checkBits, qint64 nowMs)
{
    if (isSgcbTargetRef(mmsVarName)) {
        return requestSgcbControl(ctrlSignalId, mmsVarName, controlStep, numericVal, nowMs);
    }

    const bool isSbow = mmsVarName.contains(QStringLiteral("$SBOw"));
    const bool isNormalSbo = !isSbow
                             && (mmsVarName.endsWith(QStringLiteral("$SBO"))
                                 || mmsVarName.contains(QStringLiteral("$SBO$")));
    const bool isAnySbo = isSbow || isNormalSbo;
    int sideId = NetSideNone;
    if (isAnySbo && (controlStep == kControlStepExecuting || controlStep == kControlStepCancel)) {
        if (!m_selection.active || m_selection.ctrlSignalId != ctrlSignalId
            || !sideReady(m_selection.netSide)) {
            if (m_selection.active && !sideReady(m_selection.netSide)) {
                m_selection = ControlSelection();
            }
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = ctrlSignalId;
            ev.controlStep = controlStep;
            if (controlStep == kControlStepCancel) {
                ev.success = true;
            } else {
                ev.success = false;
                ev.addCause = -3;
                ev.detail = QStringLiteral("SBO 原选择侧关联已断开或未选择，请重新选择");
            }
            m_controlEvents.push_back(ev);
            return true;
        }
        sideId = m_selection.netSide;
    } else {
        sideId = (controlStep == kControlStepExecuting || controlStep == kControlStepCancel)
                         && m_selection.active && sideReady(m_selection.netSide)
                     ? m_selection.netSide
                     : pickControlSide();
    }
    if (sideId == NetSideNone) {
        return false;
    }
    SideState* side = &m_sides[sideIndexOf(sideId)];
    if (hasAnyPendingControl() || side->pendingReqs.size() >= side->maxOutstandingReqs) {
        return false;
    }
    if (isNormalSbo) {
        // 常规安全 SBO（ctlModel=2，$SBO）：选择发 MMS Read($SBO) 校验非空引用，执行写 $Oper，撤销释放选择。
        if (controlStep == kControlStepSelected) {
            const QString sboRef = rewriteControlVarName(mmsVarName, QStringLiteral("SBO"));
            QString dom;
            QString item;
            if (!splitMmsObjectRef(sboRef, &dom, &item)) {
                return false;
            }
            const quint32 inv = allocInvokeId(side);
            PendingReq req;
            req.kind = ReqSboRead;
            req.invokeId = inv;
            req.sentAtMs = nowMs;
            req.ctrlSignalId = ctrlSignalId;
            req.controlStep = controlStep;
            req.controlFullRef = sboRef;
            side->pendingReqs.insert(inv, req);
            sendOsiMms(side, encodeMmsReadRequest(inv, dom, item));
            return true;
        }
        if (controlStep == kControlStepCancel) {
            m_selection.active = false;
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = ctrlSignalId;
            ev.controlStep = controlStep;
            ev.success = true;
            m_controlEvents.push_back(ev);
            return true;
        }
        const QString operRef = rewriteControlVarName(mmsVarName, QStringLiteral("Oper"));
        const quint8 ctlNum = ++m_ctlNumSeq == 0 ? (m_ctlNumSeq = 1) : m_ctlNumSeq;
        sendControlWrite(side, ctrlSignalId, controlStep, operRef, ctlBoolVal, ctlValMode,
                         numericVal, ctlNum, checkBits, false, nowMs);
        return true;
    }
    if (!isSbow) {
        // 直控模式（$Oper）：选择/撤销本地立即确认，执行/直控写 $Oper。
        if (controlStep == kControlStepSelected) {
            m_selection.active = true;
            m_selection.ctrlSignalId = ctrlSignalId;
            m_selection.baseVarRef = mmsVarName;
            m_selection.netSide = sideId;
            m_selection.selectedAtMs = nowMs;
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = ctrlSignalId;
            ev.controlStep = controlStep;
            ev.success = true;
            m_controlEvents.push_back(ev);
            return true;
        }
        if (controlStep == kControlStepCancel) {
            m_selection.active = false;
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = ctrlSignalId;
            ev.controlStep = controlStep;
            ev.success = true;
            m_controlEvents.push_back(ev);
            return true;
        }
        const QString operRef = rewriteControlVarName(mmsVarName, QStringLiteral("Oper"));
        const quint8 ctlNum = ++m_ctlNumSeq == 0 ? (m_ctlNumSeq = 1) : m_ctlNumSeq;
        sendControlWrite(side, ctrlSignalId, controlStep, operRef, ctlBoolVal, ctlValMode,
                         numericVal, ctlNum, checkBits, false, nowMs);
        return true;
    }

    // SBOw 模式：选择写 $SBOw，执行改写为 $Oper（必须已有效选择），撤销改写为 $Cancel。
    QString targetRef;
    bool isCancel = false;
    if (controlStep == kControlStepSelected) {
        targetRef = rewriteControlVarName(mmsVarName, QStringLiteral("SBOw"));
    } else if (controlStep == kControlStepExecuting) {
        if (!m_selection.active || m_selection.ctrlSignalId != ctrlSignalId) {
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = ctrlSignalId;
            ev.controlStep = controlStep;
            ev.success = false;
            ev.addCause = -3;
            ev.detail = QStringLiteral("SBOw 控制未选择或选择已失效");
            m_controlEvents.push_back(ev);
            return true;
        }
        targetRef = rewriteControlVarName(mmsVarName, QStringLiteral("Oper"));
    } else if (controlStep == kControlStepIdle) {
        targetRef = rewriteControlVarName(mmsVarName, QStringLiteral("Oper"));
    } else if (controlStep == kControlStepCancel) {
        targetRef = rewriteControlVarName(mmsVarName, QStringLiteral("Cancel"));
        isCancel = true;
    } else {
        return false;
    }

    if (m_config.queryAttrBeforeControl && controlStep == kControlStepSelected) {
        QString dom;
        QString item;
        if (!splitMmsObjectRef(targetRef, &dom, &item)) {
            return false;
        }
        const quint32 inv = allocInvokeId(side);
        PendingReq req;
        req.kind = ReqControlAttr;
        req.invokeId = inv;
        req.sentAtMs = nowMs;
        req.ctrlSignalId = ctrlSignalId;
        req.controlStep = controlStep;
        req.controlFullRef = targetRef;
        req.ctlBoolVal = ctlBoolVal;
        req.ctlValMode = ctlValMode;
        req.numericVal = numericVal;
        req.checkBits = checkBits;
        side->pendingReqs.insert(inv, req);
        sendOsiMms(side, encodeMmsGetVarAccessAttrRequest(inv, dom, item));
        return true;
    }

    const bool reuseSelectedCtlNum =
        (controlStep == kControlStepExecuting || controlStep == kControlStepCancel)
        && m_selection.active && m_selection.ctrlSignalId == ctrlSignalId;
    const quint8 ctlNum = reuseSelectedCtlNum
                              ? m_selection.ctlNum
                              : (++m_ctlNumSeq == 0 ? (m_ctlNumSeq = 1) : m_ctlNumSeq);
    if (controlStep == kControlStepSelected) {
        m_selection.ctlNum = ctlNum;
    }
    sendControlWrite(side, ctrlSignalId, controlStep, targetRef, ctlBoolVal, ctlValMode, numericVal,
                     ctlNum, checkBits, isCancel, nowMs);
    return true;
}

bool Iec61850ClientSession::requestSelectActiveSg(qint64 ctrlSignalId, const QString& ldName,
                                                  const QString& sgcbName, quint32 targetGroup,
                                                  qint64 nowMs)
{
    if (ldName.trimmed().isEmpty() || sgcbName.trimmed().isEmpty() || targetGroup == 0u
        || targetGroup > 255u) {
        return false;
    }
    const int sideId = pickControlSide();
    if (sideId == NetSideNone) {
        return false;
    }
    SideState* side = &m_sides[sideIndexOf(sideId)];
    if (hasAnyPendingControl() || side->pendingReqs.size() >= side->maxOutstandingReqs) {
        return false;
    }
    QString dom;
    QString baseItem;
    if (!normalizeSgcbTarget(ldName.trimmed() + QLatin1Char('/') + sgcbName.trimmed(), &dom,
                             &baseItem)) {
        return false;
    }
    const quint32 inv = allocInvokeId(side);
    PendingReq req;
    req.kind = ReqSgcbWriteAct;
    req.invokeId = inv;
    req.sentAtMs = nowMs;
    req.ctrlSignalId = ctrlSignalId;
    req.controlStep = kControlStepIdle;
    req.controlFullRef = dom + QLatin1Char('/') + baseItem + QStringLiteral("$ActSG");
    req.targetSg = targetGroup;
    req.sgcbDomain = dom;
    req.sgcbBaseItem = baseItem;
    req.emitControlEvent = false;
    side->pendingReqs.insert(inv, req);
    sendOsiMms(side, encodeMmsWriteRequest(inv, dom, baseItem + QStringLiteral("$ActSG"),
                                           encodeMmsUnsigned(targetGroup)));
    return true;
}

SessionError Iec61850ClientSession::feed(const QByteArray& bytes, qint64 nowMs, int netSide)
{
    SideState* side = &m_sides[sideIndexOf(netSide)];
    if (!side->framer.feed(bytes)) {
        setLastError(SessionBadFrame);
        failSide(side, nowMs);
        return SessionBadFrame;
    }
    QByteArray frame;
    while (side->framer.takeFrame(&frame)) {
        CotpPdu cotp;
        if (!decodeCotp(frame.mid(4), &cotp)) {
            setLastError(SessionBadFrame);
            failSide(side, nowMs);
            return SessionBadFrame;
        }
        if (cotp.type == CotpCc) {
            if (side->phase == AssocWaitCotpCc) {
                side->maxTpduSize = cotp.tpduSize > 0 ? cotp.tpduSize : 1024;
                side->phase = AssocWaitAssociate;
                side->phaseStartedMs = nowMs;
                const QByteArray aarqSpdu =
                    encodeOsiAssociateRequest(m_config.osi, encodeMmsInitiateRequest());
                const QVector<QByteArray> frames =
                    encodeSegmentedTpktCotpDt(aarqSpdu, side->maxTpduSize);
                for (int i = 0; i < frames.size(); ++i) {
                    queueFrame(side->netSide, frames.at(i));
                }
            }
        } else if (cotp.type == CotpDr) {
            failSide(side, nowMs);
            return SessionRejected;
        } else if (cotp.type == CotpDt) {
            if (side->cotpReassembly.size() + cotp.payload.size()
                > OsiTpktFramer::kMaxBufferBytes) {
                side->cotpReassembly.clear();
                setLastError(SessionBadLength);
                failSide(side, nowMs);
                return SessionBadLength;
            }
            side->cotpReassembly.append(cotp.payload);
            if (cotp.eot) {
                const QByteArray spdu = side->cotpReassembly;
                side->cotpReassembly.clear();
                handleSpdu(side, spdu, nowMs);
            }
        }
    }
    return SessionOk;
}

void Iec61850ClientSession::takeOutgoing(QVector<QByteArray>* frames, QVector<int>* sides)
{
    if (frames != nullptr) {
        *frames = m_outFrames;
    }
    if (sides != nullptr) {
        *sides = m_outSides;
    }
    m_outFrames.clear();
    m_outSides.clear();
}

bool Iec61850ClientSession::takeReport(Iec61850ReportEvent* out)
{
    if (m_reports.empty() || out == nullptr) {
        return false;
    }
    *out = m_reports.front();
    m_reports.pop_front();
    return true;
}

bool Iec61850ClientSession::takeControlEvent(Iec61850ControlEvent* out)
{
    if (m_controlEvents.empty() || out == nullptr) {
        return false;
    }
    *out = m_controlEvents.front();
    m_controlEvents.pop_front();
    return true;
}

bool Iec61850ClientSession::takeEntryIdUpdate(Iec61850EntryIdUpdate* out)
{
    if (m_entryIdUpdates.empty() || out == nullptr) {
        return false;
    }
    *out = m_entryIdUpdates.front();
    m_entryIdUpdates.pop_front();
    return true;
}

bool Iec61850ClientSession::takeSgEvent(Iec61850SgEvent* out)
{
    if (m_sgEvents.empty() || out == nullptr) {
        return false;
    }
    *out = m_sgEvents.front();
    m_sgEvents.pop_front();
    return true;
}

SessionTick Iec61850ClientSession::onTick(qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    const int reqTimeout = m_config.requestTimeoutMs > 0 ? m_config.requestTimeoutMs : 5000;
    const int kaInterval = m_config.keepaliveIntervalMs > 0 ? m_config.keepaliveIntervalMs : 20000;
    const int kaLimit = m_config.keepaliveFailLimit > 0 ? m_config.keepaliveFailLimit : 3;

    if (m_recentControl.active
        && deadlineReached(nowMs, m_recentControl.writtenAtMs, reqTimeout)) {
        if (m_recentControl.awaitingTermination) {
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = m_recentControl.ctrlSignalId;
            ev.controlStep = m_recentControl.controlStep;
            ev.success = false;
            ev.addCause = -2;
            ev.detail = QStringLiteral("等待 CommandTermination 超时");
            m_controlEvents.push_back(ev);
        }
        m_recentControl = RecentControl();
    }

    for (int i = 0; i < 2; ++i) {
        SideState* side = &m_sides[i];
        if (side->phase == AssocDown) {
            continue;
        }
        // 握手阶段超时
        if (side->phase == AssocWaitCotpCc || side->phase == AssocWaitAssociate) {
            if (deadlineReached(nowMs, side->phaseStartedMs, reqTimeout)) {
                setLastError(SessionTimeout);
                failSide(side, nowMs);
            }
            continue;
        }
        // 在途请求按 invokeId 独立检查超时，保活、静默 GI 与遥控互不覆盖。
        if (!side->pendingReqs.isEmpty()) {
            QVector<quint32> expiredIds;
            for (QHash<quint32, PendingReq>::const_iterator it = side->pendingReqs.constBegin();
                 it != side->pendingReqs.constEnd(); ++it) {
                if (deadlineReached(nowMs, it.value().sentAtMs, reqTimeout)) {
                    expiredIds.append(it.key());
                }
            }
            for (int e = 0; e < expiredIds.size(); ++e) {
                if (!side->pendingReqs.contains(expiredIds.at(e))) {
                    continue;
                }
                const PendingReq expired = side->pendingReqs.take(expiredIds.at(e));
                if (expired.kind == ReqKeepalive) {
                    ++side->missedKeepalives;
                    side->lastKeepaliveMs = nowMs;
                    if (side->missedKeepalives >= kaLimit) {
                        setLastError(SessionTimeout);
                        failSide(side, nowMs);
                        break;
                    }
                } else if (expired.kind == ReqRcbStep || expired.kind == ReqRcbReadRptId) {
                    setLastError(SessionTimeout);
                    failSide(side, nowMs);
                    break;
                } else if (expired.kind == ReqControlAttr || expired.kind == ReqControlWrite
                           || expired.kind == ReqSboRead || expired.kind == ReqSgcbReadNum
                           || expired.kind == ReqSgcbWriteAct
                           || expired.kind == ReqSgcbVerifyAct) {
                    const bool isSg = (expired.kind == ReqSgcbWriteAct
                                       || expired.kind == ReqSgcbVerifyAct);
                    failControlOrSgcbReq(
                        expired, -2,
                        isSg ? QStringLiteral("MMS 定值区切换应答超时")
                             : QStringLiteral("MMS 控制应答超时"));
                }
            }
        }
        if (side->phase != AssocReady) {
            continue;
        }
        // 1. VMD 级 GetNameList 周期保活（默认 20 秒），允许与遥控并发在途。
        if (!hasPendingKind(*side, ReqKeepalive)
            && side->pendingReqs.size() < side->maxOutstandingReqs
            && deadlineReached(nowMs, side->lastKeepaliveMs, kaInterval)) {
            const quint32 inv = allocInvokeId(side);
            PendingReq req;
            req.kind = ReqKeepalive;
            req.invokeId = inv;
            req.sentAtMs = nowMs;
            side->lastKeepaliveMs = nowMs;
            side->pendingReqs.insert(inv, req);
            sendOsiMms(side, encodeMmsGetNameListRequest(inv, 9));
        }
        // 2. BRCB 缓存溢出（BufOvfl）待补发 $GI=1（冷却期到期后补发）。
        for (int r = 0; r < side->rcbs.size(); ++r) {
            if (side->rcbs.at(r).pendingOvflGi) {
                tryTriggerOverflowGi(side, r, nowMs);
            }
        }
        // 3. 静默或未成功启用 RCB 巡检：已启用 RCB 最多补发 4 次 $GI=1，超限或此前未启用成功时仅局部 8 步重订该单块 RCB，
        //    保持 AssocReady 不阻断遥控、不连坐后续健康 RCB。
        if (m_config.rcbSilentTimeoutMs > 0 && !hasPendingSilentGi(*side, -1)
            && !hasPendingKind(*side, ReqRcbStep) && !hasPendingKind(*side, ReqRcbReadRptId)
            && side->singleRcbTarget < 0 && side->pendingReqs.size() < side->maxOutstandingReqs) {
            for (int r = 0; r < side->rcbs.size(); ++r) {
                RcbRuntime& rt = side->rcbs[r];
                if (!deadlineReached(nowMs, rt.lastReportMs, m_config.rcbSilentTimeoutMs)) {
                    continue;
                }
                if (!rt.enabled || rt.giRetries >= m_config.rcbGiMaxRetries) {
                    if (hasPendingControl(*side)) {
                        continue;
                    }
                    rt.enabled = false;
                    rt.giRetries = 0;
                    rt.lastReportMs = nowMs;
                    side->singleRcbTarget = r;
                    side->currentRcbIndex = r;
                    side->currentRcbStep = StepDisable;
                    startNextRcbStep(side, nowMs);
                    break;
                }
                ++rt.giRetries;
                rt.lastReportMs = nowMs;
                const quint32 inv = allocInvokeId(side);
                PendingReq req;
                req.kind = ReqSilentGi;
                req.invokeId = inv;
                req.sentAtMs = nowMs;
                req.rcbIndex = r;
                side->pendingReqs.insert(inv, req);
                sendOsiMms(side, encodeMmsWriteRequest(inv, rt.ldName,
                                                       rt.rcbName + QStringLiteral("$GI"),
                                                       encodeMmsBool(true)));
                break;
            }
        }
    }

    takeOutgoing(&tick.sendFrames, &tick.netSides);
    takeImmediateActions(&tick.yxWrites, &tick.closeSides);
    tick.linkState = linkState();
    return tick;
}

SessionTick Iec61850ClientSession::notePathUp(int netSide, qint64 nowMs)
{
    SessionTick tick = Session::notePathUp(netSide, nowMs);
    if (netSide == NetSideA || netSide == NetSideB) {
        startAssociation(netSide, nowMs);
        takeOutgoing(&tick.sendFrames, &tick.netSides);
    }
    tick.linkState = linkState();
    return tick;
}

SessionTick Iec61850ClientSession::notePathDown(int netSide, qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    if (netSide == NetSideA || netSide == NetSideB) {
        SideState* side = &m_sides[sideIndexOf(netSide)];
        failSideControlRequests(side, -1, QStringLiteral("网侧断开"));
        if (m_selection.active && m_selection.netSide == netSide) {
            m_selection = ControlSelection();
        }
        if (m_recentControl.active && m_recentControl.netSide == netSide) {
            if (m_recentControl.awaitingTermination) {
                Iec61850ControlEvent ev;
                ev.ctrlSignalId = m_recentControl.ctrlSignalId;
                ev.controlStep = m_recentControl.controlStep;
                ev.success = false;
                ev.addCause = -1;
                ev.detail = QStringLiteral("等待 CommandTermination 期间网侧断开");
                m_controlEvents.push_back(ev);
            }
            m_recentControl = RecentControl();
        }
        resetSide(side);
    }
    if (dualNet().enabled()) {
        dualNetPath().markDown(netSide);
        tick.yxWrites = dualNetPath().takeWrites();
    }
    Q_UNUSED(nowMs);
    updateOverallLinkState();
    tick.linkState = linkState();
    return tick;
}

void Iec61850ClientSession::takeImmediateActions(QVector<YxFieldWrite>* writes,
                                                 QVector<int>* closeSides)
{
    if (writes != nullptr) {
        *writes = m_immediateYxWrites;
    }
    if (closeSides != nullptr) {
        *closeSides = m_immediateCloseSides;
    }
    m_immediateYxWrites.clear();
    m_immediateCloseSides.clear();
}

}  // namespace protocol
}  // namespace arp
