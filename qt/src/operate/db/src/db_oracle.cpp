#include "sql_driver_impl.h"

/* Oracle 驱动。本库内部使用 QOCI，主程序不链接本库。 */
extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    return arp_sql_driver_create(api_version, "oracle", "QOCI", 0, 0);
}
