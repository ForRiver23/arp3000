#ifndef ARP_FRONT_DISPATCH_CONVENTION_H
#define ARP_FRONT_DISPATCH_CONVENTION_H

#include "arp/front/export.h"
#include "arp/front/port_config.h"

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QtGlobal>

namespace arp {
namespace front {

// 调度转发的取值约定，集中在这一处。导出只有建表语句、没有行数据，
// 下面除注明有证据的以外都是本仓库定的，现场核对后只改这里
// （README「待现场确认的假定」逐项列出）。

// CFGDIAODUSIG.SIGTYPE：信号类型。1 遥测、3 遥脉有原库视图为证
// （ANALOGLINKVIEW 取 SIGTYPE = 1 连 RTANALOG，POWERLINKVIEW 取 SIGTYPE = 3 连 RTPOWER），
// 与 HTDAYSTORE、报表单元格的取值一致；2 遥信、4 遥控是推断。
// 其他取值（含没填的 0）按 (UNITID, CHANNELID) 在四张表里找，只有一张表有这个点才转发。
const qint64 kDispatchSigTypeAnalog = 1;
const qint64 kDispatchSigTypeDigital = 2;
const qint64 kDispatchSigTypePower = 3;
const qint64 kDispatchSigTypeControl = 4;
// 遥设（ARPSET）：按 (UNITID, CHANNELID) 匹配 ARPSET (UNITID, SEQINNODE)。本程序约定，待现场确认。
const qint64 kDispatchSigTypeSetpoint = 5;

// 遥测的 CFGDIAODUSIG.SIGSUBTYPE：上送形式。0 和不认识的取值按短浮点，
// 与有转发表之前的行为一致。
const qint64 kDispatchAnalogShortFloat = 0;
const qint64 kDispatchAnalogNormalized = 1;
const qint64 kDispatchAnalogScaled = 2;

// 归一化的缺省满码值：CFGHOST.FULLSCALE 未填或不大于 0 时取 32767。
const int kDispatchFullCode = 32767;

// CFGHOST.NETPORTPARAM 解析结果：逗号分隔的
// 「上位机数量n(1..6), 端口号, 主站1_A网IP[, 主站1_B网IP], ..., 网关A[, 网关B]」。
struct HostNetParam {
    int masterCount;
    int listenPort;
    QStringList allowedIps;
    bool hasConfiguredMasterIp;
    bool hasInvalidIp;

    HostNetParam()
        : masterCount(0),
          listenPort(0),
          allowedIps(),
          hasConfiguredMasterIp(false),
          hasInvalidIp(false)
    {
    }
};

// 解析 CFGHOST.NETPORTPARAM，提取合法的上位机 IP 白名单与可选监听端口。空串或格式非法返回 false。
// dualNet 为真时将 n=1 的 4 段参数明确按双网（主站1_A网IP + 主站1_B网IP，无网关）解析。
ARP_FRONT_IO_EXPORT bool parseHostNetPortParam(const QString& text, HostNetParam* out,
                                               bool dualNet = false);

ARP_FRONT_IO_EXPORT AnalogForm dispatchAnalogFormOf(qint64 sigSubType);

// 归一化的满度值：转发表 YCSCOPE 大于 0 时取它；否则取遥测属性名（RTANALOG.YCPROPERTYNAME）在
// YCDDSCOPEMODEL 里同名行的 DDSCOPE（modelScope，没有同名行时传 0）；都没有返回 0。
ARP_FRONT_IO_EXPORT double dispatchFullScaleOf(qint64 ycScope, double modelScope);

// 标度化的系数：转发表 SCALE 不为 0 时取它，否则 1。上送值 = 工程值 × 系数。
ARP_FRONT_IO_EXPORT double dispatchScaleFactorOf(double scale);

// 转发值的编码。工程值取实时库断面（scada 处理后的值）：本前置总是从后台断面取数，
// 转发表的 YCPTORCT、YCOFF 不再换算。overflow 为真表示超出范围、已截到边界（品质置 OV）；
// 工程值不是有限数时调用方按无效上送。

// 归一化：码值 = 工程值 / 满度值 × 满码值，四舍五入。满度值不大于 0 时按 1；fullCode 不大于 0 时按 32767。
ARP_FRONT_IO_EXPORT qint16 dispatchNormalizedOf(double value, double fullScale, bool* overflow,
                            int fullCode = kDispatchFullCode);
// 标度化：码值 = 工程值 × 系数，四舍五入。
ARP_FRONT_IO_EXPORT qint16 dispatchScaledOf(double value, double factor, bool* overflow);
// 短浮点：超出 float 范围的截到 float 的最大值。
ARP_FRONT_IO_EXPORT float dispatchShortFloatOf(double value, bool* overflow);

// IEC 104 品质位，与实时库 STATUS 的低字节一致（scada 的 quality.h）。
const quint8 kForwardQualityOverflow = 0x01;
const quint8 kForwardQualityBlocked = 0x10;
const quint8 kForwardQualitySubstituted = 0x20;
const quint8 kForwardQualityNonTopical = 0x40;
const quint8 kForwardQualityInvalid = 0x80;

// 断面品质（STATUS）到上送品质：IV、NT、SB、BL、OV 原样转出，其余位不上送。
// keepSubstituted 为假时去掉 SB：人工置数的点按正常值上送（调度通道的 SBFLAG=0）。
ARP_FRONT_IO_EXPORT quint8 dispatchQualityOf(qint64 status, bool keepSubstituted);

}  // namespace front
}  // namespace arp

#endif
