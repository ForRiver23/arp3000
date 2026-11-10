#ifndef ARP_COMMCFG_REGISTER_STUDIO_H
#define ARP_COMMCFG_REGISTER_STUDIO_H

namespace arp {
namespace studio {
class StudioRegistry;
}
}  // namespace arp

namespace arp {
namespace commcfg {

/*
 * 组态工具的「通讯组态」分区（库 arp_commcfg_studio）。树：通讯节点（RTNODEINFO）→ 通讯口（CFGCOMMPORT）
 * → 端口上的装置（RTUNITINFO），节点下另有主机（CFGHOST）；调度转发（CFGDIAODU）→ 转发表（CFGDIAODUSIG）。
 * 页面键：comm.node:<NODEID>、comm.port:<PORTID>、comm.host:<ID>、comm.dd:<DIAODUID>。
 */
void registerStudio(arp::studio::StudioRegistry *registry);

}  // namespace commcfg
}  // namespace arp

#endif
