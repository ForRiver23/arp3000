#ifndef ARP_STANDBY_COLUMN_VALUES_H
#define ARP_STANDBY_COLUMN_VALUES_H

// 主备与改库同步共用的已有数值列的取值，只在这里定义一次。
// standby（判定与写回）、dbsync（版本通道按角色同步）、dbmodify（在线改库日志）都从这里取，
// 不再各写一套。结构文件 oracle_structure.sql 没有取值约束，NS3000 原取值未知：
// 下面是 2026-11-13 统一后的约定，**待现场确认**（用户之后可能给现场库数据），确认后只改这一处。
//
// 统一前的矛盾（记在这里备查）：
//   MAINSLAVESTATUS：standby 写 1 主、2 备、0 未定；dbsync 读 1 主、0 备。统一为 standby 的写法，
//                    与 HOSTSLAVEPROP 的 1 主、2 备一致；0 当作未定，dbsync 遇到未定拒绝同步。
//   MODIFYRESULT：dbmodify 写 0 表示成功；dbsync 读 1 表示成功、0 未成功。统一为 1 成功、0 未成功。

namespace arp {
namespace standby {

// RTNODEINFO.HOSTSLAVEPROP：配置的主备属性。
const int kHostSlavePropMaster = 1;
const int kHostSlavePropStandby = 2;

// RTNODEINFO.MAINSLAVESTATUS：运行时的主备状态，由主备判定写回。
const int kMainSlaveStatusUnknown = 0;
const int kMainSlaveStatusMaster = 1;
const int kMainSlaveStatusStandby = 2;

// RTNODEINFO.NODESTATUS：节点在线状态。
const int kNodeStatusOffline = 0;
const int kNodeStatusOnline = 1;

// DBMODIFYVERSION.MODIFYFLAG：0 空闲，1 有已发布（未结束或刚完成）的在线修改。
const int kModifyFlagIdle = 0;
const int kModifyFlagPublished = 1;

// DBMODIFYVERSION.MODIFYRESULT：1 成功，0 未成功。
const int kModifyResultFailed = 0;
const int kModifyResultSuccess = 1;

}  // namespace standby
}  // namespace arp

#endif
