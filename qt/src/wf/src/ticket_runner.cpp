#include "arp/wf/ticket_runner.h"

#include "sql_support.h"

#include "arp/wf/checker.h"
#include "arp/wf/control_sink.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include <QPointer>

#include <cmath>

namespace arp {
namespace wf {

namespace {

const int kDefaultPositionPollMs = 200;

void setError(QString *error, const QString &message) {
    if (error != nullptr) {
        *error = message;
    }
}

qint64 equipIdOfSignItem(const WfConfig &config, const arp::WFTICKETITEM &item) {
    if (item.YXID > 0) {
        return config.equipOfDigital(item.YXID);
    }
    if (item.YXID < 0) {
        return -item.YXID;
    }
    return 0;
}

}  // namespace

TicketRunner::TicketRunner(const WfConfig *config, TicketStore *store, Checker *checker,
                           QObject *parent)
    : QObject(parent),
      m_config(config),
      m_store(store),
      m_checker(checker),
      m_live(nullptr),
      m_sink(nullptr),
      m_signStore(nullptr),
      m_controlTimeoutMs(kControlResultTimeoutMs),
      m_positionTimeoutMs(kPositionTimeoutMs),
      m_positionPollMs(kDefaultPositionPollMs),
      m_phase(Phase::Idle),
      m_token(0),
      m_rehearsalInitialState(TicketState::Draft),
      m_index(-1),
      m_nextSimSignId(-1) {
    m_controlTimer.setSingleShot(true);
    connect(&m_controlTimer, &QTimer::timeout, this, &TicketRunner::onControlTimeout);
    connect(&m_positionTimer, &QTimer::timeout, this, &TicketRunner::onPositionPoll);
}

TicketRunner::~TicketRunner() {}

void TicketRunner::setLiveView(const StateView *view) { m_live = view; }

void TicketRunner::setControlSink(ControlSink *sink) { m_sink = sink; }

void TicketRunner::setSignStore(SignStore *store) { m_signStore = store; }

void TicketRunner::setPictureSignResolver(const PictureSignResolver &resolver) {
    m_pictureSignResolver = resolver;
}

void TicketRunner::setControlResultTimeoutMs(int ms) {
    m_controlTimeoutMs = ms > 0 ? ms : kControlResultTimeoutMs;
}

void TicketRunner::setPositionTimeoutMs(int ms) {
    m_positionTimeoutMs = ms > 0 ? ms : kPositionTimeoutMs;
}

void TicketRunner::setPositionPollMs(int ms) {
    m_positionPollMs = ms > 0 ? ms : kDefaultPositionPollMs;
}

bool TicketRunner::busy() const { return m_phase != Phase::Idle; }

qint64 TicketRunner::currentTicket() const { return busy() ? m_ticket.head.ID : 0; }

qint64 TicketRunner::currentItem() const {
    if (!busy() || m_index < 0 || m_index >= m_ticket.items.size()) {
        return 0;
    }
    return m_ticket.items.at(m_index).ITEMINDEX;
}

// ---- 预演 ----

bool TicketRunner::rehearse(qint64 ticketId, QString *error) {
    if (busy()) {
        setError(error, tr("正在预演或执行另一张票"));
        return false;
    }
    Ticket ticket;
    if (!m_store->load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.state() == TicketState::Executing || ticketFinished(ticket.state())) {
        setError(error, tr("该票已开始执行或已经结束，不能预演"));
        return false;
    }
    if (ticket.items.isEmpty()) {
        setError(error, tr("该票没有票项"));
        return false;
    }
    m_ticket = ticket;
    m_rehearsalInitialState = ticket.state();
    m_execution = arp::WFEXECUTETICKET();
    // 模拟断面：复制实时断面（WFINITIALSTATE 其他取值待确认，同样取实时断面）。
    m_view.reset(new SimulatedStateView(m_live, true));
    // 模拟在挂牌集合：取当前在线挂牌副本，预演中的挂/摘牌项只推演本副本，绝不改动实时配置或数据库。
    m_simSigns = m_config->tables().activeSigns;
    m_nextSimSignId = -1;
    m_phase = Phase::Rehearsing;
    ++m_token;
    scheduleRehearsal(0);
    return true;
}

void TicketRunner::scheduleRehearsal(int index) {
    m_index = index;
    const quint64 token = m_token;
    QTimer::singleShot(0, this, [this, token, index]() {
        if (token == m_token && m_phase == Phase::Rehearsing) {
            rehearseItem(index);
        }
    });
}

void TicketRunner::rehearseItem(int index) {
    if (index >= m_ticket.items.size()) {
        finishRehearsal(true, 0, tr("模拟预演通过"));
        return;
    }
    m_index = index;
    const arp::WFTICKETITEM &item = m_ticket.items.at(index);
    CheckResult skipped;
    skipped.allowed = true;
    skipped.wfResult = WfResultNotChecked;
    skipped.source = CheckSource::NotChecked;
    // 提示项以及不绑定任何设备的纯文字人工项（YXID == 0）跳过五防；无遥信一次设备（YXID == -EQUIPID）仍须过挂牌与规则五防。
    if (item.EXECUTETYPE == kExecuteTypePrompt ||
        (item.EXECUTETYPE == kExecuteTypeManual && item.YXID == 0)) {
        skipped.message = tr("该项不需要五防校验");
        emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, skipped);
        scheduleRehearsal(index + 1);
        return;
    }
    if (item.EXECUTETYPE == kExecuteTypeCheck) {
        bool known = false;
        const bool reached = positionReached(*m_view, item, &known);
        skipped.allowed = reached;
        skipped.message = reached ? tr("检查无误") : tr("设备不在要求的位置");
        emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, skipped);
        if (!reached) {
            finishRehearsal(false, item.ITEMINDEX,
                            tr("第 %1 项检查不符：设备不在要求的位置").arg(item.ITEMINDEX));
        } else {
            scheduleRehearsal(index + 1);
        }
        return;
    }
    if (item.EXECUTETYPE == kExecuteTypePlaceSign) {
        const qint64 equipId = equipIdOfSignItem(*m_config, item);
        const arp::CFGEQUIP *equip = m_config->findEquip(equipId);
        const arp::CFGSIGNMODEL *model = m_config->findSignModel(item.OPERTYPE);
        CheckResult res;
        res.source = CheckSource::SafetySign;
        if (equip == nullptr || model == nullptr) {
            res.allowed = false;
            res.wfResult = WfResultRejected;
            res.permit = Permit::Refused;
            res.message = equip == nullptr ? tr("挂牌项找不到目标设备")
                                           : tr("挂牌项找不到标志牌模板 %1").arg(item.OPERTYPE);
            res.cause = res.message;
            emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, res);
            finishRehearsal(false, item.ITEMINDEX,
                            tr("第 %1 项：%2").arg(item.ITEMINDEX).arg(res.message));
            return;
        }
        arp::HISSIGNDATA simSign;
        simSign.ID = m_nextSimSignId--;
        simSign.MODELID = model->SIGNID;
        simSign.EQUIPID = equipId;
        simSign.SIGNONLINE = 1;
        simSign.CREATEPERSON = tr("模拟预演");
        m_simSigns.append(simSign);
        res.allowed = true;
        res.wfResult = WfResultPassed;
        res.permit = Permit::Passed;
        res.message = tr("模拟挂牌：%1").arg(model->SIGNNAME.trimmed());
        emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, res);
        scheduleRehearsal(index + 1);
        return;
    }
    if (item.EXECUTETYPE == kExecuteTypeRemoveSign) {
        const qint64 equipId = equipIdOfSignItem(*m_config, item);
        const arp::CFGEQUIP *equip = m_config->findEquip(equipId);
        const qint64 modelId = item.OPERTYPE;
        CheckResult res;
        res.source = CheckSource::SafetySign;
        if (equip == nullptr || (modelId > 0 && m_config->findSignModel(modelId) == nullptr)) {
            res.allowed = false;
            res.wfResult = WfResultRejected;
            res.permit = Permit::Refused;
            res.message = equip == nullptr ? tr("摘牌项找不到目标设备")
                                           : tr("摘牌项找不到标志牌模板 %1").arg(modelId);
            res.cause = res.message;
            emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, res);
            finishRehearsal(false, item.ITEMINDEX,
                            tr("第 %1 项：%2").arg(item.ITEMINDEX).arg(res.message));
            return;
        }
        int removed = 0;
        QList<arp::HISSIGNDATA> kept;
        for (int i = 0; i < m_simSigns.size(); ++i) {
            const arp::HISSIGNDATA &s = m_simSigns.at(i);
            const bool active = s.SIGNONLINE != 0 && !s.OVERTIME.isValid();
            if (active && s.EQUIPID == equipId && (modelId <= 0 || s.MODELID == modelId)) {
                ++removed;
            } else {
                kept.append(s);
            }
        }
        if (removed == 0) {
            res.allowed = false;
            res.wfResult = WfResultRejected;
            res.permit = Permit::Refused;
            res.message = tr("设备上没有可摘除的对应在挂标志牌");
            res.cause = res.message;
            emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, res);
            finishRehearsal(false, item.ITEMINDEX,
                            tr("第 %1 项：%2").arg(item.ITEMINDEX).arg(res.message));
            return;
        }
        m_simSigns = kept;
        res.allowed = true;
        res.wfResult = WfResultPassed;
        res.permit = Permit::Passed;
        res.message = tr("模拟摘牌成功（摘除 %1 块）").arg(removed);
        emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, res);
        scheduleRehearsal(index + 1);
        return;
    }
    checkItem(index, true);
}

