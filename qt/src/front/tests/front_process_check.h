#ifndef ARP_FRONT_FRONT_PROCESS_CHECK_H
#define ARP_FRONT_FRONT_PROCESS_CHECK_H

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QProcess>
#include <QtCore/QString>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtCore/QVector>

#include "arp/proto_debug/monitor_subscriber.h"

namespace arp {
namespace front {

class PeerServer;

// arp_front_process_check：前置进程端到端自检。
// 本进程起 arp_rtdbmng（临时实例名）和三个仿真对端：IEC 104 的 A、B 两侧各一个，Modbus TCP 一个。
// 再起 arp_front 子进程，用临时 front.ini 指向这些对端。本进程附着实时库，并订阅前置进程的
// 报文监视通道（通道名随临时实例名），依次核对：
//   1. 总召后的遥测、遥信断面，以及 Modbus 轮询得到的遥信、遥测；
//   2. 对端自发的带时标变位进入 SOE 队列，时标与内容一致；
//   3. 断开工作侧（A 侧，若 A 为工作侧）后，数据经另一侧继续到达实时库；
//   4. 报文监视收到两个端口的收发报文：104 端口两侧都有，SOE 那一帧归为 SOE，Modbus 请求和应答都有；
//   5. 报文监视收到两个端口的状态都是通，累计收发帧数都大于 0 且从不倒退；关掉 Modbus 对端后，
//      Modbus 端口变为断，断开起始不早于关的时刻，累计收发帧数不少于收到的这个端口的报文条数
//      （累计从前置启动算，订阅连上之前的也在内），104 端口仍通。
// 总超时 60 秒，全部通过返回 0。
class FrontProcessCheck : public QObject {
    Q_OBJECT
public:
    explicit FrontProcessCheck(QObject* parent = nullptr);
    virtual ~FrontProcessCheck();

    // 启动子进程和对端。失败时原因已经打印。
    bool start();

private slots:
    void onPoll();
    void onDeadline();

private:
    enum class Stage {
        WaitRtdb,
        WaitData,
        WaitSoe,
        WaitFailover,
        WaitMonitor,
        WaitPortsUp,
        WaitPortDown,
        Done,
        Failed
    };

    // 报文监视里见到的报文，按位记。
    enum MonitorSeen {
        kSeenIec104Sent = 1 << 0,
        kSeenIec104Received = 1 << 1,
        kSeenIec104SideA = 1 << 2,
        kSeenIec104SideB = 1 << 3,
        kSeenSoe = 1 << 4,
        kSeenModbusRequest = 1 << 5,
        kSeenModbusReply = 1 << 6,
        kSeenAll = (1 << 7) - 1
    };

    bool attachRtdb();
    bool startPeers();
    bool writeConfig();
    void startFront();
    bool dataReady() const;
    void drainQueues();
    bool checkSoe();
    void chooseActiveSide();
    bool checkFailover();
    void noteMonitorRecords(const QVector<proto_debug::DebugRecord>& records);
    void notePortStatuses(const QVector<proto_debug::PortStatus>& statuses);
    bool portsUp();
    bool modbusPortDown();
    QString monitorMissing() const;
    QString portSummary() const;
    void finish(bool ok, const QString& reason);
    void stopChildren();

    QTemporaryDir m_dir;
    QString m_instance;
    QString m_iniPath;
    QProcess m_rtdbmng;
    QProcess m_front;
    PeerServer* m_iecA;
    PeerServer* m_iecB;
    PeerServer* m_modbus;
    PeerServer* m_active;
    PeerServer* m_standby;
    QTimer m_poll;
    QTimer m_deadline;
    QByteArray m_frontOutput;
    Stage m_stage;
    QDateTime m_soeTime;
    qint64 m_ycTimeBeforeDrop;
    proto_debug::MonitorSubscriber m_monitor;
    int m_monitorSeen;
    int m_monitorRecords;
    QDateTime m_modbusDropTime;
    // 收到的端口 2（Modbus TCP）的报文条数，按方向。
    qint64 m_modbusSentRecords;
    qint64 m_modbusReceivedRecords;
    // 每个端口上一次收到的状态，核对累计计数不倒退。
    QHash<qint64, proto_debug::PortStatus> m_lastPortStatus;
};

}  // namespace front
}  // namespace arp

#endif
