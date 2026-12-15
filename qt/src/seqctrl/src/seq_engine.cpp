#include "arp/seqctrl/seq_engine.h"

#include "arp/scada/records.h"

#include <algorithm>
#include <cmath>

namespace arp {
namespace seqctrl {

namespace {

const qint64 kDefaultControlTimeoutMs = 30000;
const qint64 kDefaultAffirmSec = 15;
const qint64 kDefaultTicketOvertimeSec = 300;
const qint64 kActTacticSeq = 8;
const qint64 kActTacticSg = 9;

bool isActiveState(RunState s) {
    return s == RunState::Running || s == RunState::Paused || s == RunState::WaitProceed ||
           s == RunState::WaitManualConfirm;
}

}  // namespace

SeqEngine::SeqEngine()
    : m_catalog(),
      m_evaluator(),
      m_controlTimeoutMs(kDefaultControlTimeoutMs),
      m_activeTicket(),
      m_stepByStep(false),
      m_useSbo(true),
      m_origin(),
      m_commandSource(rtdb::CommandSourceTicket),
      m_sourceChannel(0),
      m_peerEndpoint(),
      m_ticketStartMonoMs(0),
      m_stepPhaseStartMonoMs(0),
      m_pendingRequestId(0),
      m_hasActiveSelection(false),
      m_waitingFailureRetry(false),
      m_lastDispatchedCmd(),
      m_currentWfResult(),
      m_standaloneOldSg(0),
      m_standaloneTargetKind(rtdb::SetpointTargetArpSet),
      m_snapshot() {}

void SeqEngine::setCatalog(const SeqCatalog &catalog) {
    m_catalog = catalog;
    m_evaluator.clearCache();
}

bool SeqEngine::busy() const { return isActiveState(m_snapshot.state); }

const ControlMeta *SeqEngine::resolveControlMeta(const SeqTicketItem &item,
                                                 qint64 *targetKindOut) const {
    const bool preferControl =
        (item.ADDITIONALTYPE != StepSetpoint && item.ADDITIONALTYPE != StepSettingGroup) ||
        (m_snapshot.isStandaloneSg && m_standaloneTargetKind == rtdb::SetpointTargetControl);
    auto lookup = [&](const QHash<qint64, ControlMeta> &table, qint64 kind) -> const ControlMeta * {
        const QHash<qint64, ControlMeta>::const_iterator it = table.constFind(item.DEVICEID);
        if (it == table.constEnd()) {
            return nullptr;
        }
        if (targetKindOut != nullptr) {
            *targetKindOut = kind;
        }
        return &it.value();
    };
    if (preferControl) {
        return lookup(m_catalog.controls, rtdb::SetpointTargetControl);
    }
    const ControlMeta *sp = lookup(m_catalog.setpoints, rtdb::SetpointTargetArpSet);
    return sp != nullptr ? sp : lookup(m_catalog.controls, rtdb::SetpointTargetControl);
}

ConditionOutcome SeqEngine::evalScriptId(qint64 scriptId, calc::PointSource *source) const {
    ConditionOutcome out;
    if (scriptId <= 0) {
        out.verdict = ConditionVerdict::Satisfied;
        return out;
    }
    const QHash<qint64, QString>::const_iterator it = m_catalog.scripts.constFind(scriptId);
    if (it == m_catalog.scripts.constEnd()) {
        out.verdict = ConditionVerdict::Error;
        out.detail = QStringLiteral("脚本公式 SCRIPTID=%1 不存在").arg(scriptId);
        return out;
    }
    return m_evaluator.evaluate(it.value(), source);
}

wf::CheckResult SeqEngine::runWfCheck(const SeqTicketItem &item, const ControlMeta *meta,
                                      qint64 fallbackBayId, qint64 fallbackSiteId,
                                      const wf::StateView &view, wf::Checker *wfChecker,
                                      bool rehearsal, const QString &opName,
                                      const QString &supName) const {
    wf::CheckResult res;
    if (wfChecker == nullptr) {
        res.allowed = true;
        res.wfResult = wf::WfResultNotChecked;
        res.permit = wf::Permit::NotChecked;
        res.source = wf::CheckSource::NotChecked;
        res.message = QStringLiteral("未接入五防校验器");
        return res;
    }
    wf::OperationRequest wfReq;
    wfReq.CTRLSIGNALID =
        (meta != nullptr && meta->targetKind == rtdb::SetpointTargetControl) ? meta->signalId : 0;
    wfReq.EQUIPID = meta != nullptr ? meta->equipId : 0;
    wfReq.YXID = meta != nullptr ? meta->linkedYxId : 0;
    wfReq.BAYID = (meta != nullptr && meta->bayId > 0) ? meta->bayId : fallbackBayId;
    wfReq.SITEID = (meta != nullptr && meta->siteId > 0) ? meta->siteId : fallbackSiteId;
    wfReq.OPERTYPE = (item.ADDITIONALTYPE == StepControl)
                         ? item.OPERTYPE
                         : static_cast<qint64>(scada::oper_type::Close);
    wfReq.operatorName = opName;
    wfReq.supervisorName = supName;
    wfReq.rehearsal = rehearsal;
    wfReq.ticketId = item.SEQCTRLTICKETID;
    wfReq.ticketItem = item.SEQCTRLTICKETITEMNO;

    bool invoked = false;
    wfChecker->check(wfReq, view, [&](const wf::CheckResult &r) {
        res = r;
        invoked = true;
    });
    if (!invoked) {
        res.allowed = false;
        res.wfResult = wf::WfResultUnavailable;
        res.permit = wf::Permit::Refused;
        res.source = wf::CheckSource::Config;
        res.message = QStringLiteral("五防校验器未同步返回结论");
    }
    return res;
}

bool SeqEngine::evaluateGroupState(qint64 groupId, calc::PointSource *source,
                                   DevStatus *out) const {
    QVector<DevStatus> list;
    for (QHash<qint64, DevStatus>::const_iterator it = m_catalog.statuses.constBegin();
         it != m_catalog.statuses.constEnd(); ++it) {
        if (it.value().DEVSTATUSGROUPID == groupId) {
            list.append(it.value());
        }
    }
    std::sort(list.begin(), list.end(), [](const DevStatus &a, const DevStatus &b) {
        if (a.DEVSTATUSINGROUPNO != b.DEVSTATUSINGROUPNO) {
            return a.DEVSTATUSINGROUPNO < b.DEVSTATUSINGROUPNO;
        }
        return a.DEVSTATUSID < b.DEVSTATUSID;
    });
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).DEVSTATUSFORMULAID <= 0) {
            continue;
        }
        const ConditionOutcome co = evalScriptId(list.at(i).DEVSTATUSFORMULAID, source);
        if (co.verdict == ConditionVerdict::Satisfied) {
            if (out != nullptr) {
                *out = list.at(i);
            }
            return true;
        }
    }
    return false;
}

