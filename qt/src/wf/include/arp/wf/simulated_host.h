#ifndef ARP_WF_SIMULATED_HOST_H
#define ARP_WF_SIMULATED_HOST_H

#include "arp/wf/export.h"

#include "arp/wf/device_driver.h"

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace front {
class ByteTransport;
}

namespace wf {

// 模拟五防机：收 SimulatedDeviceDriver 的请求，按设定的行为应答。只给自检和演示用。
// 行为可按设备单独设定，没设的设备用缺省行为：
//  Allow  允许；
//  Deny   禁止，带原因编码和提示文字；
//  Silent 收到请求不应答（对端看到超时）；
//  Drop   收到请求就断开链路（对端看到断线）。
class ARP_WF_EXPORT SimulatedHost : public QObject {
    Q_OBJECT
public:
    enum class Behavior { Allow, Deny, Silent, Drop };

    // transport 改挂到本对象下，随本对象释放。网口用 TcpServerTransport（端口 0 由系统分配）。
    explicit SimulatedHost(front::ByteTransport *transport, QObject *parent = nullptr);
    ~SimulatedHost() override;

    void start();
    void stop();
    front::ByteTransport *transport() const { return m_transport; }

    void setBehavior(Behavior behavior, qint64 code = 0, const QString &text = QString());
    void setBehaviorFor(qint64 EQUIPID, Behavior behavior, qint64 code = 0,
                        const QString &text = QString());
    void clearBehaviors();

    int requestCount() const { return m_requestCount; }
    DeviceRequest lastRequest() const { return m_lastRequest; }

signals:
    void requestReceived(const arp::wf::DeviceRequest &request);

private:
    struct Rule {
        Behavior behavior;
        qint64 code;
        QString text;
    };

    void onBytes(const QByteArray &bytes);
    void handleRequest(const DeviceRequest &request);

    front::ByteTransport *m_transport;
    QByteArray m_buffer;
    Rule m_default;
    QHash<qint64, Rule> m_byEquip;
    int m_requestCount;
    DeviceRequest m_lastRequest;
};

}  // namespace wf
}  // namespace arp

#endif
