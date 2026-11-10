#ifndef ARP_SQL_DRIVER_IMPL_H
#define ARP_SQL_DRIVER_IMPL_H

#include "arp/db/arp_db_api.h"

/*
 * 三个驱动共用的 Qt SQL 实现。
 * driver_tag 只用于连接名。qt_driver 是本库内部的 Qt 插件名。
 * odbc_driver 非空时按 ODBC 组连接串；口令仍只用 open 传入的参数。
 */
ArpDbApi *arp_sql_driver_create(int requested_version,
                                const char *driver_tag,
                                const char *qt_driver,
                                const char *odbc_driver);

#endif