void TicketRunner::onRehearsalChecked(quint64 token, int index, const CheckResult &result) {
    if (token != m_token || m_phase != Phase::Rehearsing || index != m_index) {
        return;
    }
    const arp::WFTICKETITEM &item = m_ticket.items.at(index);
    emit rehearsalItemChecked(m_ticket.head.ID, item.ITEMINDEX, result);
    if (token != m_token) {
        return;  // 接收方在信号里中止了预演
    }
    if (!result.allowed) {
        finishRehearsal(false, item.ITEMINDEX,
                        tr("第 %1 项：%2").arg(item.ITEMINDEX).arg(result.message));
        return;
    }
    double target = 0.0;
    if (item.YXID > 0 && targetPositionOf(item.OPERTYPE, &target)) {
        m_view->setDigital(item.YXID, target);
    }
    scheduleRehearsal(index + 1);
}

void TicketRunner::finishRehearsal(bool passed, qint64 failedItem, const QString &message) {
    const qint64 ticketId = m_ticket.head.ID;
    const TicketState initialState = m_rehearsalInitialState;
    const QList<arp::WFTICKETITEM> rehearsedItems = m_ticket.items;
    m_phase = Phase::Finishing;
    ++m_token;
    QString text = message;
    QString error;
    TicketState nextState = TicketState::Draft;
    if (passed) {
        if (initialState == TicketState::Approved || initialState == TicketState::ReadyToExecute) {
            nextState = TicketState::ReadyToExecute;
        } else if (initialState == TicketState::PendingReview) {
            nextState = TicketState::PendingReview;
        } else {
            nextState = TicketState::Rehearsed;
        }
    } else if (initialState == TicketState::Approved ||
               initialState == TicketState::ReadyToExecute) {
        // 已审核批准的票因当前实时断面暂不满足而预演未通过时，保留已审核态，不抹除审批记录。
        nextState = TicketState::Approved;
    } else if (initialState == TicketState::PendingReview) {
        nextState = TicketState::PendingReview;
    }
    if (!m_store->finishRehearsalState(ticketId, initialState, rehearsedItems, nextState,
                                       &error)) {
        passed = false;
        text = tr("预演结果没能存进库里：%1").arg(error);
    }
    resetRun();
    emit rehearsalFinished(ticketId, passed, failedItem, text);
}