bool SeqEngine::findTicketForTransition(qint64 groupId, qint64 sourceStateId, qint64 targetStateNo,
                                        qint64 *ticketIdOut, QString *error) const {
    qint64 targetStateId = 0;
    for (QHash<qint64, DevStatus>::const_iterator it = m_catalog.statuses.constBegin();
         it != m_catalog.statuses.constEnd(); ++it) {
        if (it.value().DEVSTATUSGROUPID == groupId &&
            it.value().DEVSTATUSINGROUPNO == targetStateNo) {
            targetStateId = it.value().DEVSTATUSID;
            break;
        }
    }
    if (targetStateId <= 0) {
        if (error != nullptr) {
            *error =
                QStringLiteral("设备态组 %1 不存在目标态序号 %2").arg(groupId).arg(targetStateNo);
        }
        return false;
    }

    qint64 matchedDirect = 0;
    qint64 fallbackMulti = 0;
    for (QHash<qint64, SeqTicket>::const_iterator it = m_catalog.tickets.constBegin();
         it != m_catalog.tickets.constEnd(); ++it) {
        const SeqTicket &t = it.value();
        if (t.DEVSTATUSGROUPID != groupId || t.TARGETDEVSTATEID != targetStateId) {
            continue;
        }
        if (t.SOURCEDEVSTATEID == sourceStateId) {
            if (matchedDirect == 0 || t.SEQCTRLTICKETID < matchedDirect) {
                matchedDirect = t.SEQCTRLTICKETID;
            }
        } else if (t.MULTISRCTICKETPROPERTY != 0) {
            if (fallbackMulti == 0 || t.SEQCTRLTICKETID < fallbackMulti) {
                fallbackMulti = t.SEQCTRLTICKETID;
            }
        }
    }
    if (matchedDirect > 0) {
        if (ticketIdOut != nullptr) {
            *ticketIdOut = matchedDirect;
        }
        return true;
    }
    if (fallbackMulti > 0) {
        if (ticketIdOut != nullptr) {
            *ticketIdOut = fallbackMulti;
        }
        return true;
    }
    if (error != nullptr) {
        *error = QStringLiteral("未找到设备态组 %1 从源态 %2 到目标态 %3 的顺控票")
                     .arg(groupId)
                     .arg(sourceStateId)
                     .arg(targetStateId);
    }
    return false;
}

bool SeqEngine::rehearseStep(const SeqTicketItem &item, qint64 fallbackBayId, qint64 fallbackSiteId,
                             wf::SimulatedStateView *simView, SimulatedPointSource *simPoints,
                             wf::Checker *wfChecker, const QString &opName, const QString &supName,
                             RehearsalItemResult *out) const {
    out->itemNo = item.SEQCTRLTICKETITEMNO;
    out->desc = item.SEQCTRLTICKETITEMDESC;
    out->passed = false;

    if (item.EXECUTECONDITIONID > 0) {
        const ConditionOutcome pre = evalScriptId(item.EXECUTECONDITIONID, simPoints);
        if (pre.verdict != ConditionVerdict::Satisfied) {
            out->message = QStringLiteral("前置条件不满足：%1")
                               .arg(pre.detail.isEmpty() ? QStringLiteral("条件为假") : pre.detail);
            return false;
        }
    }

    if (item.ADDITIONALTYPE == StepControl) {
        qint64 tk = rtdb::SetpointTargetControl;
        const ControlMeta *meta = resolveControlMeta(item, &tk);
        if (meta == nullptr) {
            out->message = QStringLiteral("找不到遥控点 CTRLSIGNALID=%1").arg(item.DEVICEID);
            return false;
        }
        const wf::CheckResult wfRes = runWfCheck(item, meta, fallbackBayId, fallbackSiteId,
                                                 *simView, wfChecker, true, opName, supName);
        if (!wfRes.allowed) {
            out->message = QStringLiteral("五防校验拒绝：%1").arg(wfRes.message);
            return false;
        }
        if (meta->linkedYxId > 0) {
            double targetPos = 0.0;
            if (wf::targetPositionOf(item.OPERTYPE, &targetPos)) {
                simView->setDigital(meta->linkedYxId, targetPos, 0);
                simPoints->setDigital(meta->linkedYxId, targetPos, 0, true);
            }
        }
        out->passed = true;
        out->message = wfRes.message.isEmpty() ? QStringLiteral("五防预演通过") : wfRes.message;
        return true;
    }

    if (item.ADDITIONALTYPE == StepSettingGroup) {
        const quint32 sg = parseSettingGroupNumber(item);
        qint64 tk = rtdb::SetpointTargetArpSet;
        const ControlMeta *meta = resolveControlMeta(item, &tk);
        if (sg == 0u || sg > 255u) {
            out->message = QStringLiteral("非法定值区号（需 1~255）");
            return false;
        }
        if (meta == nullptr) {
            out->message = QStringLiteral("找不到定值区控制点 ID=%1").arg(item.DEVICEID);
            return false;
        }
        const wf::CheckResult wfRes = runWfCheck(item, meta, fallbackBayId, fallbackSiteId,
                                                 *simView, wfChecker, true, opName, supName);
        if (!wfRes.allowed) {
            out->message = QStringLiteral("五防/挂牌拒绝定值区切换：%1").arg(wfRes.message);
            return false;
        }
        out->passed = true;
        out->message = QStringLiteral("定值区切至 %1 区预演通过").arg(sg);
        return true;
    }

    if (item.ADDITIONALTYPE == StepSetpoint) {
        qint64 tk = rtdb::SetpointTargetArpSet;
        const ControlMeta *meta = resolveControlMeta(item, &tk);
        if (meta == nullptr) {
            out->message = QStringLiteral("找不到遥设点 ID=%1").arg(item.DEVICEID);
            return false;
        }
        const wf::CheckResult wfRes = runWfCheck(item, meta, fallbackBayId, fallbackSiteId,
                                                 *simView, wfChecker, true, opName, supName);
        if (!wfRes.allowed) {
            out->message = QStringLiteral("五防/挂牌拒绝遥设：%1").arg(wfRes.message);
            return false;
        }
        out->passed = true;
        out->message = QStringLiteral("遥设项预演通过");
        return true;
    }

    if (item.ADDITIONALTYPE == StepCheck) {
        const qint64 condId =
            item.CONFIRMCONDITIONID > 0 ? item.CONFIRMCONDITIONID : item.EXECUTECONDITIONID;
        const ConditionOutcome co = evalScriptId(condId, simPoints);
        out->passed = (co.verdict == ConditionVerdict::Satisfied);
        out->message = out->passed ? QStringLiteral("检查条件满足")
                                   : QStringLiteral("检查条件不满足：%1").arg(co.detail);
        return out->passed;
    }

    if (item.ADDITIONALTYPE == StepDelay) {
        out->passed = true;
        out->message = QStringLiteral("延时 %1 秒").arg(std::max<qint64>(0, item.DELAYTIME));
        return true;
    }

    if (item.ADDITIONALTYPE == StepManualConfirm) {
        out->passed = true;
        out->message = QStringLiteral("人工确认项");
        return true;
    }

    out->message = QStringLiteral("不支持的顺控动作类型 %1").arg(item.ADDITIONALTYPE);
    return false;
}

