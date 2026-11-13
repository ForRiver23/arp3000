#ifndef ARP_FRONT_INI_PORT_CONFIG_SOURCE_H
#define ARP_FRONT_INI_PORT_CONFIG_SOURCE_H

#include "arp/front/port_config_source.h"

namespace arp {
namespace front {

// 读本机配置文件 front.ini（QSettings 的 ini 格式）。
// 每个端口一段，段名 CFGCOMMPORT.<PORTID>，键名与 CFGCOMMPORT、RTUNITINFO 的列名相同（大写）。
// 本机独有的键：DEVICENAME（串口设备名）、COMMONADDRESS（IEC 104 公共地址）、
// SLAVEADDRESS（Modbus 从站），IEC 104 的 ISOLATION、GIPERIOD、CIPERIOD、CSPERIOD、QCC、
// CP56TIMEBASE、ONEWAYTIMEOUT（见 README）。点的绑定写成 YX.<点号>=<YXSIGNALID> 和 YC.<点号>=<YCSIGNALID>。
// 仓库只提交 front.ini.example，真实地址和设备名只写在本机的 front.ini。
class IniPortConfigSource : public PortConfigSource {
public:
    explicit IniPortConfigSource(const QString& path);

    bool load(QVector<PortConfig>* ports, QString* error) const override;

private:
    QString m_path;
};

// 端口配置从数据库装载时，表里没有的本机键（IEC 104 的隔离方式、周期、时基）仍从 front.ini 的同名段
// [CFGCOMMPORT.<PORTID>] 读出叠加。ini 不存在或没有该段时保持缺省。
class LocalKeyOverlaySource : public PortConfigSource {
public:
    LocalKeyOverlaySource(const PortConfigSource& inner, const QString& iniPath);
    bool load(QVector<PortConfig>* ports, QString* error) const override;

private:
    const PortConfigSource& m_inner;
    QString m_iniPath;
};

}  // namespace front
}  // namespace arp

#endif
