#include "sql_driver_impl.h"

/*
 * SQLite 驱动，用于本地开发库。本库内部使用 QSQLITE，主程序不链接本库。
 * database 是库文件路径，不存在时由 SQLite 新建。host、user、password 可空，驱动不使用。
 */
extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    return arp_sql_driver_create(api_version, "sqlite", "QSQLITE", 0, 0);
}
