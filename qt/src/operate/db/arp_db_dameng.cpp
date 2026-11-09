#include "sql_driver_impl.h"

#include <QtGlobal>

/* 达梦驱动。本库内部使用 QODBC。database 传入 ODBC 数据源名或连接串。 */
/* 口令只使用调用方传入的参数。主程序不链接本库。 */
extern "C" Q_DECL_EXPORT ArpDbApi *arp_db_create(int requested_version) {
    return arp_sql_driver_create(requested_version, "dameng", "QODBC");
}
