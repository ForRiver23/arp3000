#include "sql_driver_impl.h"

/*
 * 达梦驱动。本库内部使用 QODBC。
 * database 含 '=' 时当作调用方给出的连接串；否则拼 DRIVER、SERVER、TCP_PORT、DATABASE。
 * 口令只来自 open 参数。主程序不链接本库。
 */
extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    return arp_sql_driver_create(api_version, "dameng", "QODBC", "DM8 ODBC DRIVER", 0);
}