// ---- 执行 ----

bool TicketRunner::execute(qint64 ticketId, const arp::WFEXECUTETICKET &who, QString *error) {
    if (busy()) {
        setError(error, tr("正在预演或执行另一张票"));
        return false;
    }
    if (m_live == nullptr || m_sink == nullptr) {
        setError(error, tr("没有实时数据或遥控通道，不能执行"));
        return false;
    }
    Ticket ticket;
    if (!m_store->load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.head.TICKETTYPE != kTicketTypeOperation) {
        setError(error, tr("只有正式操作票才能执行，典型票或预存票请先复制生成操作票"));
        return false;
    }
    if (ticketFinished(ticket.state())) {
        setError(error, tr("该票已经执行结束"));
        return false;
    }
    if (ticket.items.isEmpty()) {
        setError(error, tr("该票没有票项"));
        return false;
    }
    arp::WFEXECUTETICKET execution;
    if (ticket.state() == TicketState::Executing) {
        // 上次执行中断：接着执行票的进度往下走；若交接班重新核对了当班人员或执行方式，同步更新执行记录以保证操作日志责任一致。
        bool found = false;
        if (!m_store->loadExecution(ticketId, &execution, &found, error)) {
            return false;
        }
        if (!found) {
            setError(error, tr("该票的执行记录丢失，不能接着执行"));
            return false;
        }
        const qint64 effectiveMode =
            !who.OPERATOR.trimmed().isEmpty() ? who.EXECUTEMODE : execution.EXECUTEMODE;
        if (effectiveMode == kExecuteModeKey) {
            setError(error,
                     tr("电脑钥匙执行模式的操作票须通过电脑钥匙传票与回传完成，不能走在线软遥控"));
            return false;
        }
        if (effectiveMode != kExecuteModeStep && effectiveMode != kExecuteModeContinuous) {
            setError(error, tr("操作票执行方式不支持"));
            return false;
        }
        if (!who.OPERATOR.trimmed().isEmpty()) {
            const QString op = who.OPERATOR.trimmed();
            const QString sup = who.SUPERVISOR.trimmed();
            const QString watch = who.WATCH.trimmed();
            const bool changed = (op != execution.OPERATOR) ||
                                 (!sup.isEmpty() && sup != execution.SUPERVISOR) ||
                                 (!watch.isEmpty() && watch != execution.WATCH) ||
                                 (who.EXECUTEMODE != execution.EXECUTEMODE) ||
                                 (who.CLIENTNODEID > 0 && who.CLIENTNODEID != execution.CLIENTNODEID);
            if (changed) {
                execution.OPERATOR = op;
                if (!sup.isEmpty()) {
                    execution.SUPERVISOR = sup;
                }
                if (!watch.isEmpty()) {
                    execution.WATCH = watch;
                }
                execution.EXECUTEMODE = who.EXECUTEMODE;
                if (who.CLIENTNODEID > 0) {
                    execution.CLIENTNODEID = who.CLIENTNODEID;
                }
                if (!m_store->updateExecutionContext(execution, error)) {
                    return false;
                }
            }
        }
    } else {
        if (who.EXECUTEMODE == kExecuteModeKey) {
            setError(error,
                     tr("电脑钥匙执行模式的操作票须通过电脑钥匙传票与回传完成，不能走在线软遥控"));
            return false;
        }
        if (who.EXECUTEMODE != kExecuteModeStep && who.EXECUTEMODE != kExecuteModeContinuous) {
            setError(error, tr("操作票执行方式不支持"));
            return false;
        }
        const TicketState st = ticket.state();
        if (m_config->reviewRequired()) {
            if (m_config->rehearsalRequired()) {
                if (st != TicketState::ReadyToExecute) {
                    setError(error, st == TicketState::Approved
                                        ? tr("该票已审核批准，但尚未通过模拟预演，不能执行")
                                        : tr("该票尚未通过审核批准与模拟预演，不能执行"));
                    return false;
                }
            } else if (st != TicketState::Approved && st != TicketState::ReadyToExecute) {
                setError(error, tr("该票尚未通过审核批准，不能执行"));
                return false;
            }
        } else if (m_config->rehearsalRequired() && st != TicketState::Rehearsed &&
                   st != TicketState::ReadyToExecute) {
            setError(error, tr("该票未通过模拟预演，不能执行"));
            return false;
        }
        execution = who;
        execution.ID = ticketId;
        execution.WFEXECUTETICKETNAME = ticket.head.NAME;
        execution.STARTTIME = sql::nowToSecond();
        execution.ENDTIME = QDateTime();
        execution.CURRENTEXEITEMNO = ticket.items.first().ITEMINDEX;
        execution.EXECUTERESULT = kExecuteResultRunning;
        QString display;
        if (!m_store->allocateAndBeginExecution(&execution, &display, error)) {
            return false;
        }
        ticket.head.OPERRESULT = kTicketResultExecuting;
    }
    m_ticket = ticket;
    m_execution = execution;
    // 执行断面：实时断面上叠加已确认的人工项（没有遥信上送的设备按操作结果记位置）。
    m_view.reset(new SimulatedStateView(m_live, false));
    int first = -1;
    for (int i = 0; i < m_ticket.items.size(); ++i) {
        const arp::WFTICKETITEM &item = m_ticket.items.at(i);
        double target = 0.0;
        if (item.OPERRESULT == kItemResultDone) {
            if (item.EXECUTETYPE == kExecuteTypeManual && item.YXID > 0 &&
                targetPositionOf(item.OPERTYPE, &target)) {
                m_view->setDigital(item.YXID, target);
            }
        } else if (first < 0) {
            first = i;
        }
    }
    ++m_token;
    if (first < 0) {
        m_index = m_ticket.items.size() - 1;
        m_phase = Phase::WaitProceed;
        const quint64 token = m_token;
        QTimer::singleShot(0, this, [this, token]() {
            if (token == m_token) {
                finishExecution(true, tr("操作票执行完成"));
            }
        });
        return true;
    }
    scheduleItem(first);
    return true;
}

