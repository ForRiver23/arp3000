#ifndef ARP_ACQUIRE_TABLES_H
#define ARP_ACQUIRE_TABLES_H

// 采集侧表结构。一张表一个结构体，成员名与列名一致。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 标识、计数和标志用 qint64；系数、限值、故障量和日统计量用 double。
// 时间用 QDateTime，文本用 QString，二进制用 QByteArray。
// 成员只对应本表列。注释不写凭据、地址字面量或具体厂站名称。

#include "arp/acquire/front_tables.h"
#include "arp/acquire/iec61850_tables.h"
#include "arp/acquire/dispatch_tables.h"
#include "arp/acquire/history_tables.h"

#endif
