#ifndef ARP_FRONT_CONTROL_DISPATCHER_H
#define ARP_FRONT_CONTROL_DISPATCHER_H

#include "arp/front/export.h"
#include "arp/front/port_config.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVector>

#include <vector>

namespace arp {
namespace front {

class PortChannel;

// 遥控与自动遥调下行分发：
//   - Lane M（kQueueControlDown，每 50ms 轮询）：消费 scada 通过状态机的选择、执行、撤销与直控命令，
//     按 (targetKind, id) 派发至绑定端口通道的 ControlScheduler；
//   - Lane A（布局 18 自动遥调邮箱，每 20ms 看门铃 autoSetpointSeq 无锁泵送）：仅在门铃推进时扫描
//     本前置可自动调目标的缓存槽号，投递给目标端口通道的 Lane A 覆写通道，回执只写邮箱响应半区。
class ARP_FRONT_IO_EXPORT ControlDispatcher : public QObject {
    Q_OBJECT
public:
    static const int kDefaultPollMs = 50;
    static const int kAutoPollMs = 20;

    ControlDispatcher(rtdb::RtdbMng* db, QObject* parent = nullptr);
    virtual ~ControlDispatcher();

    // 多前置共享同一实时库实例时开启：仅出队属于本前置端口集合的遥控下行命令（popControlDownForTargets）。
    // 缺省关闭（单前置模式）：未绑定端口的命令立即回写 Rejected，避免 scada 干等超时。
    void setFilterOwnedTargets(bool enabled);
    bool filterOwnedTargets() const;

    // 登记一个端口通道。通道的遥控结果会汇总到日志。
    void addChannel(PortChannel* channel);
    // 运行中重装配置时停掉的端口：不再往它派遥控。
    void removeChannel(PortChannel* channel);
    void start();
    void stop();

    // 已经交给端口通道的 Lane M 遥控条数。
    int dispatchedCount() const;
    // 已经从自动遥调邮箱投递给端口通道的 Lane A 条数。
    int autoOfferedCount() const;

private slots:
    void onPoll();
    void onAutoPoll();
    void onControlFinished(qint64 ctrlSignalId, int controlStep, int result);

private:
    struct AutoTargetEntry {
        ControlKey key;
        PortChannel* channel;
        int slotIndex;
        quint64 lastOfferedReqSeq;

        AutoTargetEntry()
            : key(), channel(nullptr), slotIndex(-1), lastOfferedReqSeq(0)
        {
        }
    };

    bool popNextControlDown(rtdb::CommandValue* out);
    void dispatch(const rtdb::CommandValue& command);
    void rebuildControlIndex();

    rtdb::RtdbMng* m_db;
    QVector<PortChannel*> m_channels;
    QHash<ControlKey, PortChannel*> m_controlChannels;
    std::vector<rtdb::ControlTargetKey> m_sortedTargets;
    QVector<AutoTargetEntry> m_autoTargets;
    QTimer m_timer;
    QTimer m_autoTimer;
    bool m_filterOwnedTargets;
    bool m_autoSeqSeeded;
    quint32 m_lastAutoSeq;
    int m_dispatched;
    int m_autoOffered;
};

}  // namespace front
}  // namespace arp

#endif
