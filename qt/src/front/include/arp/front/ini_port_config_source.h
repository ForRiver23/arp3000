#ifndef ARP_FRONT_INI_PORT_CONFIG_SOURCE_H
#define ARP_FRONT_INI_PORT_CONFIG_SOURCE_H

#include "arp/front/export.h"
#include "arp/front/port_config_source.h"

#include <QtCore/QHash>

namespace arp {
namespace front {

// IEC 104 等规约参数的键（ISOLATION、GIPERIOD、CIPERIOD、CSPERIOD、QCC、CP56TIMEBASE、ONEWAYTIMEOUT）：
// keys 里有的才覆盖 options，没有的保持原值。库里端口保留信息列（RESINFO）和本机 front.ini 都走这里，
// 先库后 ini，所以 ini 的同名键优先。取值不认识时按缺省，不报错。
ARP_FRONT_IO_EXPORT void applyIec104Keys(const QHash<QString, QString>& keys, Iec104Options* options);

// Modbus 端口的应答超时、重发次数、默认解析类型、字节序、帧间隔与对时周期键：
// RESPONSETIMEOUT、RETRYCOUNT、MODBUSDIFC、MODBUSAIFC、MODBUSAITYPE、MODBUSWORDSWAP、
// MODBUSBYTEORDER、MODBUSBLOCKREAD、FRAMEINTV、CSPERIOD。只对 Modbus 端口生效。
ARP_FRONT_IO_EXPORT void applyModbusTimeoutKeys(const QHash<QString, QString>& keys, PortConfig* config);

// 将一台装置（unitId 为 0 时匹配未关联装置的绑定）的 ModbusUnitModel 规则绑定到端口配置的控制列表与装置列表。
ARP_FRONT_IO_EXPORT void bindModbusUnitModel(qint64 unitId, int slaveAddress, const protocol::ModbusUnitModel& model,
                         PortConfig* config);

// 端口级控制调度与 ARPSET 默认参数键（CTRLBURST、POLLGUARDMS、MANUALHOLDMS、CTRLQUEUE、
// SETPOINTTYPE、SETPOINTSBO）：先端口 RESINFO 后本机 front.ini，后覆盖前。
ARP_FRONT_IO_EXPORT void applyControlSchedulerKeys(const QHash<QString, QString>& keys, PortConfig* config);

// IEC 61850 扩展键（ARCBNO、BRCBNO、ENTRYIDDIR、KEEPALIVEMS、REQUESTTIMEOUTMS、RCBSILENTMS）：
// 先模板/装置/端口 RESINFO 后本机 front.ini，后覆盖前。
ARP_FRONT_IO_EXPORT void applyIec61850Keys(const QHash<QString, QString>& keys, Iec61850UnitConfig* config);

// 对上转发通道的扩展键（IEC 104 键、SBFLAG、COMMONADDRESS、PARANETPORT、PARANETADDR、
// YXADDRBASE、YCADDRBASE、YMADDRBASE、YKADDRBASE）：keys 里有的才覆盖 config，没有的保持原值。
// CFGHOST.RESINFO 与本机 front.ini [CFGHOST.<ID>] 都走这里，后覆盖前而不重复叠加基数。
ARP_FRONT_IO_EXPORT void applyForwardKeys(const QHash<QString, QString>& keys, PortConfig* config);

// 读本机配置文件 front.ini（QSettings 的 ini 格式）。
// 每个端口一段，段名 CFGCOMMPORT.<PORTID>，键名与 CFGCOMMPORT、RTUNITINFO 的列名相同（大写）。
// 本机独有的键：DEVICENAME（串口设备名）、COMMONADDRESS（IEC 104 公共地址）、
// SLAVEADDRESS（Modbus 从站），IEC 104 的 ISOLATION、GIPERIOD、CIPERIOD、CSPERIOD、QCC、
// CP56TIMEBASE、ONEWAYTIMEOUT（见 README）。点的绑定写成 YX.<点号>=<YXSIGNALID> 和 YC.<点号>=<YCSIGNALID>。
// 仓库只提交 front.ini.example，真实地址和设备名只写在本机的 front.ini。
class ARP_FRONT_IO_EXPORT IniPortConfigSource : public PortConfigSource {
public:
    explicit IniPortConfigSource(const QString& path);

    bool load(QVector<PortConfig>* ports, QString* error) const override;

private:
    QString m_path;
};

// 端口配置从数据库装载时，表里没有的本机键（IEC 104 的隔离方式、周期、时基）仍从 front.ini 的同名段
// [CFGCOMMPORT.<PORTID>] 读出叠加。对上转发通道的本机键在 [CFGHOST.<ID>] 段：
// SBFLAG（人工置数是否带置数标识，1 带、0 不带，缺省 1）、IEC 104 的 ISOLATION 等同名键，
// 以及覆盖库里取值的 COMMONADDRESS、PARANETPORT、PARANETADDR 和信息体地址基数
// YXADDRBASE、YCADDRBASE、YMADDRBASE、YKADDRBASE（信息体地址 = 基数 + DDSEQID，缺省 0），见 README。
// ini 不存在或没有该段时保持缺省。
class ARP_FRONT_IO_EXPORT LocalKeyOverlaySource : public PortConfigSource {
public:
    LocalKeyOverlaySource(const PortConfigSource& inner, const QString& iniPath);
    bool load(QVector<PortConfig>* ports, QString* error) const override;
    bool loadChannels(QVector<PortConfig>* ports, QVector<PortConfig>* forwards,
                      QString* error) const override;
    // 五防配置不在本机键里，原样交给内层来源。
    bool loadWfTables(wf::WfTables* tables, QString* error) const override;
    // 本机键不跟库的版本；跟着内层来源。
    QStringList watchedTables() const override;
    QStringList wfOnlyTables() const override;
    QString databaseIniPath() const override;

private:
    const PortConfigSource& m_inner;
    QString m_iniPath;
};

}  // namespace front
}  // namespace arp

#endif
