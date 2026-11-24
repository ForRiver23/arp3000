#ifndef ARP_STUDIO_DATABASE_PAGES_H
#define ARP_STUDIO_DATABASE_PAGES_H

#include <QString>
#include <QStringList>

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
 *   db.sys:<which>          系统参数的一页（system/server/client/relay/wf，wf 含五防通讯与运行参数页签）
 *   db.network              网络配置（站控层设备列表，支持添加/编辑/删除）
 *   db.node:<NODEID>        网络配置里的一个站控层设备参数页
 *   db.site:<SITEID>        厂站（厂站参数、本站间隔、本站装置）
 *   db.bay:<BAYID>          间隔（间隔参数、间隔内装置、一次设备）
 *   db.unit:<UNITID>        装置（装置参数和五张点表）
 */
void registerDatabasePages(StudioRegistry *registry);

/* 二次设备模板列表只列的列（原列名，按显示顺序）。 */
QStringList modelListColumns();

/* 网络配置列表列的列（原列名，按显示顺序）。 */
QStringList networkListColumns();

/* 站控层设备（RTNODEINFO）的添加、编辑、删除对话框操作，供导航树右键菜单与网络配置页共用。 */
bool addStationDevice(StudioContext *context, QWidget *parent, QString *newNodeId = nullptr);
bool editStationDevice(StudioContext *context, const QString &nodeId, QWidget *parent);
bool removeStationDevice(StudioContext *context, const QString &nodeId, QWidget *parent);

/* 节点、装置、间隔等在树上和页签上的名字：只写名称，名称为空才用编号。编号在导航树的悬停提示里。 */
QString recordCaption(const StudioStore *store, const QString &table, const QString &key,
                      const QString &nameColumn);

/* 新建装置时按模板生成点表；导入导出模板。页面和导航树的右键菜单共用。 */
bool exportUnitModel(StudioContext *context, const QString &modelId, const QString &path,
                     QString *error);
bool importUnitModel(StudioContext *context, const QString &path, QString *newModelId,
                     QString *error);

}  // namespace studio
}  // namespace arp

#endif
