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
 * 组态工具的「通讯组态」分区（库 arp_commcfg_studio）。树：通讯节点（RTNODEINFO，按 NODEALIAID 合并主备）
 * → 板卡（CFGSECTION）→ 串口、网卡、CAN 口（CFGCOMMPORT）→ 采集口下的装置（RTUNITINFO），监控口下的调度通道
 * （CFGDIAODU）和主机转发（CFGHOST）；另有未归板卡的端口、未挂端口的装置、未挂端口的调度与主机转发三组。
 * 右键增删板卡和端口、挂接、改用途，装置等可拖到端口上挂接；数据操作在 CommTreeEditor（comm_tree_editor.h）。
 * 页面键：comm.node:<NODEID>、comm.board:<SECTID>、comm.port:<PORTID>、comm.host:<ID>、comm.dd:<DIAODUID>。
 */
void registerStudio(arp::studio::StudioRegistry *registry);

}  // namespace commcfg
}  // namespace arp

#endif
