/*
 * 自检专用的「旧驱动」：内部与 arp_db_sqlite 相同，但只认到 ABI 版本 2，
 * 对 arp_db_create(3) 返回空指针，就像加事务接口之前编出来的驱动。
 *
 * 环境变量 ARP_DB_LEGACY_MODE=broken3 时改为对版本 3 也返回表，但版本 3 的函数指针为空，
 * 用来核对主程序拒绝「声称版本 3 却缺函数」的驱动。
 */

#include "sql_driver_impl.h"

#include <cstdlib>
#include <cstring>

extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    if (api_version == ARP_DB_API_VERSION_3) {
        const char *mode = std::getenv("ARP_DB_LEGACY_MODE");
        if (mode == nullptr || std::strcmp(mode, "broken3") != 0) {
            return nullptr;
        }
        /* 按版本 2 建表：版本 3 的四个函数指针为空。 */
        return arp_sql_driver_create(ARP_DB_API_VERSION_2, "legacy", "QSQLITE", nullptr, nullptr);
    }
    return arp_sql_driver_create(api_version, "legacy", "QSQLITE", nullptr, nullptr);
}