RehearsalReport SeqEngine::rehearse(qint64 ticketId, const wf::StateView &liveView,
                                    calc::PointSource *livePoints, wf::Checker *wfChecker,
                                    const QString &operatorName,
                                    const QString &supervisorName) const {
    RehearsalReport rep;
    rep.ticketId = ticketId;

    const QHash<qint64, SeqTicket>::const_iterator tit = m_catalog.tickets.constFind(ticketId);
    if (tit == m_catalog.tickets.constEnd()) {
        rep.summary = QStringLiteral("顺控票 %1 不存在").arg(ticketId);
        return rep;
    }
    const SeqTicket &ticket = tit.value();
    rep.ticketName = ticket.SEQCTRLTICKETNAME;
    if (ticket.items.isEmpty()) {
        rep.summary = QStringLiteral("顺控票 %1 没有任何操作项").arg(ticketId);
        return rep;
    }

    wf::SimulatedStateView simView(&liveView, true);
    SimulatedPointSource simPoints(livePoints);

    // 1. 异常公式不得已触发、缺失或出错（故障安全）。
    if (ticket.ERROREXPID > 0) {
        const ConditionOutcome errCo = evalScriptId(ticket.ERROREXPID, &simPoints);
        if (errCo.verdict != ConditionVerdict::NotSatisfied) {
            rep.summary = (errCo.verdict == ConditionVerdict::Satisfied)
                              ? QStringLiteral("预演拒绝：异常中止公式(SCRIPTID=%1)当前已触发")
                                    .arg(ticket.ERROREXPID)
                              : QStringLiteral("预演拒绝：异常中止公式(SCRIPTID=%1)状态不明或求值出错(%2)")
                                    .arg(ticket.ERROREXPID)
                                    .arg(errCo.detail);
            return rep;
        }
    }

    // 2. 起始设备态校验（非多源态票时严格核验；显式配置了起始态但记录或公式缺失时一律拒绝）。
    if (ticket.SOURCEDEVSTATEID > 0 && ticket.MULTISRCTICKETPROPERTY == 0) {
        const QHash<qint64, DevStatus>::const_iterator sit =
            m_catalog.statuses.constFind(ticket.SOURCEDEVSTATEID);
        if (sit == m_catalog.statuses.constEnd()) {
            rep.summary = QStringLiteral("预演拒绝：配置的起始设备态(ID=%1)不存在")
                              .arg(ticket.SOURCEDEVSTATEID);
            return rep;
        }
        if (sit.value().DEVSTATUSFORMULAID <= 0 ||
            m_catalog.scripts.value(sit.value().DEVSTATUSFORMULAID).trimmed().isEmpty()) {
            rep.summary = QStringLiteral("预演拒绝：起始设备态「%1」(ID=%2)未配置有效判据公式")
                              .arg(sit.value().DEVSTATUSNAME)
                              .arg(ticket.SOURCEDEVSTATEID);
            return rep;
        }
        const ConditionOutcome srcCo = evalScriptId(sit.value().DEVSTATUSFORMULAID, &simPoints);
        if (srcCo.verdict != ConditionVerdict::Satisfied) {
            rep.summary = QStringLiteral("预演失败：当前不满足起始设备态「%1」(%2)")
                              .arg(sit.value().DEVSTATUSNAME, srcCo.detail);
            return rep;
        }
    }

    // 3. 逐项在模拟断面上校核执行前条件与五防规则，通过后推演模拟开关位置。
    for (int i = 0; i < ticket.items.size(); ++i) {
        RehearsalItemResult ir;
        const bool ok = rehearseStep(ticket.items.at(i), ticket.BAYID, ticket.SITEID, &simView,
                                     &simPoints, wfChecker, operatorName, supervisorName, &ir);
        rep.items.append(ir);
        if (!ok) {
            rep.failedItemNo = ir.itemNo;
            rep.summary = QStringLiteral("第 %1 项预演失败：%2").arg(ir.itemNo).arg(ir.message);
            return rep;
        }
    }

    // 4. 校验目标终态公式（显式配置了目标态但记录或公式缺失时严禁静默跳过）。
    if (ticket.TARGETDEVSTATEID > 0) {
        const QHash<qint64, DevStatus>::const_iterator dstIt =
            m_catalog.statuses.constFind(ticket.TARGETDEVSTATEID);
        if (dstIt == m_catalog.statuses.constEnd()) {
            rep.summary = QStringLiteral("预演失败：配置的目标设备态(ID=%1)不存在")
                              .arg(ticket.TARGETDEVSTATEID);
            return rep;
        }
        if (dstIt.value().DEVSTATUSFORMULAID <= 0 ||
            m_catalog.scripts.value(dstIt.value().DEVSTATUSFORMULAID).trimmed().isEmpty()) {
            rep.summary = QStringLiteral("预演失败：目标设备态「%1」(ID=%2)未配置有效判据公式")
                              .arg(dstIt.value().DEVSTATUSNAME)
                              .arg(ticket.TARGETDEVSTATEID);
            return rep;
        }
        const ConditionOutcome dstCo =
            evalScriptId(dstIt.value().DEVSTATUSFORMULAID, &simPoints);
        if (dstCo.verdict != ConditionVerdict::Satisfied) {
            rep.summary = QStringLiteral("预演完成全部步骤后未满足目标设备态「%1」")
                              .arg(dstIt.value().DEVSTATUSNAME);
            return rep;
        }
    }

    rep.passed = true;
    rep.summary = QStringLiteral("模拟预演通过（共 %1 项）").arg(rep.items.size());
    return rep;
}

bool SeqEngine::startTicket(const StartTicketRequest &req, calc::PointSource *livePoints,
                            qint64 nowUtcMs, qint64 nowMonoMs, const SeqCallbacks &cb,
                            QString *error) {
    if (busy()) {
        if (error != nullptr) {
            *error = QStringLiteral("当前已有顺控票 %1 正在执行").arg(m_snapshot.ticketId);
        }
        return false;
    }
    const QHash<qint64, SeqTicket>::const_iterator it = m_catalog.tickets.constFind(req.ticketId);
    if (it == m_catalog.tickets.constEnd()) {
        if (error != nullptr) {
            *error = QStringLiteral("顺控票 %1 不存在").arg(req.ticketId);
        }
        return false;
    }
    const SeqTicket &ticket = it.value();
    if (ticket.items.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("顺控票 %1 没有操作项").arg(req.ticketId);
        }
        return false;
    }

    if (ticket.ERROREXPID > 0) {
        const ConditionOutcome errCo = evalScriptId(ticket.ERROREXPID, livePoints);
        if (errCo.verdict != ConditionVerdict::NotSatisfied) {
            if (error != nullptr) {
                *error = (errCo.verdict == ConditionVerdict::Satisfied)
                             ? QStringLiteral("异常中止公式当前已触发，禁止启动顺控票")
                             : QStringLiteral("异常中止公式状态不明或求值出错(%1)，禁止启动顺控票")
                                   .arg(errCo.detail);
            }
            return false;
        }
    }

    if (!req.skipSourceCheck && ticket.SOURCEDEVSTATEID > 0 && ticket.MULTISRCTICKETPROPERTY == 0) {
        const QHash<qint64, DevStatus>::const_iterator sit =
            m_catalog.statuses.constFind(ticket.SOURCEDEVSTATEID);
        if (sit == m_catalog.statuses.constEnd()) {
            if (error != nullptr) {
                *error = QStringLiteral("配置的起始设备态(ID=%1)不存在，禁止启动顺控票")
                             .arg(ticket.SOURCEDEVSTATEID);
            }
            return false;
        }
        if (sit.value().DEVSTATUSFORMULAID <= 0 ||
            m_catalog.scripts.value(sit.value().DEVSTATUSFORMULAID).trimmed().isEmpty()) {
            if (error != nullptr) {
                *error =
                    QStringLiteral("起始设备态「%1」(ID=%2)未配置有效判据公式，禁止启动顺控票")
                        .arg(sit.value().DEVSTATUSNAME)
                        .arg(ticket.SOURCEDEVSTATEID);
            }
            return false;
        }
        const ConditionOutcome srcCo = evalScriptId(sit.value().DEVSTATUSFORMULAID, livePoints);
        if (srcCo.verdict != ConditionVerdict::Satisfied) {
            if (error != nullptr) {
                *error = QStringLiteral("当前设备状态不满足起始设备态「%1」")
                             .arg(sit.value().DEVSTATUSNAME);
            }
            return false;
        }
    }

    if (ticket.TARGETDEVSTATEID > 0) {
        const QHash<qint64, DevStatus>::const_iterator dstIt =
            m_catalog.statuses.constFind(ticket.TARGETDEVSTATEID);
        if (dstIt == m_catalog.statuses.constEnd()) {
            if (error != nullptr) {
                *error = QStringLiteral("配置的目标设备态(ID=%1)不存在，禁止启动顺控票")
                             .arg(ticket.TARGETDEVSTATEID);
            }
            return false;
        }
        if (dstIt.value().DEVSTATUSFORMULAID <= 0 ||
            m_catalog.scripts.value(dstIt.value().DEVSTATUSFORMULAID).trimmed().isEmpty()) {
            if (error != nullptr) {
                *error =
                    QStringLiteral("目标设备态「%1」(ID=%2)未配置有效判据公式，禁止启动顺控票")
                        .arg(dstIt.value().DEVSTATUSNAME)
                        .arg(ticket.TARGETDEVSTATEID);
            }
            return false;
        }
    }

    m_activeTicket = ticket;
    m_stepByStep = req.stepByStep;
    m_useSbo = req.useSbo;
    m_origin = req.origin.isEmpty() ? QStringLiteral("顺控服务") : req.origin;
    m_commandSource = req.commandSource != rtdb::CommandSourceUnknown
                          ? req.commandSource
                          : static_cast<qint64>(rtdb::CommandSourceTicket);
    m_sourceChannel = req.sourceChannel;
    m_peerEndpoint = req.peerEndpoint;
    m_ticketStartMonoMs = nowMonoMs;
    m_stepPhaseStartMonoMs = nowMonoMs;
    m_pendingRequestId = 0;
    m_hasActiveSelection = false;
    m_waitingFailureRetry = false;
    m_standaloneOldSg = 0;

    m_snapshot = ExecutionSnapshot();
    m_snapshot.state = req.stepByStep ? RunState::WaitProceed : RunState::Running;
    m_snapshot.isStandaloneSg = false;
    m_snapshot.ticketId = ticket.SEQCTRLTICKETID;
    m_snapshot.ticketName = ticket.SEQCTRLTICKETNAME;
    m_snapshot.groupId = ticket.DEVSTATUSGROUPID;
    m_snapshot.currentStepIndex = 0;
    m_snapshot.startedAtUtcMs = nowUtcMs;
    m_snapshot.operatorName = req.operatorName;
    m_snapshot.supervisorName = req.supervisorName;
    m_snapshot.message = req.stepByStep ? QStringLiteral("已就绪，等待逐项启动第 1 步")
                                        : QStringLiteral("顺控开始执行");
    m_snapshot.steps.reserve(ticket.items.size());
    for (int i = 0; i < ticket.items.size(); ++i) {
        StepProgress sp;
        sp.itemId = ticket.items.at(i).SEQCTRLTICKETITEMID;
        sp.itemNo = ticket.items.at(i).SEQCTRLTICKETITEMNO;
        sp.desc = ticket.items.at(i).SEQCTRLTICKETITEMDESC;
        sp.actionType = ticket.items.at(i).ADDITIONALTYPE;
        sp.status = StepStatus::Pending;
        m_snapshot.steps.append(sp);
    }

    recordAudit(
        5, kActTacticSeq, QStringLiteral("顺控票启动"),
        QStringLiteral("票号=%1 共%2步").arg(ticket.SEQCTRLTICKETID).arg(ticket.items.size()),
        QString(), ticket.SEQCTRLTICKETNAME, nowUtcMs, cb);
    return true;
}

