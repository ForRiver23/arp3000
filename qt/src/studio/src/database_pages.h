#ifndef ARP_STUDIO_DATABASE_PAGES_H
#define ARP_STUDIO_DATABASE_PAGES_H

#include "arp/studio/export.h"
#include "arp/studio/param_spec.h"

#include <QString>
#include <QStringList>
#include <QVector>

class QWidget;

namespace arp {
namespace studio {

class ConfigPage;
class StudioContext;
class StudioRegistry;
class StudioStore;

/*
 * 数据库组态的页面键：
 *   db.models               二次设备模板列表（装置型号、装置型号id、单元类型、装置厂家）
 *   db.model:<UNITMODELID>  二次设备模板（模板参数、按种类分页签的模板点表、导入导出）
 *   db.sys:<which>          系统参数的一页（system/server/client/relay/wf，wf
 * 含五防通讯与运行参数页签） db.network 网络配置总览（站控层设备，表里就地改，右键弹节点配置框）
 *   db.sites                厂站配置总览（厂站名称、类型、供电局名称在表里就地改）
 *   db.bays:<SITEID>        间隔配置总览（只列间隔本身参数，在表里就地改）
 *   db.units:<SITEID>       二次设备配置总览（该厂站全部装置，13 列核心参数，排序、筛选、通讯参数就地改、五遥信号导入、添加一次设备）
 *   db.unit:<UNITID>        装置（装置参数、五张点表与一次设备，unit_page.h）
 * 网络节点、厂站、间隔不各建页，都在总览表里改（用户 2026-11-25）。
 */
ARP_STUDIO_CORE_EXPORT void registerDatabasePages(StudioRegistry *registry);

/* 二次设备模板列表只列的列（原列名，按显示顺序）。 */
ARP_STUDIO_CORE_EXPORT QStringList modelListColumns();

/* 网络配置列表列的列（原列名，按显示顺序）。 */
ARP_STUDIO_CORE_EXPORT QStringList networkListColumns();

/* 二次设备配置总览表列的列（原列名，按显示顺序）。 */
ARP_STUDIO_CORE_EXPORT QStringList unitListColumns();

/* 二次设备配置总览里能就地改、Ctrl/Shift 多选后成批改的列（原列名）。所属间隔、逻辑节点、IED
 * 名、模板这类改了要连带别的表（点跟着移、节点内序号重排、MMS
 * 变量名换前缀）的列不在里面，在装置页里改。 */
ARP_STUDIO_CORE_EXPORT QStringList unitListEditableColumns();

/* 站控层设备（RTNODEINFO）的添加、编辑、删除对话框操作，供导航树右键菜单与网络配置页共用。 */
ARP_STUDIO_CORE_EXPORT bool addStationDevice(StudioContext *context, QWidget *parent, QString *newNodeId = nullptr);
ARP_STUDIO_CORE_EXPORT bool editStationDevice(StudioContext *context, const QString &nodeId, QWidget *parent);
ARP_STUDIO_CORE_EXPORT bool removeStationDevice(StudioContext *context, const QString &nodeId, QWidget *parent);
/* 删不了这台站控层设备的原因：它是逻辑节点（NODEALIAID）下的最后一台，而通讯组态还有板卡、端口、装置、调度或
 * 主机转发挂在这个逻辑节点下。能删时返回空。 */
ARP_STUDIO_CORE_EXPORT QString stationDeviceRemovalBlocker(const StudioStore *store, const QString &nodeId);

/* 新建一台装置的请求：名称、所属间隔（可空）、模板（可空）、是否马上按模板生成全部点（不生成时之后在
 * 装置页里按需「信号导入…」）。 */
struct NewUnitRequest {
    QString name;
    QString bayId;
    QString modelId;
    bool generate = true;
};

/* 在一个事务里建装置（CID 模板预填 IEDNAME 与网口参数），generate 时按模板生成带间隔名的点；created
 * 写生成的点数。 */
ARP_STUDIO_CORE_EXPORT bool createUnitRecord(StudioContext *context, const QString &siteId, const NewUnitRequest &request,
                      QString *newUnitId, int *created, QString *error);
/* 二次设备（RTUNITINFO）的新建与删除操作，供导航树右键菜单与二次设备配置总览页共用。 */
ARP_STUDIO_CORE_EXPORT bool createSiteUnit(StudioContext *context, const QString &siteId, const QString &bayId,
                    QWidget *parent, QString *newUnitId = nullptr);
ARP_STUDIO_CORE_EXPORT bool removeSiteUnit(StudioContext *context, const QString &unitId, QWidget *parent);
/* 厂站、间隔的新建（名称不能为空、不能重名，在对话框里就提示）与间隔的删除（下面还挂着装置、点或一次设备时
 * 弹窗列出，不删；能删时按名称确认）。导航树、厂站配置与间隔配置总览共用。 */
ARP_STUDIO_CORE_EXPORT bool createSite(StudioContext *context, QWidget *parent, QString *newSiteId = nullptr);
ARP_STUDIO_CORE_EXPORT bool createBay(StudioContext *context, const QString &siteId, QWidget *parent,
               QString *newBayId = nullptr);
ARP_STUDIO_CORE_EXPORT bool removeBay(StudioContext *context, const QString &bayId, QWidget *parent);
/* 节点、装置、间隔等在树上和页签上的名字：只写名称，名称为空才用编号。编号在导航树的悬停提示里。 */
ARP_STUDIO_CORE_EXPORT QString recordCaption(const StudioStore *store, const QString &table, const QString &key,
                      const QString &nameColumn);
/* 标准电压等级表（STDVOLTAGETYPE）下拉项，按解析出的千伏数值从高到低排序。 */
ARP_STUDIO_CORE_EXPORT QVector<ParamChoice> voltageTypeChoices(const StudioStore *store);

/* 新建装置时按模板生成点表；导入、导出及替换模板点表（支持 .txt 与 .icd/.cid/.scd）。页面和导航树的右键菜单共用。 */
ARP_STUDIO_CORE_EXPORT bool chooseSclTargetIed(QWidget *parent, const QString &path,
                                               QString *targetIedName, bool *canceled,
                                               QString *error);
ARP_STUDIO_CORE_EXPORT bool exportUnitModel(StudioContext *context, const QString &modelId, const QString &path,
                     QString *error);
ARP_STUDIO_CORE_EXPORT bool importUnitModel(StudioContext *context, const QString &path, QString *newModelId,
                     QString *error, const QString &targetIedName = QString());
ARP_STUDIO_CORE_EXPORT bool replaceUnitModelPointsFromFile(StudioContext *context, const QString &modelId,
                                    const QString &path, int *pointCount, QString *error,
                                    const QString &targetIedName = QString());

}  // namespace studio
}  // namespace arp

#endif
