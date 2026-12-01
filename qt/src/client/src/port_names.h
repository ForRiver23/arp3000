#ifndef ARP_CLIENT_PORT_NAMES_H
#define ARP_CLIENT_PORT_NAMES_H

#include <QString>

namespace arp {
namespace db {
class Database;
}
namespace proto_page {
class PortTable;
}

/*
 * 报文监视的端口：从配置库读组态里的通讯口，名字和挂法同组态工具的通讯组态树（通讯节点 → 板卡 →
 * 通讯口，「COM1 · IEC 103 · 采集」），按端口编号放进端口表。读 CFGCOMMPORT、CFGSECTION、
 * RTNODEINFO、PROTOCOLS；没挂通讯口的 61850 装置（前置给它编 -(UNITID + 1) 的通道）读 RTUNITINFO、
 * CFGUNITMODEL，写装置名。规约编号在 PROTOCOLS 里查不到时同组态树写「未选规约」。端口的通断和
 * 累计计数不在配置库里，由前置经监视通道报来，这里不填。
 */
bool loadPortNames(db::Database *db, proto_page::PortTable *table, QString *error);

}  // namespace arp

#endif