bool SeqEngine::startSettingGroupSwitch(const SettingGroupRequest &req, qint64 nowUtcMs,
                                        qint64 nowMonoMs, const SeqCallbacks &cb, QString *error) {
    if (busy()) {
        if (error != nullptr) {
            *error = QStringLiteral("当前已有顺控任务正在执行");
        }
        return false;
    }
    if (req.targetGroup == 0u || req.targetGroup > 255u) {
        if (error != nullptr) {
            *error = QStringLiteral("定值区号必须为 1~255 的正整数");
        }
        return false;
    }
    const ControlMeta *meta = nullptr;
    if (req.targetKind == rtdb::SetpointTargetControl) {
        const QHash<qint64, ControlMeta>::const_iterator it =
            m_catalog.controls.constFind(req.targetSignalId);
        if (it != m_catalog.controls.constEnd()) {
            meta = &it.value();
        }
    } else {
        const QHash<qint64, ControlMeta>::const_iterator it =
            m_catalog.setpoints.constFind(req.targetSignalId);
        if (it != m_catalog.setpoints.constEnd()) {
            meta = &it.value();
        }
    }
    if (meta == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("找不到定值区目标点(kind=%1, id=%2)")
                         .arg(req.targetKind)
                         .arg(req.targetSignalId);
        }
        return false;
    }

    SeqTicket synth;
    synth.SEQCTRLTICKETID = 900000 + req.targetSignalId;
    synth.SEQCTRLTICKETNAME = QStringLiteral("定值区切换(%1 -> %2区)")
                                  .arg(meta->unitName.isEmpty() ? meta->signalName : meta->unitName)
                                  .arg(req.targetGroup);
    synth.TICKETTYPE = TicketSettingGroup;
    synth.OVERTIME = 60;
    synth.SITEID = meta->siteId;
    synth.BAYID = meta->bayId;

    SeqTicketItem item;
    item.SEQCTRLTICKETITEMID = 1;
    item.SEQCTRLTICKETID = synth.SEQCTRLTICKETID;
    item.SEQCTRLTICKETITEMNO = 1;
    item.SEQCTRLTICKETITEMDESC = synth.SEQCTRLTICKETNAME;
    item.DEVICEID = req.targetSignalId;
    item.OPERTYPE = static_cast<qint64>(req.targetGroup);
    item.ADDITIONALTYPE = StepSettingGroup;
    item.ADDITIONALINFO = QStringLiteral("sg=%1").arg(req.targetGroup);
    item.AFFIRMTIME = 15;
    synth.items.append(item);

    m_activeTicket = synth;
    m_stepByStep = false;
    m_useSbo = req.useSbo;
    m_origin = req.origin.isEmpty() ? QStringLiteral("顺控定值区") : req.origin;
    m_commandSource = req.commandSource != rtdb::CommandSourceUnknown
                          ? req.commandSource
                          : static_cast<qint64>(rtdb::CommandSourceTicket);
    m_sourceChannel = req.sourceChannel;
    m_peerEndpoint = req.peerEndpoint;
    m_ticketStartMonoMs = nowMonoMs;
    m_stepPhaseStartMonoMs = nowMonoMs;
    m_pendingRequestId = 0;
    m_hasActiveSelection = false;
    m_waitingFailureRetry = false;
    m_standaloneOldSg = req.oldGroup;
    m_standaloneTargetKind = req.targetKind;

    m_snapshot = ExecutionSnapshot();
    m_snapshot.state = RunState::Running;
    m_snapshot.isStandaloneSg = true;
    m_snapshot.ticketId = synth.SEQCTRLTICKETID;
    m_snapshot.ticketName = synth.SEQCTRLTICKETNAME;
    m_snapshot.currentStepIndex = 0;
    m_snapshot.startedAtUtcMs = nowUtcMs;
    m_snapshot.operatorName = req.operatorName;
    m_snapshot.supervisorName = req.supervisorName;
    m_snapshot.message = QStringLiteral("正在切换定值区至 %1 区").arg(req.targetGroup);

    StepProgress sp;
    sp.itemId = 1;
    sp.itemNo = 1;
    sp.desc = item.SEQCTRLTICKETITEMDESC;
    sp.actionType = StepSettingGroup;
    sp.status = StepStatus::Pending;
    m_snapshot.steps.append(sp);

    recordAudit(5, kActTacticSg, QStringLiteral("发起保护定值区切换"),
                QStringLiteral("目标=%1 区").arg(req.targetGroup),
                req.oldGroup > 0 ? QStringLiteral("%1区").arg(req.oldGroup) : QString(),
                QStringLiteral("%1区").arg(req.targetGroup), nowUtcMs, cb);
    return true;
}

