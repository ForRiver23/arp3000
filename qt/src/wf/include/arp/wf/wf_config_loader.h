#ifndef ARP_WF_WF_CONFIG_LOADER_H
#define ARP_WF_WF_CONFIG_LOADER_H

#include "arp/wf/export.h"

#include "arp/wf/wf_config.h"

#include <QString>

namespace arp {
namespace db {
class Database;
}

namespace wf {

// 从库里装五防配置（WfTables）。
//  - SYSINFOTABLE、CFGEQUIP、RTDIGITAL、RTCONTROL 经 arp_config 的 ConfigLoader 装；
//  - CFGWFSYSPARAM、CFGWFRULE、CFGWFRULEWARNINGTYPE、CFGWFDEFAULTOPERTERM、CFGWFEQUIPOPERTERM、
//    CFGWFLINKDEFINE、CFGWFTICKETTEMPLATEPARA、WFHOSTCFG 由本类按原列名读，NULL 读成 0 或空串。
// 失败时返回假，error 里有表名和原因，out 的内容不完整。
class ARP_WF_EXPORT WfConfigLoader {
public:
    bool load(db::Database &db, WfTables *out, QString *error) const;
};

}  // namespace wf
}  // namespace arp

#endif
