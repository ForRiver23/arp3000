#ifndef ARP_FRONT_PORT_CHANNEL_H
#define ARP_FRONT_PORT_CHANNEL_H

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/front/port_config.h"
#include "arp/rtdb/rtdb_mng.h"

namespace arp {
namespace protocol {
struct YxFieldWrite;
}

namespace front {

class ByteTransport;
class RtdbSink;
class SessionDriver;

// 一个端口的通道：按端口配置建 A/B 两侧的 TCP 传输，建会话和驱动，并把驱动的结果写实时库。
// 双网时一侧断开由会话切到另一侧，并写日志。所有侧都断开、或会话重试耗尽时，
// 丢弃旧会话、重建一个新会话（序号复位），传输继续按重连间隔重连。
// 子类负责具体规约：建会话和驱动（buildSession），释放会话（destroySession），链路建立后的动作（onLinkUp）。
// 通讯中断（会话超时或重试耗尽、所有侧断开、正向接收方太久收不到帧）时，本端口全部点的品质置 IV、值保持，
// 一次中断只置一次；链路恢复后由总召唤、轮询写回有效值。界面的「通讯中断」显示靠这个品质。
class PortChannel : public QObject {
    Q_OBJECT
public:
    PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~PortChannel();

    // 建传输和会话，然后启动。只检查配置和传输，网络连接在后台进行。
    bool start(QString* error);
    void stop();

    const PortConfig& config() const;
    // 驱动报告的链路状态（protocol::LinkState 的原始值）。未启动时为 LinkStateDown。
    int linkState() const;
    // 会话被重建的次数，自检用。
    int rebuildCount() const;
    // 网侧 A 或 B 的通断：-1 本端口没有这一侧，0 断开，1 连上。
    int netSideState(int netSide) const;

    // 测试用：替换 A、B 两侧的传输（如内存传输），必须在 start 之前调用。
    void setTransports(ByteTransport* sideA, ByteTransport* sideB);

    // 处理一条遥控命令。返回 false 表示本端口不支持这种遥控，调用方记日志。
    // 结果不在返回值里，而是通过 controlFinished 发出，可能在本函数返回之后才发。
    virtual bool handleCommand(const ControlBinding& binding, const rtdb::CommandValue& command);
    // 按遥控信号号查绑定，找不到返回 nullptr。
    const ControlBinding* findControl(qint64 ctrlSignalId) const;

signals:
    // 一次遥控操作的结果：controlStep 为 arp::scada::control_phase::Selected 等，result 为 arp::scada::control_result 之一，同时写入遥控结果队列。
    void controlFinished(qint64 ctrlSignalId, int controlStep, int result);
    // 驱动收发的字节，原样转出（见 SessionDriver::trafficObserved）。会话重建后照样转出。
    void trafficObserved(bool sent, int netSide, const QByteArray& bytes);
    // 链路状态变了（protocol::LinkState 的原始值，与 linkState() 一致）。会话重建后新会话的状态也发一次。
    void linkStateChanged(int state);

protected:
    // 建会话和驱动，设置 m_driver。失败返回 false。
    virtual bool buildSession() = 0;
    // 释放子类持有的会话对象。调用时驱动已经删除。
    virtual void destroySession() = 0;
    // 链路变为 Up 时调用，例如 IEC 104 在这里发总召唤。
    virtual void onLinkUp();

    const PortConfig& portConfig() const;
    ByteTransport* transport(int netSide) const;
    // 网口：配置要求双网，并且 A、B 两侧的地址都有。串口：配置要求双网，并且给出了 B 侧设备名。
    bool dualRequested() const;
    // IEC 104 网口配了正向隔离（ISOLATION=FORWARD）：本端是只收的接收方，监听而不连出。
    bool forwardReceiver() const;
    RtdbSink* sink() const;
    const PointBinding* findPoint(protocol::PointRole role, int pointId) const;
    QString name() const;
    void reportControl(qint64 ctrlSignalId, int controlStep, int result);
    // 把一个点的品质置无效（值保持），子类用于单点的失败，如 Modbus 的异常应答。
    void markPointInvalid(const PointBinding& point);

    SessionDriver* m_driver;

private slots:
    void onDriverLinkState(int state);
    void onDriverSideChanged(int netSide, bool up);
    void onDriverSessionError(int error);
    void onDriverTransportError(int netSide, const QString& text);
    void onDriverTransportDisconnected();
    void onDriverYxWrites(const QVector<arp::protocol::YxFieldWrite>& writes);
    void rebuildSession();

private:
    bool createTransports(QString* error);
    void connectDriver();
    void scheduleRebuild();
    // 端口下的遥测、遥信、遥脉点全部置无效（值保持），why 写进日志。已经置过、还没恢复的不重复写。
    void invalidatePoints(const QString& why);

    PortConfig m_config;
    // 按（角色，点号）查绑定的下标。总召唤一次上千个信息体，逐个线性查找太慢。
    QHash<qint64, int> m_pointIndex;
    RtdbSink* m_sink;
    ByteTransport* m_transports[2];
    bool m_running;
    bool m_rebuildPending;
    int m_rebuilds;
    // 链路曾经建立过（之后变成断开才算中断），本次中断已经把点置了无效。
    bool m_linkWasUp;
    bool m_pointsInvalid;
};

}  // namespace front
}  // namespace arp

#endif
