#ifndef ARP_DBSYNC_RECORDS_H
#define ARP_DBSYNC_RECORDS_H

#include "cxx11.h"

#include <QtGlobal>
#include <QDateTime>
#include <QString>
#include <QVector>

namespace arp {
namespace dbsync {

// 列来自 db/ghlxagc-scada/source/oracle_structure.sql，不新增表或列。
// 版本通道只用 DBMODIFYVERSION、CFGMODIFYINDEXLOG。
// 主备角色只用 RTNODEINFO.HOSTSLAVEPROP、RTNODEINFO.MAINSLAVESTATUS。
// NODEID 只用来把节点和它的版本通道对上，不参与主备判定。
namespace col {
const char kDbModifyVersion[] = "DBMODIFYVERSION";
const char kCfgModifyIndexLog[] = "CFGMODIFYINDEXLOG";
const char kRtNodeInfo[] = "RTNODEINFO";
const char kId[] = "ID";
const char kModifyFlag[] = "MODIFYFLAG";
const char kDbVersion[] = "DBVERSION";
const char kModifyResult[] = "MODIFYRESULT";
const char kIndexId[] = "INDEXID";
const char kModifyTime[] = "MODIFYTIME";
const char kModifyContent[] = "MODIFYCONTENT";
const char kSaveHistory[] = "SAVEHISTORY";
const char kModifyUser[] = "MODIFYUSER";
const char kSaveUser[] = "SAVEUSER";
const char kIndexType[] = "INDEXTYPE";
const char kNodeId[] = "NODEID";
const char kHostSlaveProp[] = "HOSTSLAVEPROP";
const char kMainSlaveStatus[] = "MAINSLAVESTATUS";
}

const int kModifyContentMax = 80;
const int kModifyUserMax = 80;
const int kSaveUserMax = 80;

// 结构文件没有取值约束。下面是读取已有数值列的约定，不是新列。
// HOSTSLAVEPROP：1 配置主机，2 配置备机。仅在 MAINSLAVESTATUS 为空时使用。
// MAINSLAVESTATUS：1 运行主，0 运行备。空表示选举尚未写入。其它值无法判定。
// 运行状态有值时优先于配置属性。本模块不改这两列，也不做选举。
const int kHostSlavePropHost = 1;
const int kHostSlavePropSlave = 2;
const int kMainSlaveStatusSlave = 0;
const int kMainSlaveStatusMain = 1;

// DBMODIFYVERSION：0 空闲，1 有未结束或刚完成的在线修改。
// MODIFYRESULT：0 未成功，1 成功。MODIFYFLAG 为 1 时必须已成功才允许同步。
const int kModifyFlagIdle = 0;
const int kModifyFlagPending = 1;
const int kModifyResultFailed = 0;
const int kModifyResultSuccess = 1;

struct OptInt {
    bool present;
    int value;

    OptInt()
        : present(false)
        , value(0)
    {
    }

    static OptInt of(int number)
    {
        OptInt out;
        out.present = true;
        out.value = number;
        return out;
    }
};

struct DbModifyVersionRow {
    qint64 id;
    OptInt modifyFlag;
    QDateTime dbVersion;
    OptInt modifyResult;

    DbModifyVersionRow()
        : id(0)
    {
    }
};

struct CfgModifyIndexRow {
    qint64 id;
    qint64 indexId;
    QDateTime modifyTime;
    QString modifyContent;
    int saveHistory;
    QString modifyUser;
    QString saveUser;
    int indexType;

    CfgModifyIndexRow()
        : id(0)
        , indexId(0)
        , saveHistory(0)
        , indexType(0)
    {
    }
};

// dbmodifyserver 版本通道的一次快照。没有第三张表，也没有同步队列。
struct VersionChannelSnapshot {
    QVector<DbModifyVersionRow> versions;
    QVector<CfgModifyIndexRow> indexes;
};

// 角色输入。不要往这里加地址、站名或口令。
struct NodeRoleRecord {
    qint64 nodeId;
    int hostSlaveProp;
    OptInt mainSlaveStatus;

    NodeRoleRecord()
        : nodeId(0)
        , hostSlaveProp(0)
    {
    }
};

} // namespace dbsync
} // namespace arp

#endif
