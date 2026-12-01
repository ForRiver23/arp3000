#ifndef ARP_FRONT_CONTROL_DISPATCHER_H
#define ARP_FRONT_CONTROL_DISPATCHER_H

#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVector>

namespace arp {
namespace front {

class PortChannel;

// 遥控下行：定时取实时库的遥控下行队列（scada 把通过状态机的选择、执行、撤销写在这里，记录同 RTCONTROL
// 的命令），按遥控信号号找到绑定的端口通道，交给它下发。操作员请求所在的命令队列归 scada 取，这里不碰。
// 找不到绑定的遥控写日志并丢弃。各端口的操作结果由 controlFinished 汇总成日志。
class ControlDispatcher : public QObject {
    Q_OBJECT
public:
    static const int kDefaultPollMs = 50;

    ControlDispatcher(rtdb::RtdbMng* db, QObject* parent = nullptr);
    virtual ~ControlDispatcher();

    // 登记一个端口通道。通道的遥控结果会汇总到日志。
    void addChannel(PortChannel* channel);
    // 运行中重装配置时停掉的端口：不再往它派遥控。
    void removeChannel(PortChannel* channel);
    void start();
    void stop();

    // 已经交给端口通道的遥控条数。
    int dispatchedCount() const;

private slots:
    void onPoll();
    void onControlFinished(qint64 ctrlSignalId, int controlStep, int result);

private:
    void dispatch(const rtdb::CommandValue& command);
    void rebuildControlIndex();

    rtdb::RtdbMng* m_db;
    QVector<PortChannel*> m_channels;
    QHash<qint64, PortChannel*> m_controlChannels;
    QTimer m_timer;
    int m_dispatched;
};

}  // namespace front
}  // namespace arp

#endif