bool SeqEngine::dispatchStepCommand(const SeqTicketItem &item, const ControlMeta *meta,
                                    qint64 targetKind, qint64 controlStep,
                                    const wf::CheckResult &wfRes, qint64 nowMonoMs,
                                    const SeqCallbacks &cb, QString *error) {
    if (!cb.dispatchCommand) {
        if (error != nullptr) {
            *error = QStringLiteral("未绑定控制命令出口");
        }
        return false;
    }

    SeqCommandRequest cmd;
    cmd.targetKind = targetKind;
    cmd.signalId = item.DEVICEID;
    cmd.controlStep = controlStep;
    cmd.wfResult = wfRes.wfResult;
    cmd.wfRuleId = wfRes.RULEID;
    cmd.ticketId = m_activeTicket.SEQCTRLTICKETID;
    cmd.ticketItem = item.SEQCTRLTICKETITEMNO;
    cmd.operatorName = m_snapshot.operatorName;
    cmd.supervisorName = m_snapshot.supervisorName;
    cmd.sourceName = m_origin;
    cmd.commandSource = m_commandSource;
    cmd.sourceChannel = m_sourceChannel;
    cmd.peerEndpoint = m_peerEndpoint;

    if (item.ADDITIONALTYPE == StepControl) {
        cmd.controlType = (meta != nullptr) ? meta->controlType : -1;
        cmd.operType = item.OPERTYPE;
        cmd.settingValue = 0.0;
    } else if (item.ADDITIONALTYPE == StepSettingGroup) {
        cmd.controlType = (meta != nullptr && meta->targetKind == rtdb::SetpointTargetControl &&
                           scada::control_type::isSetpoint(meta->controlType))
                              ? meta->controlType
                              : static_cast<qint64>(scada::control_type::SetpointScaled);
        cmd.operType = scada::oper_type::Close;
        cmd.settingValue = static_cast<double>(parseSettingGroupNumber(item));
    } else if (item.ADDITIONALTYPE == StepSetpoint) {
        cmd.controlType = (meta != nullptr && meta->targetKind == rtdb::SetpointTargetControl &&
                           scada::control_type::isSetpoint(meta->controlType))
                              ? meta->controlType
                              : static_cast<qint64>(scada::control_type::SetpointFloat);
        cmd.operType = scada::oper_type::Close;
        double val = 0.0;
        parseSetpointNumeric(item, &val);
        cmd.settingValue = val;
    }

    const qint64 reqId = cb.dispatchCommand(cmd, error);
    if (reqId <= 0) {
        return false;
    }
    m_pendingRequestId = reqId;
    m_lastDispatchedCmd = cmd;
    if (controlStep == scada::control_phase::Selected) {
        m_hasActiveSelection = true;
    }
    m_stepPhaseStartMonoMs = nowMonoMs;
    return true;
}

void SeqEngine::sendCancelIfSelected(const SeqCallbacks &cb) {
    if (!m_hasActiveSelection || !cb.dispatchCommand) {
        m_hasActiveSelection = false;
        return;
    }
    SeqCommandRequest cancelCmd = m_lastDispatchedCmd;
    cancelCmd.controlStep = scada::control_phase::Cancel;
    QString ignoredErr;
    cb.dispatchCommand(cancelCmd, &ignoredErr);
    m_hasActiveSelection = false;
    m_pendingRequestId = 0;
}

void SeqEngine::beginCurrentStep(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                                 const wf::StateView &liveView, wf::Checker *wfChecker,
                                 const SeqCallbacks &cb) {
    const int idx = m_snapshot.currentStepIndex;
    if (idx < 0 || idx >= m_activeTicket.items.size()) {
        finishExecution(RunState::Completed, QStringLiteral("顺控全部步骤执行完成"), nowUtcMs, cb);
        return;
    }
    const SeqTicketItem &item = m_activeTicket.items.at(idx);
    StepProgress &prog = m_snapshot.steps[idx];
    m_waitingFailureRetry = false;

    // 1. 前置执行条件判据（EXECUTECONDITIONID）。
    if (item.EXECUTECONDITIONID > 0) {
        const ConditionOutcome pre = evalScriptId(item.EXECUTECONDITIONID, livePoints);
        if (pre.verdict != ConditionVerdict::Satisfied) {
            handleStepFailure(
                QStringLiteral("前置条件不满足：%1")
                    .arg(pre.detail.isEmpty() ? QStringLiteral("条件为假") : pre.detail),
                item.ADDITIONALTYPE == StepCheck, nowUtcMs, nowMonoMs, livePoints, cb);
            return;
        }
    }

    // 2. 纯延时项。
    if (item.ADDITIONALTYPE == StepDelay) {
        prog.status = StepStatus::WaitingDelay;
        prog.message = QStringLiteral("等待延时 %1 秒").arg(std::max<qint64>(0, item.DELAYTIME));
        m_stepPhaseStartMonoMs = nowMonoMs;
        if (item.DELAYTIME <= 0) {
            completeCurrentStep(QStringLiteral("延时完成"), nowUtcMs, nowMonoMs, livePoints, cb);
        }
        return;
    }

    // 3. 人工确认项。
    if (item.ADDITIONALTYPE == StepManualConfirm) {
        prog.status = StepStatus::WaitingManual;
        prog.message = QStringLiteral("等待运行人员确认：%1").arg(item.SEQCTRLTICKETITEMDESC);
        m_snapshot.state = RunState::WaitManualConfirm;
        m_snapshot.message = prog.message;
        return;
    }

    // 4. 纯检查项（双确认公式在 AFFIRMTIME 内轮询）。
    if (item.ADDITIONALTYPE == StepCheck) {
        prog.status = StepStatus::Confirming;
        prog.message = QStringLiteral("检查确认条件中");
        m_stepPhaseStartMonoMs = nowMonoMs;
        QString detail;
        if (checkConfirmationReached(item, nullptr, livePoints, &detail)) {
            if (item.DELAYTIME > 0) {
                prog.status = StepStatus::WaitingDelay;
                prog.message = QStringLiteral("检查满足，步后延时 %1 秒").arg(item.DELAYTIME);
                m_stepPhaseStartMonoMs = nowMonoMs;
            } else {
                completeCurrentStep(QStringLiteral("检查条件满足"), nowUtcMs, nowMonoMs, livePoints,
                                    cb);
            }
        }
        return;
    }

    // 5. 遥控 / 遥设 / IEC 61850 定值区切换项：先过五防与挂牌硬闭锁校验！
    qint64 targetKind = rtdb::SetpointTargetControl;
    const ControlMeta *meta = resolveControlMeta(item, &targetKind);
    if (meta == nullptr) {
        handleStepFailure(QStringLiteral("找不到控制目标点 ID=%1").arg(item.DEVICEID), false,
                          nowUtcMs, nowMonoMs, livePoints, cb);
        return;
    }
    if (item.ADDITIONALTYPE == StepSettingGroup) {
        const quint32 sg = parseSettingGroupNumber(item);
        if (sg == 0u || sg > 255u) {
            handleStepFailure(QStringLiteral("非法定值区号（需 1~255）"), false, nowUtcMs,
                              nowMonoMs, livePoints, cb);
            return;
        }
    }

    const wf::CheckResult wfRes =
        runWfCheck(item, meta, m_activeTicket.BAYID, m_activeTicket.SITEID, liveView, wfChecker,
                   false, m_snapshot.operatorName, m_snapshot.supervisorName);
    m_currentWfResult = wfRes;
    if (!wfRes.allowed) {
        handleStepFailure(QStringLiteral("五防/挂牌校验拒绝：%1").arg(wfRes.message), false,
                          nowUtcMs, nowMonoMs, livePoints, cb);
        return;
    }

    const qint64 firstStep = m_useSbo ? static_cast<qint64>(scada::control_phase::Selected)
                                      : static_cast<qint64>(scada::control_phase::Idle);
    QString err;
    if (!dispatchStepCommand(item, meta, targetKind, firstStep, wfRes, nowMonoMs, cb, &err)) {
        handleStepFailure(QStringLiteral("下发控制命令失败：%1").arg(err), false, nowUtcMs,
                          nowMonoMs, livePoints, cb);
        return;
    }
    prog.status = m_useSbo ? StepStatus::Selecting : StepStatus::Executing;
    prog.message =
        m_useSbo ? QStringLiteral("已下发选择，等待回执") : QStringLiteral("已下发直控执行");
    m_snapshot.message =
        QStringLiteral("第 %1 步：%2").arg(item.SEQCTRLTICKETITEMNO).arg(prog.message);
}

