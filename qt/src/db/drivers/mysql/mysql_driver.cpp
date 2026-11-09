/* MySQL 驱动模块。内部使用 Qt SQL 的 QMYSQL，不把本模块链进 arp_db。 */
#define ARP_DB_QT_DRIVER "QMYSQL"
#define ARP_DB_DRIVER_TAG "mysql"
#define ARP_DB_CONNECT_ODBC 0
#include "../qt_sql_driver_impl.inc"
