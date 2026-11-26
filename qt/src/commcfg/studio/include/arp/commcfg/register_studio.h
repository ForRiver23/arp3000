#ifndef ARP_COMMCFG_REGISTER_STUDIO_H
#define ARP_COMMCFG_REGISTER_STUDIO_H

#include "arp/commcfg/studio_export.h"

#include <QList>
#include <QPair>
#include <QString>

namespace arp {
namespace studio {
class RecordPage;
class StudioRegistry;
}
}  // namespace arp

namespace arp {
namespace commcfg {

/*
 * 组态工具的「通讯组态」分区（库 arp_commcfg_studio）。树：通讯节点（RTNODEINFO，按 NODEALIAID
 * 合并主备） → 板卡（CFGSECTION）→ COM、ETH、CAN 通讯口（CFGCOMMPORT）→
 * 采集口下的装置（RTUNITINFO），监控口下的调度通道
 * （CFGDIAODU）和主机转发（CFGHOST）；另有未归板卡的端口、未挂端口的装置、未挂端口的调度与主机转发三组。
 * 右键增删板卡和端口、挂接、改用途，装置等可拖到端口上挂接；数据操作在
 * CommTreeEditor（comm_tree_editor.h）。
 * 页面键：comm.node:<NODEALIAID>（逻辑通讯节点，主备合一）、comm.board:<SECTID>、comm.port:<PORTID>、
 * comm.host:<ID>（主机转发）、comm.dd:<DIAODUID>。
 */
ARP_COMMCFG_STUDIO_EXPORT void registerStudio(arp::studio::StudioRegistry *registry);

/* 调度转发页（comm.dd）的转发表里追加一批信号（点表名、主键），调度序号接着往下编，一次撤销。返回加了几条。
 */
ARP_COMMCFG_STUDIO_EXPORT int appendForwardSignals(arp::studio::RecordPage *page,
                         const QList<QPair<QString, QString> > &points);

}  // namespace commcfg
}  // namespace arp

#endif
