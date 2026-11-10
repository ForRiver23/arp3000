#ifndef ARP_CONFIG_CONFIG_SNAPSHOT_H
#define ARP_CONFIG_CONFIG_SNAPSHOT_H

#include "arp/config/config_row.h"

#include "front_tables.h"
#include "history_tables.h"
#include "primary_equipment.h"
#include "signal_calc.h"
#include "unit_device.h"

#include <QList>

namespace arp {
namespace config {

/*
 * 一次装载的全部配置。每张表的行按主键升序。
 * 查找和子集函数返回的指针指向这里的行，快照销毁后失效。
 */
struct ConfigSnapshot {
    QList<ConfigRow<arp::CFGSITE>> sites;
    QList<ConfigRow<arp::CFGBAY>> bays;
    QList<ConfigRow<arp::CFGEQUIP>> equips;
    QList<ConfigRow<arp::RTUNITINFO>> units;
    QList<ConfigRow<arp::RTANALOG>> analogs;
    QList<ConfigRow<arp::RTDIGITAL>> digitals;
    QList<ConfigRow<arp::RTCONTROL>> controls;
    QList<ConfigRow<arp::RTPOWER>> powers;
    QList<ConfigRow<arp::acquire::CFGCOMMPORT>> ports;
    QList<ConfigRow<arp::acquire::CFGSECTION>> sections;
    QList<ConfigRow<arp::acquire::HTDAYSTORE>> dayStores;
};

} // namespace config
} // namespace arp

#endif
