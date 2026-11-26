#include "arp/protocol/iec61850_session.h"

#include <QtCore/QDateTime>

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
    side->nextInvokeId = 1;
    side->phaseStartedMs = 0;
    side->lastKeepaliveMs = 0;
    side->missedKeepalives = 0;
    side->currentRcbIndex = 0;
    side->currentRcbStep = StepDisable;
    side->pending = PendingReq();
    buildSideRcbs(side);
}

void Iec61850ClientSession::buildSideRcbs(SideState* side)
{
    side->rcbs.clear();
    side->rptIdToRcb.clear();
    const int rcbNo = side->netSide == NetSideB ? m_config.bRcbNo : m_config.aRcbNo;
    for (int i = 0; i < m_config.rcbs.size(); ++i) {
        const Iec61850RcbConfig& src = m_config.rcbs.at(i);
        RcbRuntime rt;
        rt.ldName = src.ldName;
        rt.rcbName = rewriteRcbInstanceName(src.rcbName, rcbNo);
        rt.rcbKey = rt.ldName + QLatin1Char('/') + rt.rcbName;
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
    const quint32 id = side->nextInvokeId++;
    if (side->nextInvokeId == 0) {
        side->nextInvokeId = 1;
    }
    return id;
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
                // NS3000-S 约定：0x53 0x40（SeqNum|ReasonCode|DataSet|EntryID|ConfRev 等 10 位）。
                value = encodeMmsBitString(QByteArray::fromHex("5340"), 6);
                break;
            case StepTrgOps:
                attr = QStringLiteral("$TrgOps");
                // NS3000-S 约定：0x44（dchg | gi，6 位）。
                value = encodeMmsBitString(QByteArray::fromHex("44"), 2);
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
        side->pending = PendingReq();
        side->pending.kind = ReqRcbStep;
        side->pending.invokeId = inv;
        side->pending.sentAtMs = nowMs;
        side->pending.rcbIndex = side->currentRcbIndex;
        side->pending.rcbStep = side->currentRcbStep;
        sendOsiMms(side, encodeMmsWriteRequest(inv, rcb.ldName, rcb.rcbName + attr, value));
        return;
    }

    side->phase = AssocReady;
    side->lastKeepaliveMs = nowMs;
    side->missedKeepalives = 0;
    side->pending = PendingReq();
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
        if (!decodeOsiAssociateResponse(spdu, &accepted, &mmsInitResp) || !accepted
            || !decodeMmsInitiateResponse(mmsInitResp, &maxPdu)) {
            setLastError(SessionRejected);
            failSide(side, nowMs);
            return;
        }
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
    if (!decodeMmsPdu(mmsPdu, &kind, &resp, &err, &report, &isReport, &applErr, &isApplError)) {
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
            const QHash<QString, int>::const_iterator it = side->rptIdToRcb.constFind(report.rptId);
            if (it != side->rptIdToRcb.constEnd()) {
                RcbRuntime& rt = side->rcbs[it.value()];
                rt.lastReportMs = nowMs;
                rt.giRetries = 0;
                rcbKey = rt.rcbKey;
                if (report.dataSetRef.isEmpty() && !rt.dataSetName.isEmpty()) {
                    report.dataSetRef = rt.dataSetName;
                }
            }
            if (!rcbKey.isEmpty() && !report.entryId.isEmpty()) {
                if (m_entryIds.value(rcbKey) != report.entryId) {
                    m_entryIds.insert(rcbKey, report.entryId);
                    Iec61850EntryIdUpdate upd;
                    upd.rcbKey = rcbKey;
                    upd.entryId = report.entryId;
                    m_entryIdUpdates.append(upd);
                }
            }
            Iec61850ReportEvent ev;
            ev.netSide = side->netSide;
            ev.rcbKey = rcbKey;
            ev.report = report;
            m_reports.append(ev);
        } else if (isApplError) {
            const QString errDetail = QStringLiteral("LastApplError error=%1 addCause=%2")
                                          .arg(applErr.error)
                                          .arg(applErr.addCause);
            if (side->pending.kind == ReqControlWrite) {
                m_recentControl.active = false;
                handleControlPendingFailure(side, applErr.addCause, errDetail);
            } else if (m_recentControl.active && m_recentControl.netSide == side->netSide
                       && !deadlineReached(nowMs, m_recentControl.writtenAtMs,
                                           m_config.requestTimeoutMs > 0 ? m_config.requestTimeoutMs
                                                                         : 5000)) {
                // 增强安全控制下 WriteResponse(ok) 之后到达的 LastApplError：补发否定事件并清除选择态。
                Iec61850ControlEvent ev;
                ev.ctrlSignalId = m_recentControl.ctrlSignalId;
                ev.controlStep = m_recentControl.controlStep;
                ev.success = false;
                ev.addCause = applErr.addCause;
                ev.detail = errDetail;
                m_recentControl.active = false;
                m_selection.active = false;
                m_controlEvents.append(ev);
            } else if (m_selection.active && m_selection.netSide == side->netSide) {
                m_selection.active = false;
            }
        }
    }
}

