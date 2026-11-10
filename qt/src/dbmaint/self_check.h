#ifndef ARP_DBMAINT_SELF_CHECK_H
#define ARP_DBMAINT_SELF_CHECK_H

#include <QString>

namespace arp {
namespace dbmaint {

int runSelfCheck();
/* 经 arp_db_sqlite 驱动在临时库上跑维护流程。driverPath 是驱动动态库，schemaPath 是 01_schema.sql。 */
int runSqliteSelfCheck(const QString &driverPath, const QString &schemaPath);

} // namespace dbmaint
} // namespace arp

#endif
