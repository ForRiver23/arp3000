#include "arp/wf/simulated_host.h"

#include "simulated_frame.h"

#include "arp/front/byte_transport.h"

namespace arp {
namespace wf {

SimulatedHost::SimulatedHost(front::ByteTransport *transport, QObject *parent)
    : QObject(parent), m_transport(transport), m_requestCount(0) {
    m_default.behavior = Behavior::Allow;
    m_default.code = 0;
    m_transport->setParent(this);
    connect(m_transport, &front::ByteTransport::bytesReceived, this, &SimulatedHost::onBytes);
    connect(m_transport, &front::ByteTransport::disconnected, this, [this]() { m_buffer.clear(); });
}

SimulatedHost::~SimulatedHost() {}

void SimulatedHost::start() { m_transport->open(); }

void SimulatedHost::stop() { m_transport->close(); }

void SimulatedHost::setBehavior(Behavior behavior, qint64 code, const QString &text) {
    m_default.behavior = behavior;
    m_default.code = code;
    m_default.text = text;
}

void SimulatedHost::setBehaviorFor(qint64 EQUIPID, Behavior behavior, qint64 code,
                                   const QString &text) {
    Rule rule;
    rule.behavior = behavior;
    rule.code = code;
    rule.text = text;
    m_byEquip.insert(EQUIPID, rule);
}

void SimulatedHost::clearBehaviors() {
    m_byEquip.clear();
    setBehavior(Behavior::Allow);
}

void SimulatedHost::onBytes(const QByteArray &bytes) {
    for (const QByteArray &line : simulated_frame::takeLines(&m_buffer, bytes)) {
        DeviceRequest request;
        if (simulated_frame::decodeRequest(line, &request)) {
            handleRequest(request);
        }
    }
}

void SimulatedHost::handleRequest(const DeviceRequest &request) {
    ++m_requestCount;
    m_lastRequest = request;
    emit requestReceived(request);
    const Rule rule = m_byEquip.value(request.EQUIPID, m_default);
    switch (rule.behavior) {
        case Behavior::Silent:
            return;
        case Behavior::Drop:
            m_transport->close();
            return;
        case Behavior::Allow:
        case Behavior::Deny:
            break;
    }
    DeviceAnswer answer;
    answer.sequence = request.sequence;
    answer.allowed = rule.behavior == Behavior::Allow;
    answer.code = answer.allowed ? 0 : rule.code;
    answer.text = answer.allowed ? QString() : rule.text;
    m_transport->write(simulated_frame::encodeAnswer(answer));
}

}  // namespace wf
}  // namespace arp
