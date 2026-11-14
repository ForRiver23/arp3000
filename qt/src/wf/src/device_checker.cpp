#include "arp/wf/device_checker.h"

#include "arp/wf/device_driver.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

namespace arp {
namespace wf {

DeviceChecker::DeviceChecker(const WfConfig *config, DeviceDriver *driver, QObject *parent)
    : QObject(parent),
      m_config(config),
      m_driver(driver),
      m_waiting(false),
      m_nextSequence(1),
      m_timeoutMs(kDeviceAnswerTimeoutMs) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &DeviceChecker::onTimeout);
    connect(m_driver, &DeviceDriver::answered, this, &DeviceChecker::onAnswered);
    connect(m_driver, &DeviceDriver::disconnected, this, &DeviceChecker::onDisconnected);
}

DeviceChecker::~DeviceChecker() {}

void DeviceChecker::setAnswerTimeoutMs(int ms) {
    m_timeoutMs = ms > 0 ? ms : kDeviceAnswerTimeoutMs;
}

int DeviceChecker::answerTimeoutMs() const { return m_timeoutMs; }

void DeviceChecker::check(const OperationRequest &request, const StateView &view, Callback done) {
    Q_UNUSED(view);
    Pending pending;
    pending.request = request;
    completeRequest(*m_config, &pending.request);
    pending.done = done;
    pending.sequence = m_nextSequence++;
    if (m_nextSequence == 0) {
        m_nextSequence = 1;
    }
    if (!m_driver->isConnected()) {
        CheckResult result;
        result.allowed = false;
        result.wfResult = WfResultUnavailable;
        result.source = CheckSource::Disconnected;
        result.message = tr("五防装置没有连上");
        result.cause = result.message;
        done(result);
        return;
    }
    m_queue.append(pending);
    sendNext();
}

void DeviceChecker::sendNext() {
    while (!m_waiting && !m_queue.isEmpty()) {
        const Pending &pending = m_queue.first();
        DeviceRequest request;
        request.sequence = pending.sequence;
        request.EQUIPID = pending.request.EQUIPID;
        request.YXID = pending.request.YXID;
        request.CTRLSIGNALID = pending.request.CTRLSIGNALID;
        request.OPERTYPE = pending.request.OPERTYPE;
        request.rehearsal = pending.request.rehearsal;
        const arp::CFGEQUIP *equip = m_config->findEquip(pending.request.EQUIPID);
        if (equip != nullptr) {
            request.WFEQUIPSN = equip->WFEQUIPSN.trimmed();
        }
        if (m_driver->send(request)) {
            m_waiting = true;
            m_timer.start(m_timeoutMs);
            return;
        }
        const Pending failed = m_queue.takeFirst();
        CheckResult result;
        result.allowed = false;
        result.wfResult = WfResultUnavailable;
        result.source = CheckSource::Disconnected;
        result.message = tr("无法向五防装置发送请求");
        result.cause = result.message;
        failed.done(result);
    }
}

void DeviceChecker::finishCurrent(const CheckResult &result) {
    m_timer.stop();
    m_waiting = false;
    if (m_queue.isEmpty()) {
        return;
    }
    const Pending done = m_queue.takeFirst();
    done.done(result);
    sendNext();
}

void DeviceChecker::failAll(const CheckResult &result) {
    m_timer.stop();
    m_waiting = false;
    QList<Pending> queue;
    queue.swap(m_queue);
    for (const Pending &pending : queue) {
        pending.done(result);
    }
}

void DeviceChecker::onAnswered(const DeviceAnswer &answer) {
    // 超时之后才到的应答、不是当前请求的应答都不理会。
    if (!m_waiting || m_queue.isEmpty() || answer.sequence != m_queue.first().sequence) {
        return;
    }
    finishCurrent(resultOfAnswer(answer));
}

void DeviceChecker::onDisconnected() {
    if (m_queue.isEmpty()) {
        m_waiting = false;
        return;
    }
    CheckResult result;
    result.allowed = false;
    result.wfResult = WfResultUnavailable;
    result.source = CheckSource::Disconnected;
    result.message = tr("与五防装置的连接中断");
    result.cause = result.message;
    failAll(result);
}

void DeviceChecker::onTimeout() {
    if (!m_waiting) {
        return;
    }
    CheckResult result;
    result.allowed = false;
    result.wfResult = WfResultUnavailable;
    result.source = CheckSource::Timeout;
    result.message = tr("五防装置没有应答");
    result.cause = result.message;
    finishCurrent(result);
}

CheckResult DeviceChecker::resultOfAnswer(const DeviceAnswer &answer) const {
    CheckResult result;
    result.source = CheckSource::Device;
    if (answer.allowed) {
        result.allowed = true;
        result.wfResult = WfResultPassed;
        result.message = tr("五防装置允许该操作");
        return result;
    }
    result.allowed = false;
    result.wfResult = WfResultRejected;
    result.WARNINGCODE = answer.code;
    const arp::CFGWFRULEWARNINGTYPE *warning =
        answer.code > 0 ? m_config->findWarning(answer.code) : nullptr;
    if (warning != nullptr && !warning->WARNINGINFO.trimmed().isEmpty()) {
        result.WARNINGTYPEID = warning->WARNINGTYPEID;
        result.message = warning->WARNINGINFO.trimmed();
    } else if (!answer.text.trimmed().isEmpty()) {
        result.message = answer.text.trimmed();
    } else {
        result.message = tr("五防装置禁止该操作");
    }
    result.cause = result.message;
    return result;
}

}  // namespace wf
}  // namespace arp
