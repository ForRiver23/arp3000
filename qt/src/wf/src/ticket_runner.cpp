#include "arp/wf/ticket_runner.h"

#include "sql_support.h"

#include "arp/wf/checker.h"
#include "arp/wf/control_sink.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include <QDateTime>
#include <QPointer>

#include <cmath>

namespace arp {
namespace wf {

namespace {

const int kDefaultPositionPollMs = 200;

}  // namespace

TicketRunner::TicketRunner(const WfConfig *config, TicketStore *store, Checker *checker,
                           QObject *parent)
    : QObject(parent),
      m_config(config),
      m_store(store),
      m_checker(checker),
      m_live(nullptr),
      m_sink(nullptr),
      m_controlTimeoutMs(kControlResultTimeoutMs),
      m_positionTimeoutMs(kPositionTimeoutMs),
      m_positionPollMs(kDefaultPositionPollMs),
      m_phase(Phase::Idle),
      m_token(0),
      m_index(-1),
      m_positionDeadline(0) {
    m_controlTimer.setSingleShot(true);
    connect(&m_controlTimer, &QTimer::timeout, this, &TicketRunner::onControlTimeout);
    connect(&m_positionTimer, &QTimer::timeout, this, &TicketRunner::onPositionPoll);
}

TicketRunner::~TicketRunner() {}

void TicketRunner::setLiveView(const StateView *view) { m_live = view; }

void TicketRunner::setControlSink(ControlSink *sink) { m_sink = sink; }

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
        *error = tr("正在预演或执行另一张票");
        return false;
    }
    Ticket ticket;
    if (!m_store->load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.state() == TicketState::Executing || ticketFinished(ticket.state())) {
        *error = tr("该票已开始执行或已经结束，不能预演");
        return false;
    }
    if (ticket.items.isEmpty()) {
        *error = tr("该票没有票项");
        return false;
    }
    m_ticket = ticket;
    m_execution = arp::WFEXECUTETICKET();
    // 模拟断面：复制实时断面（WFINITIALSTATE 其他取值待确认，同样取实时断面）。
    m_view.reset(new SimulatedStateView(m_live, true));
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
    if (item.EXECUTETYPE == kExecuteTypePrompt ||
        (item.EXECUTETYPE == kExecuteTypeManual && item.YXID <= 0)) {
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
                        tr("第 %1 项五防校验不通过：%2").arg(item.ITEMINDEX).arg(result.message));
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
    m_phase = Phase::Finishing;
    ++m_token;
    QString text = message;
    QString error;
    if (!m_store->setState(ticketId, passed ? TicketState::Rehearsed : TicketState::Draft,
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
        *error = tr("正在预演或执行另一张票");
        return false;
    }
    if (m_live == nullptr || m_sink == nullptr) {
        *error = tr("没有实时数据或遥控通道，不能执行");
        return false;
    }
    Ticket ticket;
    if (!m_store->load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticketFinished(ticket.state())) {
        *error = tr("该票已经执行结束");
        return false;
    }
    if (ticket.items.isEmpty()) {
        *error = tr("该票没有票项");
        return false;
    }
    arp::WFEXECUTETICKET execution;
    if (ticket.state() == TicketState::Executing) {
        // 上次执行中断：接着执行票的进度往下走。
        bool found = false;
        if (!m_store->loadExecution(ticketId, &execution, &found, error)) {
            return false;
        }
        if (!found) {
            *error = tr("该票的执行记录丢失，不能接着执行");
            return false;
        }
    } else {
        if (m_config->rehearsalRequired() && ticket.state() != TicketState::Rehearsed) {
            *error = tr("该票未通过模拟预演，不能执行");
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
        if (!m_store->nextTicketNo(&execution.TICKETNO, &display, error) ||
            !m_store->beginExecution(execution, error)) {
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
            if (item.YXID <= 0) {
                m_phase = Phase::WaitConfirm;
                emit itemAwaitingConfirmation(m_ticket.head.ID, item.ITEMINDEX);
                return;
            }
            checkItem(index, false);
            return;
        case kExecuteTypeControl:
            checkItem(index, false);
            return;
        default:
            failItem(tr("票项的执行方式不认识"));
            return;
    }
}

void TicketRunner::checkItem(int index, bool rehearsal) {
    const OperationRequest request = requestOf(m_ticket.items.at(index), rehearsal);
    const quint64 token = m_token;
    QPointer<TicketRunner> self(this);
    // 校验器可能在 check 里同步回调；一律排到下一轮事件循环再处理，免得票项多时层层递归。
    m_checker->check(request, *m_view, [self, token, index, rehearsal](const CheckResult &result) {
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
    m_lastCheck = result;
    if (!result.allowed) {
        failItem(tr("五防校验不通过：%1").arg(result.message));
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
    m_view->removeDigital(item.YXID);
    bool known = false;
    if (positionReached(*m_view, item, &known)) {
        completeItem(tr("遥控成功，设备已到位"));
        return;
    }
    if (!known) {
        // 该设备没有位置上送：按遥控结果记位置。
        m_view->setDigital(item.YXID, target);
        completeItem(tr("遥控成功"));
        return;
    }
    m_phase = Phase::WaitPosition;
    m_positionDeadline = QDateTime::currentMSecsSinceEpoch() + m_positionTimeoutMs;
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
    } else if (QDateTime::currentMSecsSinceEpoch() >= m_positionDeadline) {
        failItem(tr("遥控后设备位置没有变到位"));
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
    request.YXID = item.YXID;
    request.OPERTYPE = item.OPERTYPE;
    request.EQUIPID = m_config->equipOfDigital(item.YXID);
    if (item.EXECUTETYPE == kExecuteTypeControl) {
        request.CTRLSIGNALID = m_config->controlOfDigital(item.YXID);
    }
    request.operatorName = m_execution.OPERATOR;
    request.supervisorName = m_execution.SUPERVISOR;
    request.rehearsal = rehearsal;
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
    m_phase = Phase::Idle;
    m_index = -1;
    m_ticket = Ticket();
    m_execution = arp::WFEXECUTETICKET();
    m_view.reset();
}

}  // namespace wf
}  // namespace arp
