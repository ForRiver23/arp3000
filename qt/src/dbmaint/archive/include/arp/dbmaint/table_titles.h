#ifndef ARP_DBMAINT_TABLE_TITLES_H
#define ARP_DBMAINT_TABLE_TITLES_H

#include "arp/dbmaint/archive_export.h"

/*
 * 界面上用的业务名称：表按业务分成类别（每张表属于且只属于一个类别），常用的表另有自己的名称。
 * 界面只写这些名称，不写表名（CLAUDE.md「界面只写给运行和维护人员看的话」）。
 * 名称是 tr 源串，上下文 arp::dbmaint::TableTitles。
 */

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace dbmaint {

struct TableCategory {
    QString title;
    QStringList tables;
    bool history = false;  // 历史与日志的类别
};

/* 全部类别，配置在前、历史与日志在后；合起来正好是表目录里的 139 张表。 */
ARP_DBMAINT_ARCHIVE_EXPORT QList<TableCategory> tableCategories();
/* 表的业务名称：常用的表有自己的名称，其余用所属类别的名称。 */
ARP_DBMAINT_ARCHIVE_EXPORT QString tableTitle(const QString &table);
/* 有自己名称的配置表（单表表格文件的导入导出只列这些），按类别顺序。 */
ARP_DBMAINT_ARCHIVE_EXPORT QStringList titledConfigTables();

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_TABLE_TITLES_H
