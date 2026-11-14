#ifndef ARP_CONFIG_CONFIG_SNAPSHOT_H
#define ARP_CONFIG_CONFIG_SNAPSHOT_H

#include "arp/config/config_row.h"

#include "arp/acquire/front_tables.h"
#include "arp/acquire/history_tables.h"
#include "sysinfo_types.h"
#include "arp/model/primary_equipment.h"
#include "arp/model/signal_calc.h"
#include "arp/model/unit_device.h"
#include "arp/acquire/dispatch_tables.h"
#include "picture_types.h"
#include "sign_types.h"
#include "arp/symbols/symbol_tables.h"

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
    /* 遥设（ARPSET）。按主键 YSSIGNALID 升序。 */
    QList<ConfigRow<arp::ARPSET>> setpoints;
    QList<ConfigRow<arp::acquire::CFGCOMMPORT>> ports;
    QList<ConfigRow<arp::acquire::CFGSECTION>> sections;
    QList<ConfigRow<arp::acquire::HTDAYSTORE>> dayStores;
    /* 系统运行参数，单行（ID 为主键）。前置和 scada 的遥控超时都读这里的 OPERTIMEOUT。 */
    QList<ConfigRow<arp::SYSINFOTABLE>> sysInfo;
    /* 运行决策用的表：画面文件（内容按字节装载）、图元文件、符号组、符号组策略、当前挂牌。 */
    QList<ConfigRow<arp::PICFILEINFO>> pictures;
    QList<ConfigRow<arp::SYMBOLFILEINFO>> symbolFiles;
    QList<ConfigRow<arp::SYMBOLGRPINFO>> symbolGroups;
    QList<ConfigRow<arp::SYMBOLGRPPOLICYINFO>> symbolPolicies;
    QList<ConfigRow<arp::SIGNDATA>> signs;
    /* 调度转发：调度通道（CFGDIAODU）和转发信号（CFGDIAODUSIG）。 */
    QList<ConfigRow<arp::acquire::CFGDIAODU>> dispatches;
    QList<ConfigRow<arp::acquire::CFGDIAODUSIG>> dispatchSignals;
    /* 遥测调度范围（YCDDSCOPEMODEL）：遥测属性名到调度满度值。 */
    QList<ConfigRow<arp::acquire::YCDDSCOPEMODEL>> dispatchScopeModels;
};

} // namespace config
} // namespace arp

#endif
