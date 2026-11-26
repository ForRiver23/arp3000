#ifndef ARP_WF_DEVICE_DRIVER_H
#define ARP_WF_DEVICE_DRIVER_H

#include "arp/wf/export.h"

#include <QObject>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {

// 向独立五防装置（五防机）请求一次操作是否允许。
struct DeviceRequest {
    quint32 sequence = 0;     // 本端编号，应答带回同一个号
    qint64 EQUIPID = 0;       // CFGEQUIP.EQUIPID
    QString WFEQUIPSN;        // 五防设备编号 CFGEQUIP.WFEQUIPSN（五防机按它认设备）
    qint64 YXID = 0;          // 状态遥信
    qint64 CTRLSIGNALID = 0;  // 遥控；人工项为 0
    qint64 OPERTYPE = 0;
    bool rehearsal = false;  // 预演（五防机在它自己的模拟状态上判）
};

// 五防机的应答。
struct DeviceAnswer {
    quint32 sequence = 0;
    bool allowed = false;
    qint64 code = 0;  // 禁止的原因编码，按 CFGWFRULEWARNINGTYPE.WARNINGCODE 找提示
    QString text;     // 五防机给的提示文字，可为空
};

// 五防装置驱动：一种五防机规约一个实现。厂家规约资料未到，现在只有模拟五防机的驱动
// （SimulatedDeviceDriver，报文格式模拟专用）。一问一答由 DeviceChecker 保证：上一个请求应答、
// 超时或断线之前不发下一个。超时由 DeviceChecker 判，驱动不用管。
class ARP_WF_EXPORT DeviceDriver : public QObject {
    Q_OBJECT
public:
    explicit DeviceDriver(QObject *parent = nullptr);
    ~DeviceDriver() override;

    DeviceDriver(const DeviceDriver &) = delete;
    DeviceDriver &operator=(const DeviceDriver &) = delete;

    // 打开链路（可以是异步的：连上发 connected）。
    virtual void start() = 0;
    virtual void stop() = 0;
    virtual bool isConnected() const = 0;
    // 发出一个请求。没连上或写不出去返回假。
    virtual bool send(const DeviceRequest &request) = 0;

signals:
    void connected();
    void disconnected();
    void answered(const arp::wf::DeviceAnswer &answer);
};

}  // namespace wf
}  // namespace arp

#endif