void TicketRunner::scheduleItem(int index) {
    m_index = index;
    m_phase = Phase::WaitProceed;
    if (m_execution.EXECUTEMODE == kExecuteModeKey) {
        failItem(tr("电脑钥匙执行模式的操作票不能走在线软遥控"));
        return;
    }
    if (m_execution.EXECUTEMODE == kExecuteModeStep) {
        const quint64 token = m_token;
        const qint64 itemIndex = m_ticket.items.at(index).ITEMINDEX;
        QTimer::singleShot(0, this, [this, token, itemIndex]() {
            if (token == m_token && m_phase == Phase::WaitProceed) {
                emit itemReady(m_ticket.head.ID, itemIndex);
            }
        });
        return;
    }
    const quint64 token = m_token;
    QTimer::singleShot(0, this, [this, token, index]() {
        if (token == m_token && m_phase == Phase::WaitProceed && index == m_index) {
            startItem(index);
        }
    });
}

void TicketRunner::proceed() {
    if (m_phase == Phase::WaitProceed && m_index >= 0 && m_index < m_ticket.items.size()) {
        startItem(m_index);
    }
}

void TicketRunner::startItem(int index) {
    m_index = index;
    const arp::WFTICKETITEM item = m_ticket.items.at(index);
    m_phase = Phase::Checking;
    QString error;
    if (!m_store->recordItem(m_ticket.head.ID, item, item.ITEMINDEX, &error)) {
        failItem(tr("执行记录没能存进库里：%1").arg(error));
        return;
    }
    const quint64 token = m_token;
    emit itemStarted(m_ticket.head.ID, item.ITEMINDEX);
    if (token != m_token) {
        return;  // 接收方在信号里中止了执行
    }
    switch (item.EXECUTETYPE) {
        case kExecuteTypePrompt:
            m_phase = Phase::WaitConfirm;
            emit itemAwaitingConfirmation(m_ticket.head.ID, item.ITEMINDEX);
            return;
        case kExecuteTypeCheck: {
            bool known = false;
            if (positionReached(*m_view, item, &known)) {
                completeItem(tr("检查无误"));
            } else {
                failItem(known ? tr("检查不符：设备不在要求的位置") : tr("检查不符：设备状态不明"));
            }
            return;
        }
        case kExecuteTypeManual:
            if (item.YXID == 0) {
                m_phase = Phase::WaitConfirm;
                emit itemAwaitingConfirmation(m_ticket.head.ID, item.ITEMINDEX);
                return;
            }
            checkItem(index, false);
            return;
        case kExecuteTypeControl:
            checkItem(index, false);
            return;
        case kExecuteTypePlaceSign: {
            if (m_signStore == nullptr) {
                failItem(tr("未配置挂牌存储服务，不能执行挂牌项"));
                return;
            }
            const qint64 equipId = equipIdOfSignItem(*m_config, item);
            PlaceSignRequest req;
            req.MODELID = item.OPERTYPE;
            req.EQUIPID = equipId;
            req.CREATEPERSON = m_execution.OPERATOR;
            if (m_pictureSignResolver) {
                QString picName;
                qint64 px = 0;
                qint64 py = 0;
                if (m_pictureSignResolver(equipId, &picName, &px, &py) && !picName.trimmed().isEmpty()) {
                    req.PICNAME = picName;
                    req.POINTX = px;
                    req.POINTY = py;
                }
            }
            PlaceSignResult placed;
            QString signErr;
            if (!m_signStore->placeSign(req, &placed, &signErr)) {
                failItem(tr("自动挂牌失败：%1").arg(signErr));
                return;
            }
            emit signsChanged();
            completeItem(tr("已自动挂牌（记录 %1）").arg(placed.historyRow.ID));
            return;
        }
        case kExecuteTypeRemoveSign: {
            if (m_signStore == nullptr) {
                failItem(tr("未配置挂牌存储服务，不能执行摘牌项"));
                return;
            }
            const qint64 equipId = equipIdOfSignItem(*m_config, item);
            int removed = 0;
            int remaining = 0;
            QString signErr;
            if (!m_signStore->removeSignsForEquip(equipId, item.OPERTYPE, m_execution.OPERATOR,
                                                  m_execution.SUPERVISOR, &removed, &remaining,
                                                  &signErr)) {
                failItem(tr("自动摘牌失败：%1").arg(signErr));
                return;
            }
            if (removed == 0) {
                failItem(tr("设备上没有可摘除的对应在挂标志牌"));
                return;
            }
            emit signsChanged();
            completeItem(tr("已自动摘牌 %1 块（设备剩余在挂 %2 块）").arg(removed).arg(remaining));
            return;
        }
        default:
            failItem(tr("票项的执行方式不认识"));
            return;
    }
}

