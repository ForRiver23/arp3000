#ifndef ARP_FRONT_COMM_PORT_LINK_H
#define ARP_FRONT_COMM_PORT_LINK_H

#include "arp/acquire/front_tables.h"
#include "arp/protocol/port_link.h"

namespace arp {
namespace front {

// CFGCOMMPORT 一行换成规约会话用的端口参数。采集端口和调度转发端口共用。
protocol::CommPortLink commPortLinkOf(const acquire::CFGCOMMPORT& row);

}  // namespace front
}  // namespace arp

#endif
