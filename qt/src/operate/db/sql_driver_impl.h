#ifndef ARP_SQL_DRIVER_IMPL_H
#define ARP_SQL_DRIVER_IMPL_H

#include "arp_db_api.h"

/* 三个驱动共用的 Qt SQL 实现。logical_driver 是 ini 里的 driver，qt_driver 是本库内部的 Qt 插件名。 */
ArpDbApi *arp_sql_driver_create(int requested_version, const char *logical_driver, const char *qt_driver);

#endif
