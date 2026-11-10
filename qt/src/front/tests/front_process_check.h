#ifndef ARP_FRONT_FRONT_PROCESS_CHECK_H
#define ARP_FRONT_FRONT_PROCESS_CHECK_H

#include <QtCore/QDateTime>
#include <QtCore/QObject>
#include <QtCore/QProcess>
#include <QtCore/QString>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>

namespace arp {
namespace front {

class PeerServer;

// arp_front_process_check：前置进程端到端自检。
// 本进程起 arp_rtdbmng（临时实例名）和三个仿真对端：IEC 104 的 A、B 两侧各一个，Modbus TCP 一个。
// 再起 arp_front 子进程，用临时 front.ini 指向这些对端。本进程附着实时库，依次核对：
//   1. 总召后的遥测、遥信断面，以及 Modbus 轮询得到的遥信、遥测；
//   2. 对端自发的带时标变位进入 SOE 队列，时标与内容一致；
//   3. 断开工作侧（A 侧，若 A 为工作侧）后，数据经另一侧继续到达实时库。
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
    enum class Stage { WaitRtdb, WaitData, WaitSoe, WaitFailover, Done, Failed };

    bool attachRtdb();
    bool startPeers();
    bool writeConfig();
    void startFront();
    bool dataReady() const;
    void drainQueues();
    bool checkSoe();
    void chooseActiveSide();
    bool checkFailover();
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
};

}  // namespace front
}  // namespace arp

#endif
