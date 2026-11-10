#ifndef ARP_ACQUIRE_FRONT_TABLES_H
#define ARP_ACQUIRE_FRONT_TABLES_H

#include <QtGlobal>
#include <QString>

namespace arp {
namespace acquire {

// 前置通信配置。成员名与 oracle_structure.sql 的列名一致。
// 主键列按约束视为非空。空文本、无效时间和空二进制表示可空列的缺省状态。
// IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类。

// 运行节点。
struct RTNODEINFO
{
    qint64 NODEID = 0; // 节点标识，非空，主键
    QString NODENAME; // 节点名称，非空
    qint64 NODEALIAID = 0; // 节点别名标识，非空
    QString NODEALIANAME; // 节点别名，非空
    qint64 SITEID = 0; // 厂站标识，非空
    qint64 NODETYPE = 0; // 节点类型，非空
    QString NODEIP1; // 节点网络地址一，可空
    QString NODEIP2; // 节点网络地址二，可空
    qint64 HOSTSLAVEPROP = 0; // 主从属性，非空
    qint64 MAINSLAVESTATUS = 0; // 主从状态，可空
    qint64 NODESTATUS = 0; // 节点状态，可空
    qint64 CARD1STATUS = 0; // 网卡一状态，可空
    qint64 CARD2STATUS = 0; // 网卡二状态，可空
    qint64 CARD1YXID = 0; // 网卡一状态遥信，可空
    qint64 CARD2YXID = 0; // 网卡二状态遥信，可空
    QString VERSIONINFO; // 版本信息，可空
    qint64 TIMECHECKBASE = 0; // 对时基准，可空
    qint64 HAVEGPS = 0; // 是否有卫星对时，可空，缺省 0
    qint64 HAVEPRN = 0; // 是否有打印，可空，缺省 0
    qint64 HAVEVQC = 0; // 是否有电压无功，可空，缺省 0
    qint64 HAVEXDL = 0; // 是否有小电流选线，可空，缺省 0
    qint64 RELATEDUNITID = 0; // 关联装置标识，可空
    qint64 HAVEGPS_BAK = 0; // 是否有备用卫星对时，可空，缺省 0
    qint64 PROTOCOLTYPE = 0; // 节点规约类型，可空
    qint64 BDOUBLENET = 0; // 是否双网，可空
    qint64 GPSTYPE = 0; // 对时装置类型，可空
    QString RES; // 保留字段，可空
    QString NODEIP3; // 节点网络地址三，可空
    qint64 CARD3YXID = 0; // 网卡三状态遥信，可空
    qint64 SERVERLINKYD = 1; // 服务器是否连接远动，非空，缺省 1
    qint64 DOUBLEMAINORMAINSLAVE = 0; // 双主或主从方式，可空
    qint64 INITTIME = 0; // 初始化时长，可空
    QString RESINFO; // 保留信息，可空
    qint64 USEALLCLOCK = 0; // 是否采用全时钟，可空
    qint64 CLOCKINFOFILEID = 0; // 时钟信息文件标识，可空
    qint64 SWITCHINFOFILEID = 0; // 切换信息文件标识，可空
    qint64 ABFLAG = 0; // AB 机标志，可空
    qint64 SECTID = 0; // 板卡标识，可空
    qint64 MAINPORTSEQINSECT = 0; // 主端口板卡内序号，可空
    qint64 SLAVEPORTSEQINSECT = 0; // 从端口板卡内序号，可空
    qint64 POWERON = 0; // 是否投入，可空，缺省 0
};

// 前置板卡。
struct CFGSECTION
{
    qint64 SECTID = 0; // 板卡标识，非空，主键
    qint64 SECTALIAID = 0; // 板卡别名标识，可空
    qint64 SECTMODELID = 0; // 板卡型号标识，可空
    QString SECTNAME; // 板卡名称，非空
    QString SECTALIANAME; // 板卡别名，可空
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 NODEALIAID = 0; // 节点别名标识，非空
    qint64 SEQINNODE = 0; // 节点内序号，非空
    qint64 SECTTYPE = 0; // 板卡类型，非空
    qint64 SECTPARA = 0; // 板卡参数，可空
    QString STRIPA1; // A 网地址一，可空
    QString STRIPA2; // A 网地址二，可空
    QString STRIPA3; // A 网地址三，可空
    QString STRIPA4; // A 网地址四，可空
    QString STRIPB1; // B 网地址一，可空
    QString STRIPB2; // B 网地址二，可空
    QString STRIPB3; // B 网地址三，可空
    QString STRIPB4; // B 网地址四，可空
    QString STRIPINF; // 地址附加信息，可空
};

// 板卡型号。
struct SECTMODEL
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SECTTYPE = 0; // 板卡类型，可空
    QString SECTTYPENAME; // 板卡类型名称，可空
    qint64 SECTPARA = 0; // 板卡参数，可空
};

// 通信端口。
struct CFGCOMMPORT
{
    qint64 PORTID = 0; // 端口标识，非空，主键
    qint64 PORTLOGICID = 0; // 端口逻辑标识，可空
    qint64 IFOPENED = 0; // 是否打开，可空
    qint64 PORTUSAGE = 0; // 端口用途，可空
    qint64 NODEALIAID = 0; // 节点别名标识，非空
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 PORTINSECTID = 0; // 板卡内端口序号，非空
    qint64 SLAVEPORTINSECTID = 0; // 从端口板卡内序号，可空
    qint64 MAINSLAVE = 0; // 主从标志，可空
    QString PORTNAME; // 端口名称，非空
    QString PORTALIANAMEQ; // 端口别名，可空
    qint64 PORTTYPE = 0; // 端口类型，非空
    qint64 PORTPROTOCOLID = 0; // 端口规约标识，非空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类。
    qint64 PARAASYNMODE = 0; // 异步串口模式，可空。串口端口规约包括 IEC 103、Modbus RTU，不新建协议类。
    qint64 PARAASYNBAUD = 0; // 异步串口波特率，可空
    qint64 PARAASYNDATABIT = 0; // 异步串口数据位，可空
    qint64 PARAASYNSTOPBIT = 0; // 异步串口停止位，可空
    qint64 PARAASYNCHECKBIT = 0; // 异步串口校验位，可空
    qint64 PARANETPORT = 0; // 网络端口号，可空。网络端口规约包括 IEC 104、Modbus TCP，不新建协议类。
    QString PARANETADDR; // 网络地址，可空
    QString PARANETMASK; // 子网掩码，可空
    QString PARANETGATE; // 网关，可空
    qint64 PARANETSPEED = 0; // 网络速率，可空
    qint64 PARANETRUNMODE = 0; // 网络运行方式，可空
    qint64 PARACANMODE = 0; // CAN 模式，可空。CAN 只作为端口规约注释，不新建协议类。
    qint64 PARACANSPEED = 0; // CAN 速率，可空
    QString PARANETADDRB; // 备用网络地址，可空
    QString RES; // 保留字段，可空
    qint64 SECTID = 0; // 板卡标识，可空，缺省 0
    QString PORTDESCRIPTION; // 端口描述，可空
    qint64 BOUNDNET = 0; // 绑定网号，可空
    qint64 IFUSEFLOATIP = 0; // 是否使用浮动地址，可空
    qint64 POLLINGINTV = 0; // 轮询间隔，可空
    QString RESINFO; // 保留信息，可空
    qint64 IDLEINTV = 0; // 空闲间隔，可空
};

// 端口型号。
struct PORTMODEL
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SECTTYPE = 0; // 板卡类型，可空
    qint64 PORTINSECTID = 0; // 板卡内端口序号，可空
    QString PORTNAME; // 端口名称，可空
    qint64 PORTTYPE = 0; // 端口类型，可空
    qint64 PORTPROTOCOLID = 0; // 端口规约标识，可空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类。
    qint64 PARAASYNBAUD = 0; // 异步串口波特率，可空
    qint64 PARAASYNDATABIT = 0; // 异步串口数据位，可空
    qint64 PARAASYNSTOPBIT = 0; // 异步串口停止位，可空
    qint64 PARAASYNCHECKBIT = 0; // 异步串口校验位，可空
    qint64 PARAASYNMODE = 0; // 异步串口模式，可空。串口端口规约包括 IEC 103、Modbus RTU，不新建协议类。
    qint64 PARANETSECT = 0; // 网络侧板卡，可空
    QString PARANETADDR; // 网络地址，可空
    qint64 PARANETPORT = 0; // 网络端口号，可空。网络端口规约包括 IEC 104、Modbus TCP，不新建协议类。
    QString PARANETMASK; // 子网掩码，可空
    QString PARANETGATE; // 网关，可空
    qint64 PARANETSPEED = 0; // 网络速率，可空
    qint64 PARANETRUNMODE = 0; // 网络运行方式，可空
    qint64 PARACANMODE = 0; // CAN 模式，可空。CAN 只作为端口规约注释，不新建协议类。
    qint64 PARACANSPEED = 0; // CAN 速率，可空
};

