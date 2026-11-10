#ifndef ARP_ACQUIRE_DISPATCH_TABLES_H
#define ARP_ACQUIRE_DISPATCH_TABLES_H

#include <QtGlobal>
#include <QString>

namespace arp {
namespace acquire {

// 调度转发配置。成员名与 oracle_structure.sql 的列名一致。
// 主键列按约束视为非空。空文本、无效时间和空二进制表示可空列的缺省状态。
// 不按调度规约新建协议类。

// 调度通道。
struct CFGDIAODU
{
    qint64 DIAODUID = 0; // 调度标识，非空，主键
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 NODEALIAID = 0; // 节点别名标识，可空
    qint64 DDNO = 0; // 调度编号，可空
    qint64 SECTALIAID = 0; // 板卡别名标识，可空
    qint64 MASTERPORTINSECTID = 0; // 主端口板卡内序号，可空
    qint64 SLAVEPORTINSECTID = 0; // 从端口板卡内序号，可空
    qint64 MASTERSTATIONID = 0; // 主站标识，可空
    qint64 SLAVESTATIONID = 0; // 备站标识，可空
    qint64 NUMYC_A = 0; // A 类遥测点数，可空
    qint64 NUMYC_B = 0; // B 类遥测点数，可空
    qint64 NUMYC_C = 0; // C 类遥测点数，可空
    qint64 NUMYX_SP = 0; // 单点遥信点数，可空
    qint64 NUMYX_DP = 0; // 双点遥信点数，可空
    qint64 NUMYX_EV = 0; // 事项遥信点数，可空
    qint64 ISUSED = 0; // 是否启用，可空
    qint64 PROTOCOLID = 0; // 调度规约标识，可空
    qint64 IFFROMHT = 0; // 是否来自后台，可空
    QString RES; // 保留字段，可空
};

// 调度转发信号。
struct CFGDIAODUSIG
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 NODEALIAID = 0; // 节点别名标识，可空
    qint64 DDSEQID = 0; // 调度点序号，可空
    qint64 HTSEQID = 0; // 后台点序号，可空
    qint64 SIGTYPE = 0; // 信号类型，可空
    qint64 DDNO = 0; // 调度编号，可空
    qint64 UNITID = 0; // 装置标识，可空
    qint64 CHANNELID = 0; // 通道号，可空
    QString CHANNELNAME; // 通道名称，可空
    QString UNITNAME; // 装置名称，可空
    qint64 VALIDFLAG = 0; // 有效标志，可空
    double SCALE = 0.0; // 标度系数，可空
    QString MMSVARNAME; // MMS 变量名，可空
    qint64 DDFUN = 0; // 调度功能码，可空，缺省 0
    qint64 DDINF = 0; // 调度信息序号，可空，缺省 0
    qint64 UNITLOGICID = 0; // 逻辑装置标识，可空
    qint64 SIGSUBTYPE = 0; // 信号子类型，可空
    qint64 CPUADR = 0; // 处理器序号，可空
    double YCPTORCT = 0.0; // 遥测变比，可空
    double YCOFF = 0.0; // 遥测偏移，可空
    double YCRANGE = 0.0; // 遥测量程，可空
    qint64 YCSCOPE = 0; // 遥测上送范围，可空
    qint64 YXSOETRANSFER = 0; // 遥信是否转事件，可空
    qint64 LOCKSVG = 0; // 是否闭锁无功，可空，缺省 0
};

// 监控主机转发。
struct CFGHOST
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 NODEALIAID = 0; // 节点别名标识，可空
    qint64 HOSTNO = 0; // 主机编号，可空
    qint64 ISUSED = 0; // 是否启用，可空
    qint64 PROTOCOLID = 0; // 调度规约标识，可空
    qint64 MASTERSTATIONID = 0; // 主站标识，可空
    qint64 SLAVESTATIONID = 0; // 备站标识，可空
    qint64 DDNO = 0; // 调度编号，可空
    qint64 MASTERPORTINSECTID = 0; // 主端口板卡内序号，可空
    qint64 SLAVEPORTINSECTID = 0; // 从端口板卡内序号，可空
    QString RES; // 保留字段，可空
    QString NETPORTPARAM; // 网络端口参数，可空
    qint64 FULLSCALE = 0; // 满码值，可空，缺省 0
    qint64 FILTERYXSTATE = 1; // 遥信过滤状态，可空，缺省 1
    QString FILTERYX; // 过滤遥信列表，可空
    qint64 CHECKYKLOCK = 0; // 是否检查遥控闭锁，可空，缺省 0
    QString NEWRES; // 保留扩展，可空
    qint64 SECTID = 0; // 板卡标识，可空，缺省 0
    QString RESINFO; // 保留信息，可空
    QString HOSTPORTDESCRIPTION; // 主机端口描述，可空
    qint64 HOSTUPTYPE = 0; // 上送类型，可空
    qint64 HOSTUPSUBTYPE = 0; // 上送子类型，可空
    qint64 UNITFORWARDINFOFILEID = 0; // 装置转发信息文件标识，可空
};

// 全站遥控闭锁信号。
struct WHOLEYKSIGS
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 NODEALIAID = 0; // 节点别名标识，可空
    qint64 LOCKSTATE = 0; // 闭锁状态，可空
    qint64 UNITID_YK = 0; // 遥控装置标识，可空
    qint64 CHANNELID_YK = 0; // 遥控通道号，可空
    qint64 UNITID_LOCKYX = 0; // 闭锁遥信装置标识，可空
    qint64 CHANNELID_LOCKYX = 0; // 闭锁遥信通道号，可空
    QString LOCKYX; // 闭锁遥信内容，可空
};

// 遥测调度范围。
struct YCDDSCOPEMODEL
{
    qint64 ID = 0; // 记录标识，非空
    QString YCPROPERTYNAME; // 遥测属性名称，可空
    qint64 DDSCOPE = 0; // 调度范围，非空
    QString TAGINFO; // 附加标记，可空
};

} // namespace acquire
} // namespace arp

#endif
