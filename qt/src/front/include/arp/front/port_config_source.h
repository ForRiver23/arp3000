#ifndef ARP_FRONT_PORT_CONFIG_SOURCE_H
#define ARP_FRONT_PORT_CONFIG_SOURCE_H

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVector>

#include "arp/front/export.h"
#include "arp/front/port_config.h"

namespace arp {
namespace wf {
struct WfTables;
}

namespace front {

// 端口配置的来源：内存实现、读 front.ini 的实现、经 arp_config 读库的实现。
class ARP_FRONT_IO_EXPORT PortConfigSource {
public:
    virtual ~PortConfigSource() {}

    // 读出全部采集端口。失败时 error 给出原因。
    virtual bool load(QVector<PortConfig>* ports, QString* error) const = 0;

    // 采集端口和调度转发通道一次读出（前置进程用这个）。缺省只有采集端口、没有调度转发；
    // 读库的来源覆盖它，免得读两遍库。
    virtual bool loadChannels(QVector<PortConfig>* ports, QVector<PortConfig>* forwards,
                              QString* error) const
    {
        forwards->clear();
        return load(ports, error);
    }

    // 五防配置（调度转发下来的遥控要经五防，用户 2026-11-14 定）。读库的来源装出 WfTables 返回真；
    // 读不出返回假，error 给出原因，这时调度遥控一律按五防不可用处理。缺省（不读库的来源）返回假：
    // 这类来源也没有调度转发通道。
    virtual bool loadWfTables(wf::WfTables* tables, QString* error) const
    {
        Q_UNUSED(tables);
        *error = QStringLiteral("端口配置不是从数据库装载的，读不到五防配置");
        return false;
    }
    // 装配置用到的表（大写原名）：运行中按配置版本判断改了这些表时重装（arp/operate/config_watch.h）。
    // 缺省为空，表示这个来源不跟库的配置版本（内存、front.ini），不自动重装。
    virtual QStringList watchedTables() const
    {
        return QStringList();
    }
    // 仅影响五防/挂牌（不影响采集与转发端口配置）的表：若本次变更全部落在此集合内，
    // FrontRuntime 仅轻量化重装 WfTables，不重读全量点表、不停启任何通讯通道。
    virtual QStringList wfOnlyTables() const
    {
        return QStringList();
    }
    // 数据库配置文件路径（供调度遥控在受理前实时刷新在线挂牌）；非库来源返回空串。
    virtual QString databaseIniPath() const
    {
        return QString();
    }
};

}  // namespace front
}  // namespace arp

#endif
