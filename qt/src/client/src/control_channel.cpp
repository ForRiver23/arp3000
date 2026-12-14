#include "control_channel.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/wf_config.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QSysInfo>

#include <cstdint>
#include <vector>

namespace arp {
namespace client {

namespace {

QString trChannel(const char *text) {
    return QCoreApplication::translate("arp::client::ControlChannel", text);
}

const int kDefaultPollMs = 100;

// 取本工作站首个非回环 IP（优先 IPv4），写入命令 peerEndpoint 供 HTOPERATIONLOG.ORIGSTATION 留痕。
QString localWorkstationIp() {
    QString fallbackV6;
    const QList<QNetworkInterface> ifaces = QNetworkInterface::allInterfaces();
    for (int i = 0; i < ifaces.size(); ++i) {
        const QNetworkInterface &iface = ifaces.at(i);
        const QNetworkInterface::InterfaceFlags flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) ||
            !flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        const QList<QNetworkAddressEntry> entries = iface.addressEntries();
        for (int j = 0; j < entries.size(); ++j) {
            const QHostAddress ip = entries.at(j).ip();
            if (ip.isLoopback() || ip.isNull()) {
                continue;
            }
            if (ip.protocol() == QAbstractSocket::IPv4Protocol) {
                return ip.toString();
            }
            if (fallbackV6.isEmpty() && ip.protocol() == QAbstractSocket::IPv6Protocol) {
                fallbackV6 = ip.toString();
            }
        }
    }
    return fallbackV6;
}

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
    if (outcome.resultCode != scada::control_result::Success && !outcome.reason.isEmpty()) {
        return trChannel("%1失败：%2").arg(step, outcome.reason);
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

bool RtdbControlWriter::write(const wf::ControlOrder &order, qint64 controlStep, qint64 *requestId,
                              QString *error) {
    rtdb::CommandValue command = rtdb::CommandValue();
    command.requestId = rtdb::newRequestId();
    *requestId = command.requestId;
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
    // 来源：票内遥控是操作票，其余是本站人机。来源名称记本机名，
    // 操作记录（HTOPERATIONLOG.ORIGSTATION）里能看出是哪台工作站。
    // scada 按来源判远方/就地（远方位置时拒本站的命令）。
    command.source = order.ticketId != 0 ? rtdb::CommandSourceTicket : rtdb::CommandSourceLocalHmi;
    rtdb::copyUtf8Field(QSysInfo::machineHostName().toUtf8().toStdString(), command.sourceName,
                        sizeof(command.sourceName));
    const QString localIp = localWorkstationIp();
    if (!localIp.isEmpty()) {
        rtdb::copyUtf8Field(localIp.toUtf8().toStdString(), command.peerEndpoint,
                            sizeof(command.peerEndpoint));
    }
    command.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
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

void MemoryResultSource::push(const ControlOutcome &outcome) { m_all.append(outcome); }

quint64 MemoryResultSource::mark() const { return quint64(m_all.size()); }

QList<ControlOutcome> MemoryResultSource::since(quint64 *mark, bool *lost) {
    *lost = false;
    const int from = int(qMin<quint64>(*mark, quint64(m_all.size())));
    *mark = quint64(m_all.size());
    return m_all.mid(from);
}

quint64 RtdbResultSource::mark() const {
    return rtdb::RtdbMng::instance().cursorAtEnd(rtdb::kQueueControlResult).next;
}

QList<ControlOutcome> RtdbResultSource::since(quint64 *mark, bool *lost) {
    const int kBatch = 64;
    QList<ControlOutcome> out;
    *lost = false;
    rtdb::QueueCursor cursor;
    cursor.next = *mark;
    std::vector<rtdb::ControlResult> rows;
    int got = kBatch;
    while (got == kBatch) {
        rows.clear();
        std::uint64_t skipped = 0;
        got = rtdb::RtdbMng::instance().readControlResultSince(&cursor, &rows, kBatch, &skipped);
        *lost = *lost || skipped != 0;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const rtdb::ControlResult &row = rows[i];
            // 前置的回执由 scada 确认后另写结论；人机只看 scada 的结论。
            if (row.source != rtdb::ControlResultSourceScada) {
                continue;
            }
            ControlOutcome outcome;
            outcome.CTRLSIGNALID = row.CTRLSIGNALID;
            outcome.controlStep = row.controlStep;
            outcome.resultCode = row.resultCode;
            outcome.ticketId = row.ticketId;
            outcome.ticketItem = row.ticketItem;
            outcome.requestId = row.requestId;
            outcome.reason =
                QString::fromStdString(rtdb::utf8Field(row.reason, sizeof(row.reason)));
            out.append(outcome);
        }
    }
    *mark = cursor.next;
    return out;
}

TicketControlSink::TicketControlSink(QObject *parent)
    : QObject(parent),
      m_runner(nullptr),
      m_writer(nullptr),
      m_results(nullptr),
      m_step(0),
      m_requestId(0),
      m_mark(0),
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
        *error = trChannel("遥控结果读不回来，操作票的遥控项不能执行");
        return false;
    }
    // 下发前取位置：之前的结论与本项无关。
    m_mark = m_results->mark();
    if (!m_writer->write(order, controlStepSelect(), &m_requestId, error)) {
        return false;
    }
    m_order = order;
    m_step = controlStepSelect();
    m_waiting = true;
    m_poll.start();
    return true;
}

void TicketControlSink::cancelControl() {
    if (!m_waiting) {
        return;
    }
    const bool needCancel = (m_step == controlStepSelect());
    m_waiting = false;
    m_poll.stop();
    if (needCancel) {
        sendBestEffortCancel();
    }
}

void TicketControlSink::sendBestEffortCancel() {
    if (m_writer == nullptr || m_order.CTRLSIGNALID <= 0) {
        return;
    }
    qint64 cancelRequestId = 0;
    QString ignoredError;
    m_writer->write(m_order, controlStepCancel(), &cancelRequestId, &ignoredError);
}

bool TicketControlSink::matches(const ControlOutcome &outcome) const {
    // 按这一阶段命令的请求编号对上（同一遥控同时有别的请求时，别人的结论不算）。
    return outcome.requestId != 0 && outcome.requestId == m_requestId &&
           outcome.CTRLSIGNALID == m_order.CTRLSIGNALID && outcome.controlStep == m_step;
}

void TicketControlSink::poll() {
    if (!m_waiting || m_results == nullptr) {
        m_poll.stop();
        return;
    }
    bool lost = false;
    const QList<ControlOutcome> outcomes = m_results->since(&m_mark, &lost);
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
            if (!m_writer->write(m_order, controlStepExecute(), &m_requestId, &error)) {
                sendBestEffortCancel();
                finish(false, trChannel("执行没有下发：%1").arg(error));
                return;
            }
            m_step = controlStepExecute();
            continue;
        }
        finish(true, controlOutcomeText(outcome));
        return;
    }
    if (m_waiting && lost) {
        if (m_step == controlStepSelect()) {
            sendBestEffortCancel();
        }
        finish(false, trChannel("遥控结论没有读到，按超时处理"));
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
