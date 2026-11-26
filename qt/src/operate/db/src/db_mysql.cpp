#include "sql_driver_impl.h"

/*
 * MySQL 驱动。本库内部使用 QMYSQL，主程序不链接本库。
 * CLIENT_FOUND_ROWS：UPDATE 的受影响行数按匹配条件的行数计，新值与旧值相同的行也算，
 * 与 Oracle、达梦、SQLite 一致（MySQL 缺省只算值真正变了的行）。
 * 连接与读写超时统一限制为 5 秒，避免库机掉电或 TCP 半开连接导致主备/前置/SCADA 长时间卡死。
 * 事务要求表引擎是 InnoDB，建库脚本 mysql/01_schema.sql 已是 InnoDB。
 */
extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    return arp_sql_driver_create(
        api_version, "mysql", "QMYSQL", 0,
        "CLIENT_FOUND_ROWS;MYSQL_OPT_CONNECT_TIMEOUT=5;MYSQL_OPT_READ_TIMEOUT=5;"
        "MYSQL_OPT_WRITE_TIMEOUT=5");
}
