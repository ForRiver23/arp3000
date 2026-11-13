#ifndef ARP_STANDBY_TYPES_H
#define ARP_STANDBY_TYPES_H

// 主备与双网使用的已有列。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql 里的
// RTNODEINFO、RTUNITINFO、SYSINFOTABLE、CFGCOMMPORT、CFGDIAODU。
// 双网不是单网的附加开关：A/B 两路都要读已有字段。
// 导出没有取值检查约束。下面的整数约定只用于读取这些 NUMBER 列：
// 1 表示主机、在线、双机或双网中的“是”，0 表示否或离线，2 表示备机。
// 约定之外的值不当作主机，也不当作在线。

#include "arp/standby/column_values.h"

#include <QtGlobal>
#include <QString>

namespace arp {
namespace standby {

// 本模块的角色。不是数据库新列。
enum Role {
    RoleUnknown = 0,
    RoleMaster = 1,
    RoleStandby = 2,
    RoleDualMaster = 3
};

// 切换原因只有三项：网卡、节点、配置。
enum SwitchReason {
    SwitchReasonNic = 1,
    SwitchReasonNode = 2,
    SwitchReasonConfig = 3
};

enum MachineSide {
    MachineSideLocal = 0,
    MachineSidePeer = 1
};

// 双网平面。A 对应 CARD1STATUS，B 对应 CARD2STATUS。
enum NetPlane {
    NetPlaneA = 0,
    NetPlaneB = 1
};

enum LinkState {
    LinkOffline = 0,
    LinkOnline = 1
};

// RTNODEINFO.DOUBLEMAINORMAINSLAVE 的读取结果。
enum PairStyle {
    PairStyleMainSlave = 0,
    PairStyleDualMain = 1,
    PairStyleInvalid = -1
};

// RTNODEINFO.HOSTSLAVEPROP
enum HostSlavePropCode {
    HostPropMaster = kHostSlavePropMaster,
    HostPropStandby = kHostSlavePropStandby
};

// RTNODEINFO.MAINSLAVESTATUS。双主冲突没有单独的库取值，写出时用 0。
enum MainSlaveStatusCode {
    MainSlaveStatusUnknown = kMainSlaveStatusUnknown,
    MainSlaveStatusMaster = kMainSlaveStatusMaster,
    MainSlaveStatusStandby = kMainSlaveStatusStandby
};

// RTNODEINFO.NODESTATUS
enum NodeStatusCode {
    NodeStatusOffline = kNodeStatusOffline,
    NodeStatusOnline = kNodeStatusOnline
};

// RTNODEINFO.CARD1STATUS / CARD2STATUS
enum CardStatusCode {
    CardStatusOffline = 0,
    CardStatusOnline = 1
};

// RTNODEINFO.BDOUBLENET 与 SYSINFOTABLE.NETMODE
enum DoubleNetCode {
    DoubleNetSingle = 0,
    DoubleNetDual = 1
};

// RTNODEINFO.DOUBLEMAINORMAINSLAVE
enum DoubleMainCode {
    RedundancyMainSlave = 0,
    RedundancyDualMain = 1
};

// SYSINFOTABLE.SERVERMODE
enum ServerModeCode {
    ServerModeSingle = 0,
    ServerModeDual = 1
};

// SYSINFOTABLE.FRONTERMODE
enum FronterModeCode {
    FronterModeSingle = 0,
    FronterModeDual = 1
};

// SYSINFOTABLE.NETMODE
enum NetModeCode {
    NetModeSingle = 0,
    NetModeDual = 1
};

// CFGCOMMPORT.MAINSLAVE。0 或空表示这条端口记录未区分主备。
enum CommMainSlaveCode {
    CommMainSlaveUnset = 0,
    CommMainSlaveMain = 1,
    CommMainSlaveSlave = 2
};

// CFGCOMMPORT.BOUNDNET。导出没有取值说明。
// 0 未绑定，1 绑定 A 网，2 绑定 B 网。其它值不当作“只使用 A 网”。
enum BoundNetCode {
    BoundNetUnbound = 0,
    BoundNetA = 1,
    BoundNetB = 2
};

// 可空 NUMBER。isNull 为真时 value 无意义。
struct NumberField {
    bool isNull;
    int value;

    NumberField()
        : isNull(true)
        , value(0)
    {
    }

