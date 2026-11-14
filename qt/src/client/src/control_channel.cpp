#include "control_channel.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/wf_config.h"

#include <QCoreApplication>

namespace arp {
namespace client {

namespace {

QString trChannel(const char *text) {
    return QCoreApplication::translate("arp::client::ControlChannel", text);
}

const int kDefaultPollMs = 100;

}  // namespace

qint64 controlStepSelect() { return scada::control_phase::Selected; }

qint64 controlStepExecute() { return scada::control_phase::Executing; }

qint64 controlStepCancel() { return scada::control_phase::Cancel; }

bool controlSucceeded(const ControlOutcome &outcome) {
    return outcome.resultCode == scada::control_result::Success;
}

QString controlOutcomeText(const ControlOutcome &outcome) {
    QString step;
    if (outcome.controlStep == controlStepSelect()) {
        step = trChannel("选择");
    } else if (outcome.controlStep == controlStepExecute()) {
        step = trChannel("执行");
    } else {
        step = trChannel("撤销");
    }
    switch (outcome.resultCode) {
        case scada::control_result::Success:
            return trChannel("%1成功").arg(step);
        case scada::control_result::Rejected:
            return trChannel("%1失败：被拒绝").arg(step);
        case scada::control_result::Timeout:
            return trChannel("%1失败：超时").arg(step);
        case scada::control_result::NotSelected:
            return trChannel("%1失败：没有选择").arg(step);
        default:
            break;
    }
    return trChannel("%1失败（结果 %2）").arg(step).arg(outcome.resultCode);
}

ControlCommandWriter::~ControlCommandWriter() {}

RtdbControlWriter::RtdbControlWriter(const wf::WfConfig *config) : m_config(config) {}

bool RtdbControlWriter::write(const wf::ControlOrder &order, qint64 controlStep, QString *error) {
    rtdb::CommandValue command = rtdb::CommandValue();
    command.CTRLSIGNALID = order.CTRLSIGNALID;
    const arp::RTCONTROL *control =
        m_config == nullptr ? nullptr : m_config->findControl(order.CTRLSIGNALID);
    command.CONTROLTYPE = control != nullptr ? control->CONTROLTYPE : 0;
    command.OPERTYPE = order.OPERTYPE;
    command.controlStep = controlStep;
    command.wfResult = order.wfResult;
    command.wfRuleId = order.wfRuleId;
    rtdb::copyUtf8Field(order.operatorName.toUtf8().toStdString(), command.operatorName,
                        sizeof(command.operatorName));
    rtdb::copyUtf8Field(order.supervisorName.toUtf8().toStdString(), command.supervisorName,
                        sizeof(command.supervisorName));
    command.ticketId = order.ticketId;
    command.ticketItem = order.ticketItem;
    const rtdb::WriteStatus status = rtdb::RtdbMng::instance().writeCommand(command);
    if (status == rtdb::kOk) {
        return true;
    }
    if (error != nullptr) {
        if (status == rtdb::kQueueFull) {
            *error = trChannel("命令队列满，稍后再试");
        } else if (status == rtdb::kNotOpen) {
            *error = trChannel("实时库未连接");
        } else {
            *error = trChannel("实时库拒收");
        }
    }
    return false;
}

ControlResultSource::~ControlResultSource() {}

void MemoryControlResultSource::push(const ControlOutcome &outcome) { m_pending.append(outcome); }

QList<ControlOutcome> MemoryControlResultSource::take() {
    const QList<ControlOutcome> out = m_pending;
    m_pending.clear();
    return out;
}

TicketControlSink::TicketControlSink(QObject *parent)
    : QObject(parent),
      m_runner(nullptr),
      m_writer(nullptr),
      m_results(nullptr),
      m_step(0),
      m_waiting(false) {
    m_poll.setInterval(kDefaultPollMs);
    connect(&m_poll, &QTimer::timeout, this, [this]() { poll(); });
}

void TicketControlSink::setRunner(wf::TicketRunner *runner) { m_runner = runner; }

void TicketControlSink::setWriter(ControlCommandWriter *writer) { m_writer = writer; }

void TicketControlSink::setResults(ControlResultSource *results) { m_results = results; }

void TicketControlSink::setPollMs(int ms) { m_poll.setInterval(ms); }

bool TicketControlSink::busy() const { return m_waiting; }

bool TicketControlSink::sendControl(const wf::ControlOrder &order, QString *error) {
    if (m_writer == nullptr) {
        *error = trChannel("没有遥控通道（实时库未连接）");
        return false;
    }
    if (m_results == nullptr) {
        *error = trChannel("遥控结果暂时读不回来，操作票的遥控项不能执行，请改为单项遥控");
        return false;
    }
    // 下发前到的结果与本项无关，丢掉。
    m_results->take();
    if (!m_writer->write(order, controlStepSelect(), error)) {
        return false;
    }
    m_order = order;
    m_step = controlStepSelect();
    m_waiting = true;
    m_poll.start();
    return true;
}

bool TicketControlSink::matches(const ControlOutcome &outcome) const {
    if (outcome.CTRLSIGNALID != m_order.CTRLSIGNALID || outcome.controlStep != m_step) {
        return false;
    }
    // 读法带回票号时按票号、项号对上；不带时只按遥控号和阶段。
    return outcome.ticketId == 0 ||
           (outcome.ticketId == m_order.ticketId && outcome.ticketItem == m_order.ticketItem);
}

void TicketControlSink::poll() {
    if (!m_waiting || m_results == nullptr) {
        m_poll.stop();
        return;
    }
    const QList<ControlOutcome> outcomes = m_results->take();
    for (int i = 0; i < outcomes.size() && m_waiting; ++i) {
        const ControlOutcome &outcome = outcomes.at(i);
        if (!matches(outcome)) {
            continue;
        }
        if (!controlSucceeded(outcome)) {
            finish(false, controlOutcomeText(outcome));
            return;
        }
        if (m_step == controlStepSelect()) {
            QString error;
            if (!m_writer->write(m_order, controlStepExecute(), &error)) {
                finish(false, trChannel("执行没有下发：%1").arg(error));
                return;
            }
            m_step = controlStepExecute();
            continue;
        }
        finish(true, controlOutcomeText(outcome));
        return;
    }
}

void TicketControlSink::finish(bool succeeded, const QString &message) {
    m_waiting = false;
    m_poll.stop();
    if (m_runner != nullptr) {
        m_runner->controlFinished(m_order.ticketId, m_order.ticketItem, succeeded, message);
    }
}

}  // namespace client
}  // namespace arp
