#ifndef ARP_FRONT_FRONT_RUNTIME_H
#define ARP_FRONT_FRONT_RUNTIME_H

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVector>

#include <memory>
#include <vector>

#include "arp/front/export.h"
#include "arp/front/control_audit_log.h"
#include "arp/front/port_config_source.h"

class QTimer;

namespace arp {
namespace db {
class Database;
}
namespace operate {
class ConfigWatch;
}
namespace wf {
struct WfTables;
}
namespace front {

class ControlDispatcher;
class DispatchWf;
class FrontMonitor;
class Iec104ForwardChannel;
class PortChannel;
class RtdbSink;

// 前置进程的运行体：附着共享实时库，读端口配置，为每个能驱动的端口建通道并启动；
// 再为每个调度通道建调度转发通道（IEC 104 子站），各采集通道的遥控结果接到它，调度遥控才能拿到设备结果。
// 有调度转发通道时按库里的五防配置装好五防入口（arp_wf），调度遥控写命令前先经它校验。
// 各端口通道的收发接到报文监视通道（proto_debug::monitorChannelName(实例名)），报文监视页按同一
// 实例名订阅。监视通道打不开只写日志，前置照常运行。
// 只装配，不做协议细节；协议细节在各端口通道里。
// 运行期间每秒往实时库段头写一次现场数据心跳（RtdbMng::beatData）：前置停了、崩了，人机看心跳停了
// 就按实时数据中断显示，不把停住的值当现场值。
// 运行中重装配置（按端口）：跟库的配置版本时（watchConfiguration），每秒随心跳看实时库段头，改到前置
// 用的表就重读配置，只停、重建改了的端口（点先置无效、再按新配置重绑），删掉的端口停掉，新加的起来，
// 没改的端口链路不断；调度转发通道同样按 CFGHOST.ID（hostId）比较，五防配置重新读。
class ARP_FRONT_IO_EXPORT FrontRuntime : public QObject {
    Q_OBJECT
public:
    explicit FrontRuntime(QObject* parent = nullptr);
    virtual ~FrontRuntime();

    // 附着实时库实例 instanceName，读配置，启动各端口。附着失败或配置读不出时返回 false。
    // source 要活到 stop 以后：运行中重装还要从它重读。
    bool start(const QString& instanceName, const PortConfigSource& source, QString* error);
    void stop();
    // 双机冗余保护模式：为真时仅当段头有效角色为 Master 且租约未过期才激活外设与调度通道，
    // 未定角色或租约过期一律保持热备待命（fail-safe）。
    void setRedundantMode(bool enabled);
    bool redundantMode() const;
    // 控制类原始报文不可变落盘审计目录；为空时停用。
    void setAuditLogDir(const QString& directory);
    QString auditLogDir() const;
    // 多前置共享同一实时库实例时开启：仅消费属于本前置端口集合的遥控下行命令。
    void setFilterOwnedTargets(bool enabled);
    bool filterOwnedTargets() const;

    // 跟库的配置版本（给了 --db 时调）：dbIniPath 是 arp_db 的配置文件，查两个版本之间改了哪些表用。
    // 来源不跟库（watchedTables 为空）或连不上库时返回 false，这时不自动重装。
    bool watchConfiguration(const QString& dbIniPath, QString* error);
    // 无库前置包热重载模式（给了 --fep-bundle 时调）：监听本机实时库段头 configStamp 变更，
    // 当手工下发或回滚新配置包后自动按端口差异热重载，不连接任何数据库。
    void watchBundleConfiguration();
    // 段头的配置版本变了、改到前置用的表时按端口重装；重装了返回 true。
    bool pollConfiguration();
    // 后台线程装载版本变更（onBeat 周期调用，避免读库阻塞通讯事件循环）：启动了后台装载或完成轻量切换时返回 true。
    bool pollConfigurationAsync();
    // 后台配置装载线程是否正在运行。
    bool isConfigReloading() const;
    // 按端口重装（见类说明）。配置读不出时不动正在运行的端口，返回 false。summary 写做了什么。
    bool reload(QString* summary, QString* error);

    int channelCount() const;
    // 端口号对应的采集通道，没有时为空。
    PortChannel* channel(qint64 portId) const;
    // 运行中重装做过几次。
    int configReloads() const;
    // 已启动的调度转发通道。
    const QVector<Iec104ForwardChannel*>& forwardChannels() const;
    // 当前是否处于激活态（主机或单机/未定角色时为真，备机待命时为假）。
    bool isActive() const;
    // 读取实时库段头节点角色并按需切入激活/待命；激活状态变化返回 true。
    bool pollNodeRole();

private slots:
    void onBeat();
    void onRoleTick();
    void onAsyncReloadFinished();

private:
    int currentEffectiveRole() const;
    bool shouldActivate(int effectiveRole) const;
    void activateChannels(bool preserveHotImage = false);
    void deactivateChannels(bool invalidateOnStop = true);
    bool startChannel(const PortConfig& config, bool preserveHotImage = false);
    void stopChannel(PortChannel* channel, bool invalidateOnStop = true);
    bool startForward(const PortConfig& config);
    void stopForward(Iec104ForwardChannel* forward);
    // 有调度转发通道时按库里的五防配置装五防入口；重装时换一个新的给全部转发通道。
    void loadWf(const QVector<PortConfig>& forwards);
    void applyWfTables(const QVector<PortConfig>& forwards, const wf::WfTables& tables, bool ok,
                       const QString& wfError);
    void stopAsyncReload();
    QString reloadPorts(const QVector<PortConfig>& ports);
    QString reloadForwards(const QVector<PortConfig>& forwards);

    RtdbSink* m_sink;
    ControlDispatcher* m_dispatcher;
    FrontMonitor* m_monitor;
    QVector<PortChannel*> m_channels;
    QVector<Iec104ForwardChannel*> m_forwards;
    std::unique_ptr<DispatchWf> m_wf;
    QTimer* m_beat;
    QTimer* m_roleTimer;
    int m_nodeRole;
    bool m_redundant;
    bool m_active;
    bool m_started;
    // 换下来的五防入口：转发通道里可能还有没回结果的校验，留到前置退出再释放。
    std::vector<std::unique_ptr<DispatchWf> > m_retiredWf;
    const PortConfigSource* m_source;
    // 正在用的配置（起不来的端口也在里面，配置没改时重装会再试）。
    QVector<PortConfig> m_ports;
    QVector<PortConfig> m_forwardConfigs;
    std::unique_ptr<db::Database> m_watchDb;
    std::unique_ptr<operate::ConfigWatch> m_watch;
    int m_reloads;
    struct AsyncReloadState;
    std::unique_ptr<AsyncReloadState> m_asyncReload;
    ControlAuditLog m_auditLog;
    bool m_filterOwnedTargets;
    bool m_watchBundle;
    quint32 m_bundleGeneration;
};

}  // namespace front
}  // namespace arp

#endif
