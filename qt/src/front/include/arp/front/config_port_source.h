#ifndef ARP_FRONT_CONFIG_PORT_SOURCE_H
#define ARP_FRONT_CONFIG_PORT_SOURCE_H

#include "arp/front/export.h"
#include "arp/front/port_config_source.h"

namespace arp {
namespace config {
struct ConfigSnapshot;
}
namespace db {
class Database;
}
namespace front {

// 端口配置来自 arp_config 装载的配置快照（经 arp_db 读库）。
// 采集端口取 CFGCOMMPORT 的每一行（调度通道挂接的端口除外）；所属装置取 RTUNITINFO 里 PORTLOGICID 相同的
// 第一行，双网列和装置的公共地址也从那一行来；点与遥控取该装置下的 RTANALOG、RTDIGITAL、RTCONTROL。
// IEC 104 的点号用 POINTID，控制点用 CLOSEPOINTID；Modbus 的点号用 SEQINNODE，控制通道用 CLOSESEQINNODE。
// 调度转发通道按 CFGDIAODU、CFGDIAODUSIG 装配，见 dispatch_forward_config.h。
// 设置 nodeAliaId > 0 时仅装载归属该通讯逻辑节点（NODEALIAID）的采集口、直连 61850 装置与调度转发通道。
class ARP_FRONT_IO_EXPORT ConfigPortSource : public PortConfigSource {
public:
    // dbIniPath 是 arp_db 的配置文件（驱动、库名，不写口令；口令走环境变量）。
    explicit ConfigPortSource(const QString& dbIniPath, qint64 nodeAliaId = 0);

    void setNodeAliaId(qint64 nodeAliaId);
    qint64 nodeAliaId() const;

    bool load(QVector<PortConfig>* ports, QString* error) const override;
    bool loadChannels(QVector<PortConfig>* ports, QVector<PortConfig>* forwards,
                      QString* error) const override;
    // 在已打开库与快照上按节点过滤装配端口与调度通道（供导出前置配置包复用，避免重复读库）。
    static bool buildChannelsFromSnapshot(db::Database& db, const config::ConfigSnapshot& snapshot,
                                          qint64 nodeAliaId, QVector<PortConfig>* ports,
                                          QVector<PortConfig>* forwards, QString* error);
    // 五防配置经 arp_wf 的 WfConfigLoader 从同一个库读。
    bool loadWfTables(wf::WfTables* tables, QString* error) const override;
    // 端口、装置、四遥点、调度转发、遥控超时（SYSINFOTABLE）、挂牌与五防的表。
    QStringList watchedTables() const override;
    QStringList wfOnlyTables() const override;
    QString databaseIniPath() const override;

private:
    QString m_dbIniPath;
    qint64 m_nodeAliaId;
};

}  // namespace front
}  // namespace arp

#endif