void TicketRunner::checkItem(int index, bool rehearsal) {
    const OperationRequest request = requestOf(m_ticket.items.at(index), rehearsal);
    const quint64 token = m_token;
    const std::shared_ptr<SimulatedStateView> viewGuard = m_view;
    QPointer<TicketRunner> self(this);
    // 校验器可能在 check 里同步回调；一律排到下一轮事件循环再处理，免得票项多时层层递归。
    m_checker->check(
        request, *viewGuard,
        [self, token, index, rehearsal, viewGuard](const CheckResult &result) {
            if (self.isNull()) {
                return;
            }
            QTimer::singleShot(0, self.data(), [self, token, index, rehearsal, result]() {
                if (self.isNull()) {
                    return;
                }
                if (rehearsal) {
                    self->onRehearsalChecked(token, index, result);
                } else {
                    self->onExecutionChecked(token, index, result);
                }
            });
        });
}

void TicketRunner::onExecutionChecked(quint64 token, int index, const CheckResult &result) {
    if (token != m_token || m_phase != Phase::Checking || index != m_index) {
        return;
    }
    if (!result.allowed) {
        failItem(result.message);
        return;
    }
    const arp::WFTICKETITEM &item = m_ticket.items.at(index);
    if (item.EXECUTETYPE == kExecuteTypeManual) {
        m_phase = Phase::WaitConfirm;
        emit itemAwaitingConfirmation(m_ticket.head.ID, item.ITEMINDEX);
        return;
    }
    OperationRequest request = requestOf(item, false);
    completeRequest(*m_config, &request);
    if (request.CTRLSIGNALID == 0) {
        failItem(tr("找不到该设备的遥控"));
        return;
    }
    // 先进入等结果的状态再下发：调用方可能在 sendControl 里就交回结果。
    m_phase = Phase::WaitControl;
    m_controlTimer.start(m_controlTimeoutMs);
    QString error;
    if (!m_sink->sendControl(controlOrderOf(request, result), &error)) {
        if (token == m_token && m_phase == Phase::WaitControl) {
            failItem(tr("遥控没能下发：%1").arg(error));
        }
    }
}

