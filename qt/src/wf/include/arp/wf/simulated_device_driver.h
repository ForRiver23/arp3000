#ifndef ARP_WF_SIMULATED_DEVICE_DRIVER_H
#define ARP_WF_SIMULATED_DEVICE_DRIVER_H

#include "arp/wf/export.h"

#include "arp/wf/device_driver.h"

#include <QByteArray>

namespace arp {
namespace front {
class ByteTransport;
}

namespace wf {

// 模拟五防机的驱动。报文是本仓库为模拟五防机定的文本行格式（行首 ARPWFSIM/1），只给 SimulatedHost
// 和自检用，不是任何厂家的五防规约，不能拿去接现场五防机。格式见 README「模拟五防机」。
// 传输可以是串口、TCP 或进程内内存传输（arp_front_transport）。
class ARP_WF_EXPORT SimulatedDeviceDriver : public DeviceDriver {
    Q_OBJECT
public:
    // transport 改挂到本对象下，随本对象释放。
    explicit SimulatedDeviceDriver(front::ByteTransport *transport, QObject *parent = nullptr);
    ~SimulatedDeviceDriver() override;

    void start() override;
    void stop() override;
    bool isConnected() const override;
    bool send(const DeviceRequest &request) override;

private:
    void onBytes(const QByteArray &bytes);

    front::ByteTransport *m_transport;
    QByteArray m_buffer;
};

}  // namespace wf
}  // namespace arp

#endif