    static NumberField of(int number)
    {
        NumberField field;
        field.isNull = false;
        field.value = number;
        return field;
    }
};

// RTNODEINFO 中本模块使用的列。
// 导出没有 CARD3STATUS，不能编造。双网只看 CARD1STATUS 和 CARD2STATUS。
// NODEIP1/2/3 只保留字段，状态机不写入、不解析地址。
// NODENAME 是同表已有列，只用来和 DEFAULTMAINSERVER 做字符串比较，模块不填写厂站名。
struct RtNodeInfo {
    int hostSlaveProp;
    NumberField mainSlaveStatus;
    NumberField nodeStatus;
    NumberField card1Status;
    NumberField card2Status;
    NumberField bDoubleNet;
    NumberField doubleMainOrMainSlave;
    NumberField abFlag;
    QString nodeName;
    QString nodeIp1;
    QString nodeIp2;
    QString nodeIp3;
    NumberField mainPortSeqInsect;
    NumberField slavePortSeqInsect;

    RtNodeInfo()
        : hostSlaveProp(0)
    {
    }

    void forgetAddresses()
    {
        nodeIp1.clear();
        nodeIp2.clear();
        nodeIp3.clear();
    }
};

// SYSINFOTABLE 中本模块使用的列。
struct SysInfoTable {
    int serverMode;
    NumberField fronterMode;
    NumberField netMode;
    QString defaultMainServer;
    NumberField aNetYxId;
    NumberField bNetYxId;

    SysInfoTable()
        : serverMode(ServerModeSingle)
    {
    }
};

// CFGCOMMPORT。
// A 网地址列 PARANETADDR，B 网地址列 PARANETADDRB，都只保留，不写入地址。
// 主端口网段是 PORTINSECTID，备端口网段是 SLAVEPORTINSECTID。
// BOUNDNET 表示这条口绑在哪一张网。
struct CfgCommPort {
    NumberField mainSlave;
    int portInsectId;
    NumberField slavePortInsectId;
    NumberField boundNet;
    QString paraNetAddr;
    QString paraNetAddrB;

    CfgCommPort()
        : portInsectId(0)
    {
    }

    void forgetAddresses()
    {
        paraNetAddr.clear();
        paraNetAddrB.clear();
    }
};

// RTUNITINFO 装置通道。
// DOUBLENET 为 1 时 A/B 两路都参与。IPA、IPB 只保留列，不写入地址。
// A 路：PORTA、ACHANNELUSINGYXID、MAINPORTINSECTID。
// B 路：PORTB、BCHANNELUSINGYXID、SLAVEPORTINSECTID。
struct RtUnitInfo {
    NumberField doubleNet;
    QString ipA;
    QString ipB;
    NumberField portA;
    NumberField portB;
    NumberField aChannelUsingYxId;
    NumberField bChannelUsingYxId;
    NumberField mainPortInsectId;
    NumberField slavePortInsectId;

    void forgetAddresses()
    {
        ipA.clear();
        ipB.clear();
    }
};

// CFGDIAODU。主站 MASTERSTATIONID，备站 SLAVESTATIONID。
// 主端口 MASTERPORTINSECTID，备端口 SLAVEPORTINSECTID。
struct CfgDiaodu {
    NumberField masterStationId;
    NumberField slaveStationId;
    NumberField masterPortInsectId;
    NumberField slavePortInsectId;
};

// 双网画面。通断来自 CARD1STATUS / CARD2STATUS，不来自地址字符串。
// yxId 是 SYSINFOTABLE.ANETYXID 或 BNETYXID。
// channelYxId 是 RTUNITINFO.ACHANNELUSINGYXID 或 BCHANNELUSINGYXID。
struct NetPicture {
    NumberField yxId;
    NumberField channelYxId;
    LinkState state;

    NetPicture()
        : state(LinkOffline)
    {
    }
};

// 当前承载网。valid 为假表示 A/B 都没有可用通路。
struct CarryPlane {
    bool valid;
    NetPlane plane;

    CarryPlane()
        : valid(false)
        , plane(NetPlaneA)
    {
    }
};

// 一次角色切换的内存记录。不落库。
struct SwitchRecord {
    qint64 timeMs;
    MachineSide side;
    Role oldRole;
    Role newRole;
    SwitchReason reason;

    SwitchRecord()
        : timeMs(0)
        , side(MachineSideLocal)
        , oldRole(RoleUnknown)
        , newRole(RoleUnknown)
        , reason(SwitchReasonConfig)
    {
    }
};

} // namespace standby
} // namespace arp

#endif