bool SeqEngine::checkConfirmationReached(const SeqTicketItem &item, const ControlMeta *meta,
                                         calc::PointSource *livePoints, QString *detailOut) const {
    if (item.CONFIRMCONDITIONID > 0) {
        const ConditionOutcome co = evalScriptId(item.CONFIRMCONDITIONID, livePoints);
        if (detailOut != nullptr) {
            *detailOut = co.detail;
        }
        return co.verdict == ConditionVerdict::Satisfied;
    }
    if (item.ADDITIONALTYPE == StepControl && meta != nullptr && meta->linkedYxId > 0) {
        double expectPos = 0.0;
        if (!wf::targetPositionOf(item.OPERTYPE, &expectPos)) {
            return true;
        }
        calc::PointValue pv;
        if (livePoints != nullptr &&
            livePoints->readPoint(calc::PointType::Digital, meta->linkedYxId, &pv) && pv.usable) {
            return std::fabs(pv.value - expectPos) < 0.5;
        }
        if (detailOut != nullptr) {
            *detailOut = QStringLiteral("等待位置遥信 YX=%1 变位至 %2")
                             .arg(meta->linkedYxId)
                             .arg(static_cast<int>(expectPos));
        }
        return false;
    }
    return true;
}

void SeqEngine::tick(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                     const wf::StateView &liveView, wf::Checker *wfChecker,
                     const SeqCallbacks &cb) {
    if (!busy()) {
        return;
    }

    // 1. 异常中止公式每拍优先守护（即使处于暂停/人工确认态也不放过故障信号；遇 Unknown/Error 亦故障安全紧急中止）。
    if (m_activeTicket.ERROREXPID > 0) {
        const ConditionOutcome errCo = evalScriptId(m_activeTicket.ERROREXPID, livePoints);
        if (errCo.verdict != ConditionVerdict::NotSatisfied) {
            const QString reason =
                (errCo.verdict == ConditionVerdict::Satisfied)
                    ? QStringLiteral("异常条件公式(SCRIPTID=%1)触发紧急中止")
                          .arg(m_activeTicket.ERROREXPID)
                    : QStringLiteral(
                          "异常条件公式(SCRIPTID=%1)状态不明或求值出错(%2)，故障安全紧急中止")
                          .arg(m_activeTicket.ERROREXPID)
                          .arg(errCo.detail);
            abort(reason, nowUtcMs, cb);
            return;
        }
    }

    // 2. 整票总超时守护（安全失败，并撤销任何已下发的悬空选择）。
    const qint64 maxMs =
        (m_activeTicket.OVERTIME > 0 ? m_activeTicket.OVERTIME : kDefaultTicketOvertimeSec) *
        1000LL;
    if (m_ticketStartMonoMs > 0 && (nowMonoMs - m_ticketStartMonoMs) > maxMs) {
        sendCancelIfSelected(cb);
        const int idx = m_snapshot.currentStepIndex;
        if (idx >= 0 && idx < m_snapshot.steps.size()) {
            StepProgress &curProg = m_snapshot.steps[idx];
            if (curProg.status != StepStatus::Succeeded) {
                curProg.status = StepStatus::Failed;
                curProg.message = QStringLiteral("整票超时");
            }
        }
        finishExecution(RunState::Failed,
                        QStringLiteral("顺控执行超过整票时限(%1 秒)").arg(maxMs / 1000LL), nowUtcMs,
                        cb);
        return;
    }

    if (m_snapshot.state != RunState::Running) {
        return;
    }

    const int idx = m_snapshot.currentStepIndex;
    if (idx < 0 || idx >= m_activeTicket.items.size()) {
        finishExecution(RunState::Completed, QStringLiteral("顺控完成"), nowUtcMs, cb);
        return;
    }

    const SeqTicketItem &item = m_activeTicket.items.at(idx);
    StepProgress &prog = m_snapshot.steps[idx];

    if (prog.status == StepStatus::Pending) {
        beginCurrentStep(nowUtcMs, nowMonoMs, livePoints, liveView, wfChecker, cb);
        return;
    }

    if (prog.status == StepStatus::Selecting || prog.status == StepStatus::Executing) {
        if ((nowMonoMs - m_stepPhaseStartMonoMs) > m_controlTimeoutMs) {
            sendCancelIfSelected(cb);
            m_pendingRequestId = 0;
            handleStepFailure(QStringLiteral("等待 SCADA 遥控/遥设回执超时"), false, nowUtcMs,
                              nowMonoMs, livePoints, cb);
        }
        return;
    }

    if (prog.status == StepStatus::Confirming) {
        qint64 tk = rtdb::SetpointTargetControl;
        const ControlMeta *meta = resolveControlMeta(item, &tk);
        QString detail;
        if (checkConfirmationReached(item, meta, livePoints, &detail)) {
            if (item.DELAYTIME > 0) {
                prog.status = StepStatus::WaitingDelay;
                prog.message = QStringLiteral("确认满足，步后延时 %1 秒").arg(item.DELAYTIME);
                m_stepPhaseStartMonoMs = nowMonoMs;
            } else {
                completeCurrentStep(QStringLiteral("双确认通过"), nowUtcMs, nowMonoMs, livePoints,
                                    cb);
            }
            return;
        }
        const qint64 affirmMs =
            (item.AFFIRMTIME > 0 ? item.AFFIRMTIME : kDefaultAffirmSec) * 1000LL;
        if ((nowMonoMs - m_stepPhaseStartMonoMs) > affirmMs) {
            handleStepFailure(
                QStringLiteral("双确认判据超时(%1 秒)：%2")
                    .arg(affirmMs / 1000LL)
                    .arg(detail.isEmpty() ? QStringLiteral("未满足确认条件") : detail),
                item.ADDITIONALTYPE == StepCheck, nowUtcMs, nowMonoMs, livePoints, cb);
        }
        return;
    }

    if (prog.status == StepStatus::WaitingDelay) {
        const qint64 delayMs = std::max<qint64>(0, item.DELAYTIME) * 1000LL;
        if ((nowMonoMs - m_stepPhaseStartMonoMs) >= delayMs) {
            completeCurrentStep(QStringLiteral("延时完成"), nowUtcMs, nowMonoMs, livePoints, cb);
        }
    }
}

void SeqEngine::onControlResult(qint64 requestId, bool success, const QString &detail,
                                qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                                const SeqCallbacks &cb) {
    if (!busy() || requestId <= 0 || requestId != m_pendingRequestId) {
        return;
    }
    const int idx = m_snapshot.currentStepIndex;
    if (idx < 0 || idx >= m_activeTicket.items.size()) {
        return;
    }
    const SeqTicketItem &item = m_activeTicket.items.at(idx);
    StepProgress &prog = m_snapshot.steps[idx];
    m_pendingRequestId = 0;

    if (prog.status == StepStatus::Selecting) {
        if (!success) {
            m_hasActiveSelection = false;
            handleStepFailure(QStringLiteral("选择失败：%1").arg(detail), false, nowUtcMs, nowMonoMs,
                              livePoints, cb);
            return;
        }
        m_hasActiveSelection = true;
        // SEQ-01：暂停态下收到选择成功回执不得继续下发执行，应立即撤销选择并退回待执行态。
        if (m_snapshot.state == RunState::Paused) {
            sendCancelIfSelected(cb);
            prog.status = StepStatus::Pending;
            prog.message = QStringLiteral("暂停期间已撤销选择，待恢复后重做本步");
            m_snapshot.message =
                QStringLiteral("第 %1 步：%2").arg(item.SEQCTRLTICKETITEMNO).arg(prog.message);
            return;
        }
        qint64 tk = rtdb::SetpointTargetControl;
        const ControlMeta *meta = resolveControlMeta(item, &tk);
        QString err;
        if (!dispatchStepCommand(item, meta, tk, scada::control_phase::Executing, m_currentWfResult,
                                 nowMonoMs, cb, &err)) {
            sendCancelIfSelected(cb);
            handleStepFailure(QStringLiteral("下发执行命令失败：%1").arg(err), false, nowUtcMs,
                              nowMonoMs, livePoints, cb);
            return;
        }
        prog.status = StepStatus::Executing;
        prog.message = QStringLiteral("选择成功，已下发执行");
        m_snapshot.message =
            QStringLiteral("第 %1 步：%2").arg(item.SEQCTRLTICKETITEMNO).arg(prog.message);
        return;
    }

    if (prog.status == StepStatus::Executing) {
        m_hasActiveSelection = false;
        if (!success) {
            handleStepFailure(QStringLiteral("执行失败：%1").arg(detail), false, nowUtcMs, nowMonoMs,
                              livePoints, cb);
            return;
        }

        qint64 tk = rtdb::SetpointTargetControl;
        const ControlMeta *meta = resolveControlMeta(item, &tk);

        const bool needConfirm =
            (item.CONFIRMCONDITIONID > 0) ||
            (item.ADDITIONALTYPE == StepControl && meta != nullptr && meta->linkedYxId > 0);
        if (needConfirm) {
            prog.status = StepStatus::Confirming;
            prog.message = QStringLiteral("执行回执成功，等待双确认判据");
            m_stepPhaseStartMonoMs = nowMonoMs;
            return;
        }
        if (item.DELAYTIME > 0) {
            prog.status = StepStatus::WaitingDelay;
            prog.message = QStringLiteral("执行回执成功，等待延时 %1 秒").arg(item.DELAYTIME);
            m_stepPhaseStartMonoMs = nowMonoMs;
            return;
        }
        completeCurrentStep(detail.isEmpty() ? QStringLiteral("执行成功") : detail, nowUtcMs,
                            nowMonoMs, livePoints, cb);
    }
}

