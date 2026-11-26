#ifndef ARP_CONFIG_CONFIG_LOOKUP_H
#define ARP_CONFIG_CONFIG_LOOKUP_H

#include "arp/config/config_snapshot.h"
#include "arp/config/export.h"

#include <QList>
#include <QtGlobal>

namespace arp {
namespace config {

/*
 * 按主键查找。找不到返回空指针。
 * 主键对应的列：CFGSITE.SITEID、CFGBAY.BAYID、CFGEQUIP.EQUIPID、RTUNITINFO.UNITID、
 * RTANALOG.YCSIGNALID、RTDIGITAL.YXSIGNALID、RTCONTROL.CTRLSIGNALID、RTPOWER.YMSIGNALID、
 * CFGCOMMPORT.PORTID、CFGSECTION.SECTID。
 */
ARP_CONFIG_EXPORT const ConfigRow<arp::CFGSITE> *findSite(const ConfigSnapshot &snapshot,
                                                          qint64 siteId);
ARP_CONFIG_EXPORT const ConfigRow<arp::CFGBAY> *findBay(const ConfigSnapshot &snapshot,
                                                        qint64 bayId);
ARP_CONFIG_EXPORT const ConfigRow<arp::CFGEQUIP> *findEquip(const ConfigSnapshot &snapshot,
                                                            qint64 equipId);
ARP_CONFIG_EXPORT const ConfigRow<arp::RTUNITINFO> *findUnit(const ConfigSnapshot &snapshot,
                                                             qint64 unitId);
ARP_CONFIG_EXPORT const ConfigRow<arp::CFGUNITMODEL> *findUnitModel(const ConfigSnapshot &snapshot,
                                                                    qint64 unitModelId);
ARP_CONFIG_EXPORT const ConfigRow<arp::RTANALOG> *findAnalog(const ConfigSnapshot &snapshot,
                                                             qint64 ycSignalId);
ARP_CONFIG_EXPORT const ConfigRow<arp::RTDIGITAL> *findDigital(const ConfigSnapshot &snapshot,
                                                               qint64 yxSignalId);
ARP_CONFIG_EXPORT const ConfigRow<arp::RTCONTROL> *findControl(const ConfigSnapshot &snapshot,
                                                               qint64 ctrlSignalId);
ARP_CONFIG_EXPORT const ConfigRow<arp::RTPOWER> *findPower(const ConfigSnapshot &snapshot,
                                                           qint64 ymSignalId);
/* 遥设，主键 ARPSET.YSSIGNALID。 */
ARP_CONFIG_EXPORT const ConfigRow<arp::ARPSET> *findSetpoint(const ConfigSnapshot &snapshot,
                                                             qint64 ysSignalId);
ARP_CONFIG_EXPORT const ConfigRow<arp::acquire::CFGCOMMPORT> *findPort(
    const ConfigSnapshot &snapshot, qint64 portId);
ARP_CONFIG_EXPORT const ConfigRow<arp::acquire::CFGSECTION> *findSection(
    const ConfigSnapshot &snapshot, qint64 sectId);

/*
 * 系统运行参数的唯一入口：装载到 SYSINFOTABLE 的第一行，没有则返回空指针。
 * 遥控超时 OPERTIMEOUT 的单位是秒，库缺省 15。
 */
ARP_CONFIG_EXPORT const ConfigRow<arp::SYSINFOTABLE> *sysInfoOf(const ConfigSnapshot &snapshot);

/* 遥控超时秒数（SYSINFOTABLE.OPERTIMEOUT）。没有系统参数行时返回假。 */
ARP_CONFIG_EXPORT bool operateTimeoutSeconds(const ConfigSnapshot &snapshot, qint64 *seconds);

/*
 * 按上级取子集，结果保持快照里的顺序（主键升序）。
 * 层级：厂站 -> 间隔（CFGBAY.SITEID）-> 设备（CFGEQUIP.BAYID）；
 * 厂站 -> 装置（RTUNITINFO.SITEID）-> 四遥和遥脉（各表的 UNITID）。
 */
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::CFGBAY> *> baysOfSite(const ConfigSnapshot &snapshot,
                                                                   qint64 siteId);
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::CFGEQUIP> *> equipsOfBay(
    const ConfigSnapshot &snapshot, qint64 bayId);
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::RTUNITINFO> *> unitsOfSite(
    const ConfigSnapshot &snapshot, qint64 siteId);
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::RTANALOG> *> analogsOfUnit(
    const ConfigSnapshot &snapshot, qint64 unitId);
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::RTDIGITAL> *> digitalsOfUnit(
    const ConfigSnapshot &snapshot, qint64 unitId);
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::RTCONTROL> *> controlsOfUnit(
    const ConfigSnapshot &snapshot, qint64 unitId);
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::RTPOWER> *> powersOfUnit(
    const ConfigSnapshot &snapshot, qint64 unitId);
/* 装置下的遥设（ARPSET.UNITID）。 */
ARP_CONFIG_EXPORT QList<const ConfigRow<arp::ARPSET> *> setpointsOfUnit(
    const ConfigSnapshot &snapshot, qint64 unitId);

} // namespace config
} // namespace arp

#endif