void Iec61850ClientSession::handleConfirmedResp(SideState* side, const MmsConfirmedRespInfo& resp,
                                                qint64 nowMs)
{
    if (side->pending.kind == ReqNone || side->pending.invokeId != resp.invokeId) {
        return;
    }
    const PendingReq req = side->pending;
    side->pending = PendingReq();

    if (req.kind == ReqRcbStep) {
        if (!resp.writeOk) {
            // EntryID 过期或 RptEna=0 失败时清除无效 EntryID 并继续下一步，避免卡死订阅。
            if (req.rcbStep == StepEntryId && req.rcbIndex >= 0
                && req.rcbIndex < side->rcbs.size()) {
                m_entryIds.remove(side->rcbs.at(req.rcbIndex).rcbKey);
            } else if (req.rcbStep == StepEnable) {
                // RptEna=1 拒绝则跳过此 RCB 继续下一个，待静默巡检重试。
                ++side->currentRcbIndex;
                side->currentRcbStep = StepDisable;
                startNextRcbStep(side, nowMs);
                return;
            }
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
            ev.success = true;
            m_recentControl.active = true;
            m_recentControl.ctrlSignalId = req.ctrlSignalId;
            m_recentControl.controlStep = req.controlStep;
            m_recentControl.netSide = side->netSide;
            m_recentControl.writtenAtMs = nowMs;
            if (req.controlStep == kControlStepSelected) {
                m_selection.active = true;
                m_selection.ctrlSignalId = req.ctrlSignalId;
                m_selection.baseVarRef = req.controlFullRef;
                m_selection.netSide = side->netSide;
                m_selection.selectedAtMs = nowMs;
            } else {
                m_selection.active = false;
            }
        } else {
            ev.success = false;
            ev.addCause = resp.dataAccessError;
            ev.detail = QStringLiteral("MMS Write DataAccessError=%1").arg(resp.dataAccessError);
            m_selection.active = false;
            m_recentControl.active = false;
        }
        m_controlEvents.append(ev);
    }
}

void Iec61850ClientSession::handleConfirmedError(SideState* side, const MmsConfirmedErrorInfo& err,
                                                 qint64 nowMs)
{
    if (side->pending.kind == ReqNone || side->pending.invokeId != err.invokeId) {
        return;
    }
    const PendingReq req = side->pending;
    side->pending = PendingReq();

    if (req.kind == ReqRcbStep) {
        if (req.rcbStep == StepEntryId && req.rcbIndex >= 0 && req.rcbIndex < side->rcbs.size()) {
            m_entryIds.remove(side->rcbs.at(req.rcbIndex).rcbKey);
        }
        advanceRcbStep(side, nowMs);
        return;
    }
    if (req.kind == ReqControlAttr || req.kind == ReqControlWrite) {
        Iec61850ControlEvent ev;
        ev.ctrlSignalId = req.ctrlSignalId;
        ev.controlStep = req.controlStep;
        ev.success = false;
        ev.addCause = err.errorCode;
        ev.detail = QStringLiteral("MMS ConfirmedError class=%1 code=%2")
                        .arg(err.errorClass)
                        .arg(err.errorCode);
        m_selection.active = false;
        m_controlEvents.append(ev);
    }
}

