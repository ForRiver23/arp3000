/* Oracle 驱动模块。内部使用 Qt SQL 的 QOCI，不把本模块链进 arp_db。 */
#define ARP_DB_QT_DRIVER "QOCI"
#define ARP_DB_DRIVER_TAG "oracle"
#define ARP_DB_CONNECT_ODBC 0
#include "../qt_sql_driver_impl.inc"