// 端口型号，带事件等级。
struct PORTMODEL1
{
    qint64 ID = 0; // 记录标识，非空
    qint64 SECTTYPE = 0; // 板卡类型，可空
    qint64 PORTINSECTID = 0; // 板卡内端口序号，可空
    QString PORTNAME; // 端口名称，可空
    qint64 PORTTYPE = 0; // 端口类型，可空
    qint64 PORTPROTOCOLID = 0; // 端口规约标识，可空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类。
    qint64 PARAASYNBAUD = 0; // 异步串口波特率，可空
    qint64 PARAASYNDATABIT = 0; // 异步串口数据位，可空
    qint64 PARAASYNSTOPBIT = 0; // 异步串口停止位，可空
    qint64 PARAASYNCHECKBIT = 0; // 异步串口校验位，可空
    qint64 PARAASYNMODE = 0; // 异步串口模式，可空。串口端口规约包括 IEC 103、Modbus RTU，不新建协议类。
    qint64 PARANETSECT = 0; // 网络侧板卡，可空
    QString PARANETADDR; // 网络地址，可空
    qint64 PARANETPORT = 0; // 网络端口号，可空。网络端口规约包括 IEC 104、Modbus TCP，不新建协议类。
    QString PARANETMASK; // 子网掩码，可空
    QString PARANETGATE; // 网关，可空
    qint64 PARANETSPEED = 0; // 网络速率，可空
    qint64 PARANETRUNMODE = 0; // 网络运行方式，可空
    qint64 PARACANMODE = 0; // CAN 模式，可空。CAN 只作为端口规约注释，不新建协议类。
    qint64 PARACANSPEED = 0; // CAN 速率，可空
    qint64 EVENTTYPELEVEL = 0; // 事件类型等级，可空
};

// 端口规约目录。
struct PROTOCOLS
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 PROTOCOLID = 0; // 规约标识，非空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类。
    QString PROTOCOLNAME; // 规约名称，非空。不按名称新建协议类。
    QString REALPROTOCOLID; // 实际规约标识，可空
};

// 标准端口规约。
struct STDPROTOCOL
{
    qint64 PROTOCOLID = 0; // 规约标识，非空，主键。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类。
    QString PROTOCOLNAME; // 规约名称，非空。不按名称新建协议类。
    QString TAGINFO; // 附加标记，可空
};

} // namespace acquire
} // namespace arp

#endif