void SeqEngine::completeCurrentStep(const QString &stepMessage, qint64 nowUtcMs, qint64 nowMonoMs,
                                    calc::PointSource *livePoints, const SeqCallbacks &cb) {
    const int idx = m_snapshot.currentStepIndex;
    if (idx < 0 || idx >= m_activeTicket.items.size() || idx >= m_snapshot.steps.size()) {
        advanceAfterStep(nowUtcMs, nowMonoMs, livePoints, cb);
        return;
    }
    const SeqTicketItem &item = m_activeTicket.items.at(idx);
    StepProgress &prog = m_snapshot.steps[idx];
    prog.status = StepStatus::Succeeded;
    prog.message = stepMessage;

    // SEQ-07：IEC 61850 定值区切换须在附加双确认条件与步后延时全部通过后才记录 HTRLYSETTINGLOG，
    // 并统一补齐所有完成路径（含双确认/延时/人工确认）的单步 HTVQCLOG 审计记录。
    if (item.ADDITIONALTYPE == StepSettingGroup && cb.emitRelaySettingLog) {
        qint64 tk = rtdb::SetpointTargetArpSet;
        const ControlMeta *meta = resolveControlMeta(item, &tk);
        const quint32 newSg = parseSettingGroupNumber(item);
        RelaySettingLogEntry log;
        log.defGroup = static_cast<qint64>(newSg);
        log.settingDefValue = QString::number(newSg);
        const qint64 oldSg = m_standaloneOldSg > 0 ? static_cast<qint64>(m_standaloneOldSg)
                                                   : item.STATUSBEFOREOPER;
        log.oldDefValue = oldSg > 0 ? QString::number(oldSg) : QString();
        log.operatorName = m_snapshot.operatorName;
        log.supervisorName = m_snapshot.supervisorName;
        log.utcMs = nowUtcMs;
        if (meta != nullptr) {
            log.siteName = meta->siteName;
            log.bayId = meta->bayId;
            log.bayName = meta->bayName;
            log.unitId = meta->unitId;
            log.unitName = meta->unitName;
            log.modelId = meta->modelId;
            log.modelName = meta->modelName;
            log.defDetailName = meta->mmsVarName;
            if (m_catalog.sgcbsByUnit.contains(meta->unitId)) {
                const SgcbMeta &sgMeta = m_catalog.sgcbsByUnit.value(meta->unitId);
                if (log.defDetailName.isEmpty()) {
                    log.defDetailName = sgMeta.ldName + QLatin1Char('/') + sgMeta.sgcbName;
                }
                if (log.unitName.isEmpty()) {
                    log.unitName = sgMeta.unitName;
                }
                if (log.modelName.isEmpty()) {
                    log.modelName = sgMeta.modelName;
                }
                if (log.bayName.isEmpty()) {
                    log.bayName = sgMeta.bayName;
                }
                if (log.siteName.isEmpty()) {
                    log.siteName = sgMeta.siteName;
                }
            }
        }
        cb.emitRelaySettingLog(log);
    }

    recordAudit(3, item.ADDITIONALTYPE == StepSettingGroup ? kActTacticSg : kActTacticSeq,
                prog.message, item.SEQCTRLTICKETITEMDESC, QString(), prog.message, nowUtcMs, cb);
    advanceAfterStep(nowUtcMs, nowMonoMs, livePoints, cb);
}

void SeqEngine::advanceAfterStep(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                                 const SeqCallbacks &cb) {
    const int nextIdx = m_snapshot.currentStepIndex + 1;
    if (nextIdx >= m_activeTicket.items.size()) {
        // 全部步骤完成后复核目标设备态公式（如配置）；缺状态记录、缺有效公式或缺测点源均按未达成故障安全失败。
        if (m_activeTicket.TARGETDEVSTATEID > 0) {
            const QHash<qint64, DevStatus>::const_iterator dstIt =
                m_catalog.statuses.constFind(m_activeTicket.TARGETDEVSTATEID);
            if (dstIt == m_catalog.statuses.constEnd()) {
                finishExecution(RunState::Failed,
                                QStringLiteral("步骤已全部执行，但配置的目标设备态(ID=%1)不存在")
                                    .arg(m_activeTicket.TARGETDEVSTATEID),
                                nowUtcMs, cb);
                return;
            }
            if (dstIt.value().DEVSTATUSFORMULAID <= 0 ||
                m_catalog.scripts.value(dstIt.value().DEVSTATUSFORMULAID).trimmed().isEmpty()) {
                finishExecution(
                    RunState::Failed,
                    QStringLiteral("步骤已全部执行，但目标设备态「%1」(ID=%2)未配置有效判据公式")
                        .arg(dstIt.value().DEVSTATUSNAME)
                        .arg(m_activeTicket.TARGETDEVSTATEID),
                    nowUtcMs, cb);
                return;
            }
            const ConditionOutcome dstCo =
                evalScriptId(dstIt.value().DEVSTATUSFORMULAID, livePoints);
            if (dstCo.verdict != ConditionVerdict::Satisfied) {
                finishExecution(RunState::Failed,
                                QStringLiteral("步骤已全部执行，但终态「%1」未达成")
                                    .arg(dstIt.value().DEVSTATUSNAME),
                                nowUtcMs, cb);
                return;
            }
        }
        finishExecution(RunState::Completed,
                        QStringLiteral("顺控票「%1」全部 %2 步执行完成")
                            .arg(m_activeTicket.SEQCTRLTICKETNAME)
                            .arg(m_activeTicket.items.size()),
                        nowUtcMs, cb);
        return;
    }

    m_snapshot.currentStepIndex = nextIdx;
    m_stepPhaseStartMonoMs = nowMonoMs;
    if (m_snapshot.state == RunState::Paused) {
        // SEQ-01：保持 Paused 态不被覆写回 Running，直到人工显式 resume()。
        m_snapshot.message = QStringLiteral("顺控已暂停，恢复后将执行第 %1 步")
                                 .arg(m_activeTicket.items.at(nextIdx).SEQCTRLTICKETITEMNO);
    } else if (m_stepByStep) {
        m_snapshot.state = RunState::WaitProceed;
        m_snapshot.message = QStringLiteral("等待逐项推进至第 %1 步")
                                 .arg(m_activeTicket.items.at(nextIdx).SEQCTRLTICKETITEMNO);
    } else {
        m_snapshot.state = RunState::Running;
    }
}