void TicketRunner::controlFinished(qint64 ticketId, qint64 itemIndex, bool succeeded,
                                   const QString &message) {
    if (m_phase != Phase::WaitControl || ticketId != m_ticket.head.ID ||
        itemIndex != currentItem()) {
        return;
    }
    m_controlTimer.stop();
    if (!succeeded) {
        failItem(message.isEmpty() ? tr("遥控失败") : tr("遥控失败：%1").arg(message));
        return;
    }
    const arp::WFTICKETITEM &item = m_ticket.items.at(m_index);
    double target = 0.0;
    if (item.YXID <= 0 || !targetPositionOf(item.OPERTYPE, &target)) {
        completeItem(tr("遥控成功"));
        return;
    }
    // 位置以实时断面为准：去掉叠加在这个点上的人工记位。
    // 配了遥信点（YXID > 0）时不能因实时库暂缺该点而伪造到位，一律进入等变位并在超时后安全中止。
    m_view->removeDigital(item.YXID);
    bool known = false;
    if (positionReached(*m_view, item, &known)) {
        completeItem(tr("遥控成功，设备已到位"));
        return;
    }
    m_phase = Phase::WaitPosition;
    m_positionClock.start();
    m_positionTimer.start(m_positionPollMs);
}

void TicketRunner::onControlTimeout() {
    if (m_phase == Phase::WaitControl) {
        failItem(tr("等遥控结果超时"));
    }
}

