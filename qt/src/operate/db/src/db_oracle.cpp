#include "sql_driver_impl.h"

/*
 * Oracle 驱动。本库内部使用 QOCI，主程序不链接本库。
 * 显式调大预取行数与预取缓冲（1000 行 / 2 MiB），避免大表全量装载时按默认小批量频繁网络往返。
 */
extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    return arp_sql_driver_create(
        api_version, "oracle", "QOCI", 0,
        "OCI_ATTR_PREFETCH_ROWS=1000;OCI_ATTR_PREFETCH_MEMORY=2097152");
}
