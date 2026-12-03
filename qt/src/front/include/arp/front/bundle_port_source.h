#ifndef ARP_FRONT_BUNDLE_PORT_SOURCE_H
#define ARP_FRONT_BUNDLE_PORT_SOURCE_H

#include "arp/front/export.h"
#include "arp/front/port_config_source.h"

namespace arp {
namespace front {

// 无数据库的前置端口配置来源：直接从本地 .arpfep 压缩配置包（经 SHA-256 校验）装载采集端口、
// 调度转发通道与五防配置表，并可叠加本机 front.ini 键（如串口设备名 DEVICENAME）。
// 供前置分离部署模式下 arp_front --fep-bundle 使用，前置机零数据库依赖。
class ARP_FRONT_IO_EXPORT BundlePortSource : public PortConfigSource {
public:
    explicit BundlePortSource(const QString& bundlePath);

    QString bundlePath() const;

    bool load(QVector<PortConfig>* ports, QString* error) const override;
    bool loadChannels(QVector<PortConfig>* ports, QVector<PortConfig>* forwards,
                      QString* error) const override;
    bool loadWfTables(wf::WfTables* tables, QString* error) const override;

private:
    QString m_bundlePath;
};

}  // namespace front
}  // namespace arp

#endif  // ARP_FRONT_BUNDLE_PORT_SOURCE_H