void SeqEngine::handleStepFailure(const QString &reason, bool allowSkipPolicy, qint64 nowUtcMs,
                                  qint64 nowMonoMs, calc::PointSource *livePoints,
                                  const SeqCallbacks &cb) {
    const int idx = m_snapshot.currentStepIndex;
    if (idx < 0 || idx >= m_activeTicket.items.size()) {
        finishExecution(RunState::Failed, reason, nowUtcMs, cb);
        return;
    }
    const SeqTicketItem &item = m_activeTicket.items.at(idx);
    StepProgress &prog = m_snapshot.steps[idx];

    const qint64 policy =
        item.DEALERRORTYPE != 0 ? item.DEALERRORTYPE : m_activeTicket.DEALERRORTYPE;
    if (allowSkipPolicy && policy == ErrorSkipIfSafe) {
        prog.status = StepStatus::Skipped;
        prog.message = QStringLiteral("已按策略跳过：%1").arg(reason);
        recordAudit(7, kActTacticSeq, prog.message, item.SEQCTRLTICKETITEMDESC, QString(), reason,
                    nowUtcMs, cb);
        advanceAfterStep(nowUtcMs, nowMonoMs, livePoints, cb);
        return;
    }
    if (policy == ErrorPauseForHuman) {
        // SEQ-02：异常暂停必须标记 m_waitingFailureRetry，人工 confirm() 仅允许重试本步，
        // 严禁把失败步标为 Succeeded 并跳步越过安全闭锁/五防校验。
        m_waitingFailureRetry = true;
        prog.status = StepStatus::WaitingManual;
        prog.message = QStringLiteral("异常暂停待人工处理（可重试本步或中止）：%1").arg(reason);
        m_snapshot.state = RunState::WaitManualConfirm;
        m_snapshot.message = prog.message;
        recordAudit(7, kActTacticSeq, QStringLiteral("顺控异常暂停"), item.SEQCTRLTICKETITEMDESC,
                    QString(), reason, nowUtcMs, cb);
        return;
    }

    prog.status = StepStatus::Failed;
    prog.message = reason;
    finishExecution(RunState::Failed,
                    QStringLiteral("第 %1 步失败：%2").arg(item.SEQCTRLTICKETITEMNO).arg(reason),
                    nowUtcMs, cb);
}

void SeqEngine::finishExecution(RunState finalState, const QString &message, qint64 nowUtcMs,
                                const SeqCallbacks &cb) {
    m_pendingRequestId = 0;
    m_hasActiveSelection = false;
    m_waitingFailureRetry = false;
    m_snapshot.state = finalState;
    m_snapshot.finishedAtUtcMs = nowUtcMs;
    m_snapshot.message = message;

    const qint64 recType =
        (finalState == RunState::Completed) ? 5 : ((finalState == RunState::Aborted) ? 4 : 7);
    const qint64 tactic = m_snapshot.isStandaloneSg ? kActTacticSg : kActTacticSeq;
    recordAudit(recType, tactic,
                finalState == RunState::Completed
                    ? QStringLiteral("顺控执行完成")
                    : (finalState == RunState::Aborted ? QStringLiteral("顺控中止")
                                                       : QStringLiteral("顺控执行失败")),
                m_activeTicket.SEQCTRLTICKETNAME, QString(), message, nowUtcMs, cb);
}

void SeqEngine::recordAudit(qint64 recType, qint64 tactic, const QString &result,
                            const QString &actSet, const QString &before, const QString &after,
                            qint64 utcMs, const SeqCallbacks &cb) const {
    if (!cb.emitAuditLog) {
        return;
    }
    SeqAuditLogEntry e;
    e.siteId = m_activeTicket.SITEID;
    e.siteName = m_catalog.siteNames.value(m_activeTicket.SITEID);
    e.deviceId = m_activeTicket.SEQCTRLTICKETID;
    e.deviceName = m_activeTicket.SEQCTRLTICKETNAME;
    e.tfUnitName = m_catalog.bayNames.value(m_activeTicket.BAYID);
    e.recType = recType;
    e.actTactic = tactic;
    e.actResult = result;
    e.actSet = actSet;
    e.actInfoBefore = before;
    e.actInfoAfter = after;
    e.origStation = m_origin;
    e.operatorName = m_snapshot.operatorName;
    e.supervisorName = m_snapshot.supervisorName;
    e.utcMs = utcMs;
    cb.emitAuditLog(e);
}

bool SeqEngine::proceed(qint64 nowMonoMs, QString *error) {
    if (m_snapshot.state != RunState::WaitProceed) {
        if (error != nullptr) {
            *error = QStringLiteral("当前未处于逐项等待推进态");
        }
        return false;
    }
    m_snapshot.state = RunState::Running;
    m_stepPhaseStartMonoMs = nowMonoMs;
    return true;
}

bool SeqEngine::confirm(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                        const SeqCallbacks &cb, QString *error) {
    if (m_snapshot.state != RunState::WaitManualConfirm) {
        if (error != nullptr) {
            *error = QStringLiteral("当前未处于等待人工确认态");
        }
        return false;
    }
    const int idx = m_snapshot.currentStepIndex;
    if (m_waitingFailureRetry) {
        // SEQ-02：因异常/五防拒绝/控制失败暂停时，严禁把失败步标为 Succeeded 并跳步续跑，仅允许重试本步（或调用 abort 中止）。
        m_waitingFailureRetry = false;
        if (idx >= 0 && idx < m_snapshot.steps.size()) {
            m_snapshot.steps[idx].status = StepStatus::Pending;
            m_snapshot.steps[idx].message = QStringLiteral("人工确认重试本步");
            recordAudit(5, kActTacticSeq, QStringLiteral("人工确认重试失败步骤"),
                        m_snapshot.steps.at(idx).desc, QString(), QStringLiteral("重试本步"),
                        nowUtcMs, cb);
        }
        m_snapshot.state = RunState::Running;
        m_stepPhaseStartMonoMs = nowMonoMs;
        m_snapshot.message = QStringLiteral("人工已确认，将重新校验并重试当前步骤");
        return true;
    }
    m_snapshot.state = RunState::Running;
    if (idx >= 0 && idx < m_activeTicket.items.size() &&
        m_activeTicket.items.at(idx).DELAYTIME > 0) {
        StepProgress &prog = m_snapshot.steps[idx];
        prog.status = StepStatus::WaitingDelay;
        prog.message = QStringLiteral("人工已确认，步后延时 %1 秒")
                           .arg(m_activeTicket.items.at(idx).DELAYTIME);
        m_stepPhaseStartMonoMs = nowMonoMs;
        return true;
    }
    completeCurrentStep(QStringLiteral("人工已确认"), nowUtcMs, nowMonoMs, livePoints, cb);
    return true;
}

bool SeqEngine::pause(QString *error) {
    if (m_snapshot.state != RunState::Running) {
        if (error != nullptr) {
            *error = QStringLiteral("当前未处于运行中，无法暂停");
        }
        return false;
    }
    m_snapshot.state = RunState::Paused;
    m_snapshot.message = QStringLiteral("运行人员已暂停顺控");
    return true;
}

bool SeqEngine::resume(qint64 nowMonoMs, QString *error) {
    if (m_snapshot.state != RunState::Paused) {
        if (error != nullptr) {
            *error = QStringLiteral("当前未处于暂停态");
        }
        return false;
    }
    m_snapshot.state = RunState::Running;
    m_stepPhaseStartMonoMs = nowMonoMs;
    m_snapshot.message = QStringLiteral("顺控恢复执行");
    return true;
}

void SeqEngine::abort(const QString &reason, qint64 nowUtcMs, const SeqCallbacks &cb) {
    if (!busy()) {
        return;
    }
    sendCancelIfSelected(cb);
    const int idx = m_snapshot.currentStepIndex;
    if (idx >= 0 && idx < m_snapshot.steps.size()) {
        StepProgress &prog = m_snapshot.steps[idx];
        if (prog.status != StepStatus::Succeeded && prog.status != StepStatus::Failed) {
            prog.status = StepStatus::Aborted;
            prog.message = reason;
        }
    }
    finishExecution(RunState::Aborted, reason, nowUtcMs, cb);
}

}  // namespace seqctrl
}  // namespace arp
