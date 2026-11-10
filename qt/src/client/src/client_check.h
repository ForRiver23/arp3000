#ifndef ARP_CLIENT_CLIENT_CHECK_H
#define ARP_CLIENT_CLIENT_CHECK_H

namespace arp {
namespace client {

/* 离屏自检入口（arp_client --check）：逐项核对界面，全部通过返回 0。 */
int runClientCheck();

} // namespace client
} // namespace arp

#endif
