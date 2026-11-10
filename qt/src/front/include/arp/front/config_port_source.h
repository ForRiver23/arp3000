#ifndef ARP_FRONT_CONFIG_PORT_SOURCE_H
#define ARP_FRONT_CONFIG_PORT_SOURCE_H

#include "arp/front/port_config_source.h"

namespace arp {
namespace front {

// 端口配置来自 arp_config 装载的配置快照（经 arp_db 读库）。
// 端口取 CFGCOMMPORT 的每一行；所属装置取 RTUNITINFO 里 PORTLOGICID 相同的第一行，
// 双网列和装置的公共地址也从那一行来；点与遥控取该装置下的 RTANALOG、RTDIGITAL、RTCONTROL。
// IEC 104 的点号用 POINTID，控制点用 CLOSEPOINTID；Modbus 的点号用 SEQINNODE，控制通道用 CLOSESEQINNODE。
class ConfigPortSource : public PortConfigSource {
public:
    // dbIniPath 是 arp_db 的配置文件（驱动、库名，不写口令；口令走环境变量）。
    explicit ConfigPortSource(const QString& dbIniPath);

    bool load(QVector<PortConfig>* ports, QString* error) const override;

private:
    QString m_dbIniPath;
};

}  // namespace front
}  // namespace arp

#endif