void Iec61850ClientSession::handleControlPendingFailure(SideState* side, int addCause,
                                                        const QString& detail)
{
    const PendingReq req = side->pending;
    side->pending = PendingReq();
    m_selection.active = false;
    Iec61850ControlEvent ev;
    ev.ctrlSignalId = req.ctrlSignalId;
    ev.controlStep = req.controlStep;
    ev.success = false;
    ev.addCause = addCause;
    ev.detail = detail;
    m_controlEvents.append(ev);
}

void Iec61850ClientSession::failSide(SideState* side, qint64 nowMs)
{
    Q_UNUSED(nowMs);
    if (side->pending.kind == ReqControlAttr || side->pending.kind == ReqControlWrite) {
        handleControlPendingFailure(side, -1, QStringLiteral("关联中断"));
    }
    const int netSide = side->netSide;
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
        m_controlEvents.append(ev);
        return;
    }
    // 控制报文里的 UtcTime 字段必须为真实墙上 UTC 毫秒，而超时计算沿用调用方传入的单调时钟 nowMs。
    const qint64 utcWallMs = QDateTime::currentMSecsSinceEpoch();
    const QByteArray payload = encodeMmsControlStruct(
        ctlBoolVal, ctlValMode, numericVal, 2 /* station-control */, QByteArray("arp3000"), ctlNum,
        utcWallMs, false, checkBits, isCancel);
    const quint32 inv = allocInvokeId(side);
    side->pending = PendingReq();
    side->pending.kind = ReqControlWrite;
    side->pending.invokeId = inv;
    side->pending.sentAtMs = nowMs;
    side->pending.ctrlSignalId = ctrlSignalId;
    side->pending.controlStep = controlStep;
    side->pending.controlFullRef = targetVarRef;
    side->pending.ctlBoolVal = ctlBoolVal;
    side->pending.ctlValMode = ctlValMode;
    side->pending.numericVal = numericVal;
    side->pending.checkBits = checkBits;
    sendOsiMms(side, encodeMmsWriteRequest(inv, dom, item, payload));
}

bool Iec61850ClientSession::requestControl(qint64 ctrlSignalId, const QString& mmsVarName,
                                           int controlStep, bool ctlBoolVal, int ctlValMode,
                                           double numericVal, quint8 checkBits, qint64 nowMs)
{
    const int sideId = (controlStep == kControlStepExecuting || controlStep == kControlStepCancel)
                               && m_selection.active && sideReady(m_selection.netSide)
                           ? m_selection.netSide
                           : pickControlSide();
    if (sideId == NetSideNone) {
        return false;
    }
    SideState* side = &m_sides[sideIndexOf(sideId)];
    if (side->pending.kind == ReqControlAttr || side->pending.kind == ReqControlWrite) {
        return false;
    }
    const bool isSbow = mmsVarName.contains(QStringLiteral("$SBOw"));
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
            m_controlEvents.append(ev);
            return true;
        }
        if (controlStep == kControlStepCancel) {
            m_selection.active = false;
            Iec61850ControlEvent ev;
            ev.ctrlSignalId = ctrlSignalId;
            ev.controlStep = controlStep;
            ev.success = true;
            m_controlEvents.append(ev);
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
            m_controlEvents.append(ev);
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
        side->pending = PendingReq();
        side->pending.kind = ReqControlAttr;
        side->pending.invokeId = inv;
        side->pending.sentAtMs = nowMs;
        side->pending.ctrlSignalId = ctrlSignalId;
        side->pending.controlStep = controlStep;
        side->pending.controlFullRef = targetRef;
        side->pending.ctlBoolVal = ctlBoolVal;
        side->pending.ctlValMode = ctlValMode;
        side->pending.numericVal = numericVal;
        side->pending.checkBits = checkBits;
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
    if (m_reports.isEmpty() || out == nullptr) {
        return false;
    }
    *out = m_reports.takeFirst();
    return true;
}

