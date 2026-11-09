/*
 * 达梦驱动模块。内部使用 Qt SQL 的 QODBC。
 * 连接参数来自 open：host、port、database、user、password。
 * database 含 '=' 时当作调用方给出的 ODBC 连接串；否则拼 DRIVER/SERVER/TCP_PORT/DATABASE。
 * 口令只来自 open 参数，源码不写口令值。
 */
#define ARP_DB_QT_DRIVER "QODBC"
#define ARP_DB_DRIVER_TAG "dameng"
#define ARP_DB_CONNECT_ODBC 1
#define ARP_DB_ODBC_DRIVER "DM8 ODBC DRIVER"
#include "../qt_sql_driver_impl.inc"
