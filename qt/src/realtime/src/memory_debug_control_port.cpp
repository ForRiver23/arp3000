#include "arp/realtime/debug_control_port.h"

#include <QObject>

namespace arp {
namespace realtime {

MemoryDebugControlPort::MemoryDebugControlPort()
    : m_controllable(true)
    , m_whyNot()
    , m_autoReply(true)
    , m_autoResultCode(0)
    , m_autoReason()
    , m_nextRequestId(1)
    , m_requests()
    , m_outcomes()
{
}

void MemoryDebugControlPort::setControllable(bool ok, const QString &whyNot)
{
    m_controllable = ok;
    m_whyNot = whyNot;
}

void MemoryDebugControlPort::setAutoReply(bool autoReply, int resultCode, const QString &reason)
{
    m_autoReply = autoReply;
    m_autoResultCode = resultCode;
    m_autoReason = reason;
}

void MemoryDebugControlPort::pushOutcome(const DebugControlOutcome &outcome)
{
    m_outcomes.append(outcome);
}

const QList<DebugControlRequest> &MemoryDebugControlPort::requests() const
{
    return m_requests;
}

bool MemoryDebugControlPort::canControl(QString *why) const
{
    if (!m_controllable && why != nullptr) {
        *why = m_whyNot.isEmpty() ? QObject::tr("当前不可下发调试控制") : m_whyNot;
    }
    return m_controllable;
}

bool MemoryDebugControlPort::send(const DebugControlRequest &request, qint64 *requestId,
                                  QString *error)
{
    if (!canControl(error)) {
        return false;
    }
    const qint64 reqId = m_nextRequestId++;
    if (requestId != nullptr) {
        *requestId = reqId;
    }
    m_requests.append(request);
    if (m_autoReply) {
        DebugControlOutcome out;
        out.requestId = reqId;
        out.targetKind = request.targetKind;
        out.signalId = request.signalId;
        out.controlStep = request.controlStep == 0 ? 2 : request.controlStep;
        out.resultCode = m_autoResultCode;
        out.reason = m_autoReason;
        m_outcomes.append(out);
    }
    return true;
}

quint64 MemoryDebugControlPort::mark() const
{
    return static_cast<quint64>(m_outcomes.size());
}

QList<DebugControlOutcome> MemoryDebugControlPort::resultsSince(quint64 *mark, bool *lost)
{
    if (lost != nullptr) {
        *lost = false;
    }
    const int from =
        mark != nullptr ? static_cast<int>(qMin<quint64>(*mark, static_cast<quint64>(m_outcomes.size())))
                        : 0;
    if (mark != nullptr) {
        *mark = static_cast<quint64>(m_outcomes.size());
    }
    return m_outcomes.mid(from);
}

}  // namespace realtime
}  // namespace arp