void TicketRunner::onPositionPoll() {
    if (m_phase != Phase::WaitPosition) {
        m_positionTimer.stop();
        return;
    }
    bool known = false;
    if (positionReached(*m_view, m_ticket.items.at(m_index), &known)) {
        completeItem(tr("遥控成功，设备已到位"));
    } else if (m_positionClock.elapsed() >= m_positionTimeoutMs) {
        failItem(known ? tr("遥控后设备位置没有变到位") : tr("遥控后无法核对设备位置：实时库无遥信数据"));
    }
}

void TicketRunner::confirmItem() {
    if (m_phase != Phase::WaitConfirm) {
        return;
    }
    const arp::WFTICKETITEM &item = m_ticket.items.at(m_index);
    double target = 0.0;
    if (item.EXECUTETYPE == kExecuteTypeManual && item.YXID > 0 &&
        targetPositionOf(item.OPERTYPE, &target)) {
        m_view->setDigital(item.YXID, target);
    }
    completeItem(tr("操作人已确认"));
}

void TicketRunner::abort(const QString &reason) {
    const QString message = reason.trimmed().isEmpty() ? tr("操作人中止") : reason.trimmed();
    switch (m_phase) {
        case Phase::Idle:
        case Phase::Finishing:
            return;
        case Phase::Rehearsing:
            finishRehearsal(false, currentItem(), message);
            return;
        case Phase::WaitProceed:
            // 下一项还没开始：不记失败，票停在这一项。
            finishExecution(false, message);
            return;
        case Phase::Checking:
        case Phase::WaitControl:
        case Phase::WaitPosition:
        case Phase::WaitConfirm:
            failItem(message);
            return;
    }
}

void TicketRunner::completeItem(const QString &message) {
    m_controlTimer.stop();
    m_positionTimer.stop();
    arp::WFTICKETITEM &item = m_ticket.items[m_index];
    item.OPERRESULT = kItemResultDone;
    item.OPERTIME = sql::nowToSecond();
    const int next = m_index + 1;
    const bool last = next >= m_ticket.items.size();
    const qint64 current = last ? item.ITEMINDEX : m_ticket.items.at(next).ITEMINDEX;
    QString error;
    if (!m_store->recordItem(m_ticket.head.ID, item, current, &error)) {
        m_phase = Phase::Finishing;
        emit itemFinished(m_ticket.head.ID, item.ITEMINDEX, true, message);
        finishExecution(false, tr("执行记录没能存进库里：%1").arg(error));
        return;
    }
    const qint64 itemIndex = item.ITEMINDEX;
    if (last) {
        m_phase = Phase::Finishing;
    } else {
        m_index = next;
        m_phase = Phase::WaitProceed;
    }
    const quint64 token = m_token;
    emit itemFinished(m_ticket.head.ID, itemIndex, true, message);
    if (token != m_token) {
        return;  // 接收方在信号里中止了执行
    }
    if (last) {
        finishExecution(true, tr("操作票执行完成"));
    } else {
        scheduleItem(next);
    }
}