bool Iec61850ClientSession::takeControlEvent(Iec61850ControlEvent* out)
{
    if (m_controlEvents.isEmpty() || out == nullptr) {
        return false;
    }
    *out = m_controlEvents.takeFirst();
    return true;
}

bool Iec61850ClientSession::takeEntryIdUpdate(Iec61850EntryIdUpdate* out)
{
    if (m_entryIdUpdates.isEmpty() || out == nullptr) {
        return false;
    }
    *out = m_entryIdUpdates.takeFirst();
    return true;
}

SessionTick Iec61850ClientSession::onTick(qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    const int reqTimeout = m_config.requestTimeoutMs > 0 ? m_config.requestTimeoutMs : 5000;
    const int kaInterval = m_config.keepaliveIntervalMs > 0 ? m_config.keepaliveIntervalMs : 20000;
    const int kaLimit = m_config.keepaliveFailLimit > 0 ? m_config.keepaliveFailLimit : 3;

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
        // 在途请求超时检查
        if (side->pending.kind != ReqNone) {
            if (deadlineReached(nowMs, side->pending.sentAtMs, reqTimeout)) {
                const PendingReq expired = side->pending;
                side->pending = PendingReq();
                if (expired.kind == ReqKeepalive) {
                    ++side->missedKeepalives;
                    side->lastKeepaliveMs = nowMs;
                    if (side->missedKeepalives >= kaLimit) {
                        setLastError(SessionTimeout);
                        failSide(side, nowMs);
                    }
                } else if (expired.kind == ReqRcbStep) {
                    setLastError(SessionTimeout);
                    failSide(side, nowMs);
                } else if (expired.kind == ReqControlAttr || expired.kind == ReqControlWrite) {
                    Iec61850ControlEvent ev;
                    ev.ctrlSignalId = expired.ctrlSignalId;
                    ev.controlStep = expired.controlStep;
                    ev.success = false;
                    ev.addCause = -2;
                    ev.detail = QStringLiteral("MMS 控制应答超时");
                    m_selection.active = false;
                    m_controlEvents.append(ev);
                }
            }
            continue;
        }
        if (side->phase != AssocReady) {
            continue;
        }
        // 1. VMD 级 GetNameList 周期保活（默认 20 秒）
        if (deadlineReached(nowMs, side->lastKeepaliveMs, kaInterval)) {
            const quint32 inv = allocInvokeId(side);
            side->pending = PendingReq();
            side->pending.kind = ReqKeepalive;
            side->pending.invokeId = inv;
            side->pending.sentAtMs = nowMs;
            side->lastKeepaliveMs = nowMs;
            sendOsiMms(side, encodeMmsGetNameListRequest(inv, 9));
            continue;
        }
        // 2. 静默 RCB 补发 $GI=1（最多 4 次，超限重新 8 步使能）
        if (m_config.rcbSilentTimeoutMs > 0) {
            for (int r = 0; r < side->rcbs.size(); ++r) {
                RcbRuntime& rt = side->rcbs[r];
                if (!rt.enabled || !deadlineReached(nowMs, rt.lastReportMs,
                                                    m_config.rcbSilentTimeoutMs)) {
                    continue;
                }
                if (rt.giRetries >= m_config.rcbGiMaxRetries) {
                    // 连续补召无响应：重新走 8 步使能该 RCB。
                    rt.enabled = false;
                    rt.giRetries = 0;
                    side->phase = AssocEnablingRcb;
                    side->currentRcbIndex = r;
                    side->currentRcbStep = StepDisable;
                    startNextRcbStep(side, nowMs);
                    break;
                }
                ++rt.giRetries;
                rt.lastReportMs = nowMs;
                const quint32 inv = allocInvokeId(side);
                side->pending = PendingReq();
                side->pending.kind = ReqSilentGi;
                side->pending.invokeId = inv;
                side->pending.sentAtMs = nowMs;
                side->pending.rcbIndex = r;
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
        if (side->pending.kind == ReqControlAttr || side->pending.kind == ReqControlWrite) {
            handleControlPendingFailure(side, -1, QStringLiteral("网侧断开"));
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
