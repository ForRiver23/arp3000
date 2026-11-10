#ifndef ARP_STUDIO_DB_SELF_CHECK_H
#define ARP_STUDIO_DB_SELF_CHECK_H

#include <QString>

/* 经 arp_db_sqlite 在临时库上跑 StudioStore 的接库、读回、增删改。driverPath 是驱动动态库，schemaPath 是 01_schema.sql。 */
namespace arp {
namespace studio {

int runStudioDbSelfCheck(const QString& driverPath, const QString& schemaPath);


}  // namespace studio
}  // namespace arp

#endif