void TicketRunner::failItem(const QString &message) {
    m_controlTimer.stop();
    m_positionTimer.stop();
    if (m_sink != nullptr) {
        m_sink->cancelControl();
    }
    m_phase = Phase::Finishing;
    ++m_token;
    arp::WFTICKETITEM &item = m_ticket.items[m_index];
    item.OPERRESULT = kItemResultFailed;
    item.OPERTIME = sql::nowToSecond();
    QString text = message;
    QString error;
    if (!m_store->recordItem(m_ticket.head.ID, item, item.ITEMINDEX, &error)) {
        text += tr("（执行记录没能存进库里：%1）").arg(error);
    }
    emit itemFinished(m_ticket.head.ID, item.ITEMINDEX, false, text);
    finishExecution(false, tr("第 %1 项失败，操作票中止：%2").arg(item.ITEMINDEX).arg(text));
}

void TicketRunner::finishExecution(bool completed, const QString &message) {
    m_controlTimer.stop();
    m_positionTimer.stop();
    if (m_sink != nullptr) {
        m_sink->cancelControl();
    }
    m_phase = Phase::Finishing;
    ++m_token;
    const qint64 ticketId = m_ticket.head.ID;
    const qint64 stopped = completed ? 0 : currentItem();
    QString text = message;
    QString error;
    if (!m_store->finishExecution(ticketId,
                                  completed ? TicketState::Completed : TicketState::Aborted,
                                  sql::nowToSecond(), &error)) {
        text += tr("（归档没能存进库里：%1）").arg(error);
    }
    resetRun();
    emit executionFinished(ticketId, completed, stopped, text);
}

// ---- 工具 ----

OperationRequest TicketRunner::requestOf(const arp::WFTICKETITEM &item, bool rehearsal) const {
    OperationRequest request;
    request.YXID = item.YXID > 0 ? item.YXID : 0;
    request.OPERTYPE = item.OPERTYPE;
    request.EQUIPID = m_config->equipOfDigital(item.YXID);
    if (item.EXECUTETYPE == kExecuteTypeControl && request.YXID > 0) {
        request.CTRLSIGNALID = m_config->controlOfDigital(request.YXID);
    }
    request.operatorName = m_execution.OPERATOR;
    request.supervisorName = m_execution.SUPERVISOR;
    request.rehearsal = rehearsal;
    if (rehearsal) {
        request.hasSimulatedSigns = true;
        request.simulatedActiveSigns = m_simSigns;
    }
    request.ticketId = m_ticket.head.ID;
    request.ticketItem = item.ITEMINDEX;
    return request;
}

bool TicketRunner::positionReached(const StateView &view, const arp::WFTICKETITEM &item,
                                   bool *known) const {
    *known = false;
    double target = 0.0;
    if (item.YXID <= 0 || !targetPositionOf(item.OPERTYPE, &target)) {
        return false;
    }
    PointState state;
    if (!view.readDigital(item.YXID, &state)) {
        return false;
    }
    *known = true;
    return state.usable && std::fabs(state.value - target) < 0.5;
}

void TicketRunner::resetRun() {
    m_controlTimer.stop();
    m_positionTimer.stop();
    if (m_sink != nullptr) {
        m_sink->cancelControl();
    }
    m_phase = Phase::Idle;
    m_index = -1;
    m_ticket = Ticket();
    m_rehearsalInitialState = TicketState::Draft;
    m_execution = arp::WFEXECUTETICKET();
    m_view.reset();
    m_simSigns.clear();
    m_nextSimSignId = -1;
}

}  // namespace wf
}  // namespace arp
