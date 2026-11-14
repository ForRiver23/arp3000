#include "arp/wf/simulated_device_driver.h"

#include "simulated_frame.h"

#include "arp/front/byte_transport.h"

namespace arp {
namespace wf {

SimulatedDeviceDriver::SimulatedDeviceDriver(front::ByteTransport *transport, QObject *parent)
    : DeviceDriver(parent), m_transport(transport) {
    m_transport->setParent(this);
    connect(m_transport, &front::ByteTransport::opened, this, &DeviceDriver::connected);
    connect(m_transport, &front::ByteTransport::disconnected, this, [this]() {
        m_buffer.clear();
        emit disconnected();
    });
    connect(m_transport, &front::ByteTransport::bytesReceived, this,
            &SimulatedDeviceDriver::onBytes);
}

SimulatedDeviceDriver::~SimulatedDeviceDriver() {}

void SimulatedDeviceDriver::start() { m_transport->open(); }

void SimulatedDeviceDriver::stop() { m_transport->close(); }

bool SimulatedDeviceDriver::isConnected() const { return m_transport->isOpen(); }

bool SimulatedDeviceDriver::send(const DeviceRequest &request) {
    if (!m_transport->isOpen()) {
        return false;
    }
    const QByteArray frame = simulated_frame::encodeRequest(request);
    return m_transport->write(frame) == frame.size();
}

void SimulatedDeviceDriver::onBytes(const QByteArray &bytes) {
    for (const QByteArray &line : simulated_frame::takeLines(&m_buffer, bytes)) {
        DeviceAnswer answer;
        if (simulated_frame::decodeAnswer(line, &answer)) {
            emit answered(answer);
        }
    }
}

}  // namespace wf
}  // namespace arp
