#ifndef ARP_STUDIO_BAY_ACTIONS_H
#define ARP_STUDIO_BAY_ACTIONS_H

#include "arp/studio/export.h"

#include "bay_dialogs.h"

#include <QString>
#include <QStringList>
#include <QVector>

class QWidget;

namespace arp {
namespace studio {

class StudioContext;
class StudioStore;

/*
 * 间隔配置总览里选中间隔的右键三项（对齐 NS3000
 * 间隔右键菜单：添加一次设备、五遥信号导入、间隔信号单元选择，用户 2026-11-25
 * 截图）。和新建装置一样直接写库、一个事务；库变了，总览和装置页跟着刷新。点表、
 * 一次设备之后在装置页里看、改。
 */

/* 添加一次设备：弹一次设备框，设备挂在 bayId
 * 下；关联装置从本间隔的装置里选，位置遥信、关联遥控从本间隔装置的点里选。 */
ARP_STUDIO_CORE_EXPORT bool addBayEquip(StudioContext *context, const QString &bayId, QWidget *parent);
/* 一次设备写进库：CFGEQUIP 一行（BAYID 是 bayId），连同位置遥信的 EQUIPID、LINKCTRLID 与遥控的
 * EQUIPID。 */
ARP_STUDIO_CORE_EXPORT bool insertBayEquip(StudioStore *store, const QString &bayId, const EquipEdit &edit, QString *newId,
                    QString *error);

/* 五遥信号导入：先选本间隔的一台装置，再按它的模板弹信号导入框，确定后点直接写库。 */
ARP_STUDIO_CORE_EXPORT bool importBaySignals(StudioContext *context, const QString &bayId, QWidget *parent);
/* 一台装置的信号导入框：「已导入」按库里这台装置的点算，导入名查同间隔重名。调用方负责删。 */
ARP_STUDIO_CORE_EXPORT SignalImportDialog *createBayImportDialog(StudioContext *context, const QString &bayId,
                                          const QString &unitId, QWidget *parent);
/* 导入的点写进库：重编主键，BAYID、UNITID 是 bayId、unitId；写完重算这台装置的 61850 关联与节点内
 * 序号。返回写了几个点，失败时 -1。 */
ARP_STUDIO_CORE_EXPORT int insertBaySignals(StudioStore *store, const QString &bayId, const QString &unitId,
                     const QVector<ImportedPoint> &points, QString *error);

/* 间隔信号单元选择：列出本站装置，勾上的归入这个间隔。 */
ARP_STUDIO_CORE_EXPORT bool chooseBayUnits(StudioContext *context, const QString &bayId, QWidget *parent);
/* 让间隔里的装置正好是
 * unitIds：新勾上的移进来，取消的移出（不属于间隔）；名下的点和关联到它的一次设备
 * 跟着移。一个事务。 */
ARP_STUDIO_CORE_EXPORT bool setBayUnits(StudioStore *store, const QString &bayId, const QStringList &unitIds,
                 QString *error);

/* 复制间隔（导航树右键「复制」后「粘贴」）：CFGBAY 一行照抄到 siteId 下，名称后加「副本」（重名时再加编号），
 * 五防闭锁遥信清成未配置（原来的遥信属于原间隔）。不带装置、点和一次设备。 */
ARP_STUDIO_CORE_EXPORT bool copyBay(StudioStore *store, const QString &bayId, const QString &siteId, QString *newId,
             QString *error);
/* 剪切后粘贴到别的厂站：间隔下还挂着装置、点或一次设备时不移（它们的厂站对不上），error 写原因；
 * 同一厂站里什么也不做。 */
ARP_STUDIO_CORE_EXPORT bool moveBayToSite(StudioStore *store, const QString &bayId, const QString &siteId,
                   QString *error);
/* 查找替换：siteId 下间隔名称里的 needle 全部换成 replacement，一个事务。返回改了几个，失败时 -1。 */
ARP_STUDIO_CORE_EXPORT int replaceBayNames(StudioStore *store, const QString &siteId, const QString &needle,
                    const QString &replacement, QString *error);

}  // namespace studio
}  // namespace arp

#endif
