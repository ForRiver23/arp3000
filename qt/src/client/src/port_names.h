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
 * 报文监视的端口名：从配置库读 CFGCOMMPORT（PORTID、PORTNAME、PORTPROTOCOLID）和
 * PROTOCOLS（PROTOCOLID、PROTOCOLNAME），按端口编号放进端口表。规约编号在 PROTOCOLS 里查不到时
 * 只写端口名。端口的通断和累计计数不在配置库里，等前置通讯分道提供（docs/ui/protocol-monitor.md
 * 第 6 节第 2、3 条），这里不填。
 */
bool loadPortNames(db::Database *db, proto_page::PortTable *table, QString *error);

}  // namespace arp

#endif
