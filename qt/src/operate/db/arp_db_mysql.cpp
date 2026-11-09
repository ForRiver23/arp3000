#include "sql_driver_impl.h"

#include <QtGlobal>

/* MySQL 驱动。本库内部使用 QMYSQL，主程序不链接本库。 */
extern "C" Q_DECL_EXPORT ArpDbApi *arp_db_create(int requested_version) {
    return arp_sql_driver_create(requested_version, "mysql", "QMYSQL");
}
