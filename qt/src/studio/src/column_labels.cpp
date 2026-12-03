#include "column_labels.h"

#include "studio_ui.h"

#include <QByteArray>

#include <algorithm>

namespace arp {
namespace studio {

namespace {

struct ColumnWord {
    const char *column;
    const char *label;
};

const ColumnWord kColumnWords[] = {
#include "column_label_table.inc"
};

}  // namespace

QString columnLabel(const QString& column) {
    if (column == QLatin1String("SITEID")) {
        return StudioUi::tr("厂站编号");
    }
    if (column == QLatin1String("SITENAME")) {
        return StudioUi::tr("厂站名称");
    }
    if (column == QLatin1String("SITETYPE")) {
        return StudioUi::tr("厂站类型");
    }
    if (column == QLatin1String("SITEPARA")) {
        return StudioUi::tr("厂站参数");
    }
    if (column == QLatin1String("GDJNAME")) {
        return StudioUi::tr("供电局名称");
    }
    if (column == QLatin1String("BAYID")) {
        return StudioUi::tr("间隔编号");
    }
    if (column == QLatin1String("BAYNAME")) {
        return StudioUi::tr("间隔名称");
    }
    if (column == QLatin1String("ABNORMALFLASHFLAG")) {
        return StudioUi::tr("异常闪烁");
    }
    if (column == QLatin1String("PT")) {
        return StudioUi::tr("电压变比");
    }
    if (column == QLatin1String("CT")) {
        return StudioUi::tr("电流变比");
    }
    if (column == QLatin1String("BREAKEROPENALARMMSG")) {
        return StudioUi::tr("开关分闸告警报文");
    }
    if (column == QLatin1String("BAYWFLOCKYXID")) {
        return StudioUi::tr("间隔五防闭锁遥信");
    }
    if (column == QLatin1String("EQUIPID")) {
        return StudioUi::tr("设备编号");
    }
    if (column == QLatin1String("EQUIPNAME")) {
        return StudioUi::tr("设备名称");
    }
    if (column == QLatin1String("SEQINBAY")) {
        return StudioUi::tr("间隔内序号");
    }
    if (column == QLatin1String("EQUIPTYPE")) {
        return StudioUi::tr("设备类型");
    }
    if (column == QLatin1String("EQUIPMONLABEL")) {
        return StudioUi::tr("设备监控标签");
    }
    if (column == QLatin1String("EQUIPDISPLABEL")) {
        return StudioUi::tr("设备调度标签");
    }
    if (column == QLatin1String("CLOSETOTALSUM")) {
        return StudioUi::tr("合闸总次数");
    }
    if (column == QLatin1String("TRIPTOTALSUM")) {
        return StudioUi::tr("分闸总次数");
    }
    if (column == QLatin1String("FAULTTRIPTOTALSUM")) {
        return StudioUi::tr("故障跳闸总次数");
    }
    if (column == QLatin1String("CHECKSUM")) {
        return StudioUi::tr("检修次数");
    }
    if (column == QLatin1String("USINGSTARTTIME")) {
        return StudioUi::tr("投运时间");
    }
    if (column == QLatin1String("PRODUCER")) {
        return StudioUi::tr("制造厂家");
    }
    if (column == QLatin1String("MODEL")) {
        return StudioUi::tr("型号");
    }
    if (column == QLatin1String("SN")) {
        return StudioUi::tr("出厂编号");
    }
    if (column == QLatin1String("FACTORYDATE")) {
        return StudioUi::tr("出厂日期");
    }
    if (column == QLatin1String("CLOSESUM")) {
        return StudioUi::tr("合闸次数");
    }
    if (column == QLatin1String("TRIPSUM")) {
        return StudioUi::tr("分闸次数");
    }
    if (column == QLatin1String("FAULTTRIPSUM")) {
        return StudioUi::tr("故障跳闸次数");
    }
    if (column == QLatin1String("LASTCHECKTIME")) {
        return StudioUi::tr("最近检修时间");
    }
    if (column == QLatin1String("VOLTID")) {
        return StudioUi::tr("电压等级");
    }
    if (column == QLatin1String("PROPERTY")) {
        return StudioUi::tr("属性");
    }
    if (column == QLatin1String("WFEQUIPSN")) {
        return StudioUi::tr("五防设备编号");
    }
    if (column == QLatin1String("STATEYXID")) {
        return StudioUi::tr("状态遥信");
    }
    if (column == QLatin1String("SHOWRUNTIMELINKYCID")) {
        return StudioUi::tr("运行时间关联遥测");
    }
    if (column == QLatin1String("REALTIMEINSPECTONFLAG")) {
        return StudioUi::tr("实时巡检投入");
    }
    if (column == QLatin1String("EQUIPRUNWARNTIME")) {
        return StudioUi::tr("设备运行告警时限");
    }
    if (column == QLatin1String("EQUIPRUNWARNLINKYXID")) {
        return StudioUi::tr("运行告警关联遥信");
    }
    if (column == QLatin1String("ACCUMULATERUNTIME")) {
        return StudioUi::tr("累计运行时间");
    }
    if (column == QLatin1String("LASTSTATISTICTIME")) {
        return StudioUi::tr("最近统计时间");
    }
    if (column == QLatin1String("LASTSTATISTICEQUIPSTATE")) {
        return StudioUi::tr("最近统计设备状态");
    }
    if (column == QLatin1String("APPENDINFO1")) {
        return StudioUi::tr("附加信息一");
    }
    if (column == QLatin1String("APPENDINFO2")) {
        return StudioUi::tr("附加信息二");
    }
    if (column == QLatin1String("SPECIALDXEQUIPID")) {
        return StudioUi::tr("特殊地线设备");
    }
    if (column == QLatin1String("RELATEDDKEQUIPID")) {
        return StudioUi::tr("关联地刀设备");
    }
    if (column == QLatin1String("MAINEQUIPFLAG")) {
        return StudioUi::tr("主设备标志");
    }
    if (column == QLatin1String("PATROLEQUIPFLAG")) {
        return StudioUi::tr("巡视设备标志");
    }
    if (column == QLatin1String("LINKUNITID")) {
        return StudioUi::tr("关联装置");
    }
    if (column == QLatin1String("UNITID")) {
        return StudioUi::tr("装置编号");
    }
    if (column == QLatin1String("UNITNAME")) {
        return StudioUi::tr("装置名称");
    }
    if (column == QLatin1String("NODEALIAID")) {
        return StudioUi::tr("节点别名编号");
    }
    if (column == QLatin1String("PORTLOGICID")) {
        return StudioUi::tr("端口逻辑编号");
    }
    if (column == QLatin1String("MAINPORTINSECTID")) {
        return StudioUi::tr("主端口序号");
    }
    if (column == QLatin1String("SLAVEPORTINSECTID")) {
        return StudioUi::tr("从端口序号");
    }
    if (column == QLatin1String("COMMADDR")) {
        return StudioUi::tr("通信地址");
    }
    if (column == QLatin1String("UNITINNODESEQID")) {
        return StudioUi::tr("节点内装置序号");
    }
    if (column == QLatin1String("UNITPARA")) {
        return StudioUi::tr("装置参数");
    }
    if (column == QLatin1String("UNITMODELID")) {
        return StudioUi::tr("装置型号编号");
    }
    if (column == QLatin1String("UNITOPERPROP")) {
        return StudioUi::tr("装置操作属性");
    }
    if (column == QLatin1String("RETURNTYPE")) {
        return StudioUi::tr("返回类型");
    }
    if (column == QLatin1String("ONLINESTATUS")) {
        return StudioUi::tr("在线状态");
    }
    if (column == QLatin1String("ONLINESTARTTIME")) {
        return StudioUi::tr("在线开始时间");
    }
    if (column == QLatin1String("OFFLINETIMES")) {
        return StudioUi::tr("离线次数");
    }
    if (column == QLatin1String("AYXID")) {
        return StudioUi::tr("A 网遥信");
    }
    if (column == QLatin1String("BYXID")) {
        return StudioUi::tr("B 网遥信");
    }
    if (column == QLatin1String("AYXSTATUS")) {
        return StudioUi::tr("A 网遥信状态");
    }
    if (column == QLatin1String("BYXSTAUTS")) {
        return StudioUi::tr("B 网遥信状态");
    }
    if (column == QLatin1String("POWERON")) {
        return StudioUi::tr("上电");
    }
    if (column == QLatin1String("FILTERYX")) {
        return StudioUi::tr("过滤遥信");
    }
    if (column == QLatin1String("DOUBLENET")) {
        return StudioUi::tr("双网");
    }
    if (column == QLatin1String("IPA")) {
        return StudioUi::tr("A 网地址");
    }
    if (column == QLatin1String("IPB")) {
        return StudioUi::tr("B 网地址");
    }
    if (column == QLatin1String("PORTA")) {
        return StudioUi::tr("A 网端口");
    }
    if (column == QLatin1String("PORTB")) {
        return StudioUi::tr("B 网端口");
    }
    if (column == QLatin1String("TCPORUDP")) {
        return StudioUi::tr("传输协议");
    }
    if (column == QLatin1String("PROTOCOL")) {
        return StudioUi::tr("规约");
    }
    if (column == QLatin1String("ACHANNELUSINGYXID")) {
        return StudioUi::tr("A 网通道使用遥信");
    }
    if (column == QLatin1String("BCHANNELUSINGYXID")) {
        return StudioUi::tr("B 网通道使用遥信");
    }
    if (column == QLatin1String("RES")) {
        return StudioUi::tr("保留");
    }
    if (column == QLatin1String("STRFILTERYX")) {
        return StudioUi::tr("过滤遥信串");
    }
    if (column == QLatin1String("CYXID")) {
        return StudioUi::tr("丙侧遥信");
    }
    if (column == QLatin1String("IPC")) {
        return StudioUi::tr("丙网地址");
    }
    if (column == QLatin1String("CYXSTATUS")) {
        return StudioUi::tr("丙侧遥信状态");
    }
    if (column == QLatin1String("PORTC")) {
        return StudioUi::tr("丙网端口");
    }
    if (column == QLatin1String("CCHANNELUSINGYXID")) {
        return StudioUi::tr("丙通道使用遥信");
    }
    if (column == QLatin1String("YCYXCHANNELLINKEDINFO")) {
        return StudioUi::tr("遥测遥信通道关联");
    }
    if (column == QLatin1String("SECTID")) {
        return StudioUi::tr("区段编号");
    }
    if (column == QLatin1String("LAYERTYPE")) {
        return StudioUi::tr("层类型");
    }
    if (column == QLatin1String("WAVEDIR")) {
        return StudioUi::tr("录波目录");
    }
    if (column == QLatin1String("UNITLOGICID")) {
        return StudioUi::tr("装置逻辑编号");
    }
    if (column == QLatin1String("UNITLOGICNAME")) {
        return StudioUi::tr("装置逻辑名称");
    }
    if (column == QLatin1String("UNITMAINORSLAVESIGNALINFO")) {
        return StudioUi::tr("装置主从信号");
    }
    if (column == QLatin1String("GETWAVEWAY")) {
        return StudioUi::tr("录波获取方式");
    }
    if (column == QLatin1String("IEDNAME")) {
        return StudioUi::tr("智能装置名称");
    }
    if (column == QLatin1String("CRCLCK")) {
        return StudioUi::tr("校验闭锁");
    }
    if (column == QLatin1String("CRCIDX")) {
        return StudioUi::tr("校验序号");
    }
    if (column == QLatin1String("CFGCHECKRESULT")) {
        return StudioUi::tr("配置检查结果");
    }
    if (column == QLatin1String("RESINFO")) {
        return StudioUi::tr("保留信息");
    }
    if (column == QLatin1String("PARALLELCONTROLSET")) {
        return StudioUi::tr("并列控制设置");
    }
    if (column == QLatin1String("PARALLELCONTROLNUM")) {
        return StudioUi::tr("并列控制数量");
    }
    if (column == QLatin1String("PARALLELSETNUM")) {
        return StudioUi::tr("并列设置数量");
    }
    if (column == QLatin1String("YCSIGNALID")) {
        return StudioUi::tr("遥测编号");
    }
    if (column == QLatin1String("YCSIGNALNAME")) {
        return StudioUi::tr("遥测名称");
    }
    if (column == QLatin1String("SIGNALGRADE")) {
        return StudioUi::tr("信号等级");
    }
    if (column == QLatin1String("TYPE")) {
        return StudioUi::tr("类型");
    }
    if (column == QLatin1String("POINTID")) {
        return StudioUi::tr("点号");
    }
    if (column == QLatin1String("ALARMAVAILBLE")) {
        return StudioUi::tr("告警有效");
    }
    if (column == QLatin1String("ALARMTOP")) {
        return StudioUi::tr("告警上限");
    }
    if (column == QLatin1String("ALARMTOPDEATH")) {
        return StudioUi::tr("告警上限死区");
    }
    if (column == QLatin1String("ALARMBOTTOM")) {
        return StudioUi::tr("告警下限");
    }
    if (column == QLatin1String("ALARMBOTTOMDEATH")) {
        return StudioUi::tr("告警下限死区");
    }
    if (column == QLatin1String("ALARMGRADE")) {
        return StudioUi::tr("告警等级");
    }
    if (column == QLatin1String("ALARMHITOP")) {
        return StudioUi::tr("告警上上限");
    }
    if (column == QLatin1String("ALARMHITOPDEATH")) {
        return StudioUi::tr("告警上上限死区");
    }
    if (column == QLatin1String("ALARMLOWBOTTOM")) {
        return StudioUi::tr("告警下下限");
    }
    if (column == QLatin1String("ALARMLOWBOTTOMDEATH")) {
        return StudioUi::tr("告警下下限死区");
    }
    if (column == QLatin1String("ALARMCHANGEVALUE")) {
        return StudioUi::tr("告警变化量");
    }
    if (column == QLatin1String("ALARMPICID")) {
        return StudioUi::tr("告警画面");
    }
    if (column == QLatin1String("ALARMFLASHFLAG")) {
        return StudioUi::tr("告警闪烁");
    }
    if (column == QLatin1String("PTORCT")) {
        return StudioUi::tr("变比");
    }
    if (column == QLatin1String("TIMESPARA")) {
        return StudioUi::tr("倍率");
    }
    if (column == QLatin1String("ADDPARA")) {
        return StudioUi::tr("加系数");
    }
    if (column == QLatin1String("SIGUNITNAMEID")) {
        return StudioUi::tr("单位");
    }
    if (column == QLatin1String("SENSITY")) {
        return StudioUi::tr("灵敏度");
    }
    if (column == QLatin1String("CALCID")) {
        return StudioUi::tr("计算编号");
    }
    if (column == QLatin1String("STOREMODE")) {
        return StudioUi::tr("存储方式");
    }
    if (column == QLatin1String("STOREPERIOD")) {
        return StudioUi::tr("存储周期");
    }
    if (column == QLatin1String("SEQINNODE")) {
        return StudioUi::tr("节点内序号");
    }
    if (column == QLatin1String("VALUEOLD")) {
        return StudioUi::tr("原值");
    }
    if (column == QLatin1String("REALVALUE")) {
        return StudioUi::tr("实时值");
    }
    if (column == QLatin1String("DVALUE")) {
        return StudioUi::tr("差值");
    }
    if (column == QLatin1String("STATUS")) {
        return StudioUi::tr("状态");
    }
    if (column == QLatin1String("BREAKLIMIT")) {
        return StudioUi::tr("越限");
    }
    if (column == QLatin1String("ABNORMALTIMES")) {
        return StudioUi::tr("异常次数");
    }
    if (column == QLatin1String("CURRENTTIMETAG")) {
        return StudioUi::tr("当前时标");
    }
    if (column == QLatin1String("LINKCTRLID")) {
        return StudioUi::tr("关联遥控");
    }
    if (column == QLatin1String("SCALE")) {
        return StudioUi::tr("标度");
    }
    if (column == QLatin1String("SCOPE")) {
        return StudioUi::tr("量程");
    }
    if (column == QLatin1String("YCMAXVALUE")) {
        return StudioUi::tr("遥测满量程");
    }
    if (column == QLatin1String("YCPROPERTYNAME")) {
        return StudioUi::tr("遥测属性名称");
    }
    if (column == QLatin1String("ALARMDELAYTIMER")) {
        return StudioUi::tr("告警延时");
    }
    if (column == QLatin1String("LOWVOLTRATING")) {
        return StudioUi::tr("低电压额定值");
    }
    if (column == QLatin1String("CHANGELESSONFLAG")) {
        return StudioUi::tr("变化率投入");
    }
    if (column == QLatin1String("MMSVARNAME")) {
        return StudioUi::tr("变量名");
    }
    if (column == QLatin1String("FUN")) {
        return StudioUi::tr("功能类型");
    }
    if (column == QLatin1String("INF")) {
        return StudioUi::tr("信息序号");
    }
    if (column == QLatin1String("YCSN")) {
        return StudioUi::tr("遥测序号");
    }
    if (column == QLatin1String("CPUADR")) {
        return StudioUi::tr("处理器地址");
    }
    if (column == QLatin1String("LINKYSID")) {
        return StudioUi::tr("关联遥设");
    }
    if (column == QLatin1String("SHORTADDR61850")) {
        return StudioUi::tr("短地址");
    }
    if (column == QLatin1String("YXSIGNALID")) {
        return StudioUi::tr("遥信编号");
    }
    if (column == QLatin1String("YXSIGNALNAME")) {
        return StudioUi::tr("遥信名称");
    }
    if (column == QLatin1String("POINTTYPE")) {
        return StudioUi::tr("点类型");
    }
    if (column == QLatin1String("CLOSEPOINTID")) {
        return StudioUi::tr("合点号");
    }
    if (column == QLatin1String("OPENPOINTID")) {
        return StudioUi::tr("分点号");
    }
    if (column == QLatin1String("CTRLBYTE")) {
        return StudioUi::tr("控制字");
    }
    if (column == QLatin1String("ALARMFLAGOPEN")) {
        return StudioUi::tr("分告警标志");
    }
    if (column == QLatin1String("ALARMFLAGCLOSE")) {
        return StudioUi::tr("合告警标志");
    }
    if (column == QLatin1String("ALARMOPENPICID")) {
        return StudioUi::tr("分告警画面");
    }
    if (column == QLatin1String("ALARMCLOSEPICID")) {
        return StudioUi::tr("合告警画面");
    }
    if (column == QLatin1String("ALARMOPENMSG")) {
        return StudioUi::tr("分告警报文");
    }
    if (column == QLatin1String("ALARMCLOSEMSG")) {
        return StudioUi::tr("合告警报文");
    }
    if (column == QLatin1String("CLOSESEQINNODE")) {
        return StudioUi::tr("合位节点内序号");
    }
    if (column == QLatin1String("OPENSEQINNODE")) {
        return StudioUi::tr("分位节点内序号");
    }
    if (column == QLatin1String("ALWAYSONOFF")) {
        return StudioUi::tr("常开常闭");
    }
    if (column == QLatin1String("OPENALWAYSONOFF")) {
        return StudioUi::tr("分位常开常闭");
    }
    if (column == QLatin1String("CLOSEALWAYSONOFF")) {
        return StudioUi::tr("合位常开常闭");
    }
    if (column == QLatin1String("ALARMCLOSECLOSEMSG")) {
        return StudioUi::tr("合到合告警报文");
    }
    if (column == QLatin1String("ALARMOPENOPENMSG")) {
        return StudioUi::tr("分到分告警报文");
    }
    if (column == QLatin1String("FILTERCOS")) {
        return StudioUi::tr("过滤变位");
    }
    if (column == QLatin1String("FILTERSOE")) {
        return StudioUi::tr("过滤事件");
    }
    if (column == QLatin1String("REALARMFLAG")) {
        return StudioUi::tr("再告警标志");
    }
    if (column == QLatin1String("SMSSENDFLAG")) {
        return StudioUi::tr("短信发送");
    }
    if (column == QLatin1String("KEEPFROMCLOSETOOTHER")) {
        return StudioUi::tr("合位保持到其他");
    }
    if (column == QLatin1String("KEEPFROMOPENTOOTHER")) {
        return StudioUi::tr("分位保持到其他");
    }
    if (column == QLatin1String("SETVALUE")) {
        return StudioUi::tr("设定值");
    }
    if (column == QLatin1String("WFSTATUS")) {
        return StudioUi::tr("五防状态");
    }
    if (column == QLatin1String("ALARMSIGNALTYPE")) {
        return StudioUi::tr("告警信号类型");
    }
    if (column == QLatin1String("ALARMTRIGGER")) {
        return StudioUi::tr("告警触发");
    }
    if (column == QLatin1String("NOFILTERSETTINGCOUNT")) {
        return StudioUi::tr("不过滤设定次数");
    }
    if (column == QLatin1String("COUNTSHOWLINKYCID")) {
        return StudioUi::tr("计数显示关联遥测");
    }
    if (column == QLatin1String("DELAYALARMONFLAG")) {
        return StudioUi::tr("延时告警投入");
    }
    if (column == QLatin1String("FILTERALARMONFLAG")) {
        return StudioUi::tr("过滤告警投入");
    }
    if (column == QLatin1String("RELATIONFAULTYX")) {
        return StudioUi::tr("关联故障遥信");
    }
    if (column == QLatin1String("SPECCOMPSIGID")) {
        return StudioUi::tr("特殊比较信号");
    }
    if (column == QLatin1String("CLOSEFUN")) {
        return StudioUi::tr("合功能类型");
    }
    if (column == QLatin1String("CLOSEINF")) {
        return StudioUi::tr("合信息序号");
    }
    if (column == QLatin1String("OPENFUN")) {
        return StudioUi::tr("分功能类型");
    }
    if (column == QLatin1String("OPENINF")) {
        return StudioUi::tr("分信息序号");
    }
    if (column == QLatin1String("CLOSECPUADR")) {
        return StudioUi::tr("合处理器地址");
    }
    if (column == QLatin1String("OPENCPUADR")) {
        return StudioUi::tr("分处理器地址");
    }
    if (column == QLatin1String("CTRLSIGNALID")) {
        return StudioUi::tr("遥控编号");
    }
    if (column == QLatin1String("CTRLSIGNALNAME")) {
        return StudioUi::tr("遥控名称");
    }
    if (column == QLatin1String("TRIPPOINTID")) {
        return StudioUi::tr("跳点号");
    }
    if (column == QLatin1String("STOPPOINTID")) {
        return StudioUi::tr("停点号");
    }
    if (column == QLatin1String("CONTROLTYPE")) {
        return StudioUi::tr("控制类型");
    }
    if (column == QLatin1String("OPERTYPE")) {
        return StudioUi::tr("操作类型");
    }
    if (column == QLatin1String("CONDITIONEXPID")) {
        return StudioUi::tr("条件表达式");
    }
    if (column == QLatin1String("CLOSEDESCRIPTION")) {
        return StudioUi::tr("合描述");
    }
    if (column == QLatin1String("TRIPDESCRIPTION")) {
        return StudioUi::tr("跳描述");
    }
    if (column == QLatin1String("SETTINGVALUE")) {
        return StudioUi::tr("整定值");
    }
    if (column == QLatin1String("TRIPSEQINNODE")) {
        return StudioUi::tr("跳节点内序号");
    }
    if (column == QLatin1String("STOPSEQINNODE")) {
        return StudioUi::tr("停节点内序号");
    }
    if (column == QLatin1String("NEEDCHECKSTATE")) {
        return StudioUi::tr("需要核对状态");
    }
    if (column == QLatin1String("NEEDWFCHECK")) {
        return StudioUi::tr("需要五防校验");
    }
    if (column == QLatin1String("YKALLOWSTOP")) {
        return StudioUi::tr("遥控允许急停");
    }
    if (column == QLatin1String("WFINVALIDYK")) {
        return StudioUi::tr("五防无效遥控");
    }
    if (column == QLatin1String("CHANNELTYPE")) {
        return StudioUi::tr("通道类型");
    }
    if (column == QLatin1String("TRIPFUN")) {
        return StudioUi::tr("跳功能类型");
    }
    if (column == QLatin1String("TRIPINF")) {
        return StudioUi::tr("跳信息序号");
    }
    if (column == QLatin1String("STOPFUN")) {
        return StudioUi::tr("停功能类型");
    }
    if (column == QLatin1String("STOPINF")) {
        return StudioUi::tr("停信息序号");
    }
    if (column == QLatin1String("TRIPCPUADR")) {
        return StudioUi::tr("跳处理器地址");
    }
    if (column == QLatin1String("STOPCPUADR")) {
        return StudioUi::tr("停处理器地址");
    }
    if (column == QLatin1String("CLOSERULEID")) {
        return StudioUi::tr("合规则");
    }
    if (column == QLatin1String("TRIPRULEID")) {
        return StudioUi::tr("跳规则");
    }
    if (column == QLatin1String("YTSTOPMMSVARNAME")) {
        return StudioUi::tr("遥调急停变量名");
    }
    if (column == QLatin1String("YMSIGNALID")) {
        return StudioUi::tr("遥脉编号");
    }
    if (column == QLatin1String("YMSIGNALNAME")) {
        return StudioUi::tr("遥脉名称");
    }
    if (column == QLatin1String("INITVALUE")) {
        return StudioUi::tr("初始值");
    }
    if (column == QLatin1String("MAXVALUE")) {
        return StudioUi::tr("最大值");
    }
    if (column == QLatin1String("CUMULATEVALUE")) {
        return StudioUi::tr("累计值");
    }
    if (column == QLatin1String("YSSIGNALID")) {
        return StudioUi::tr("遥设编号");
    }
    if (column == QLatin1String("YSSIGNALNAME")) {
        return StudioUi::tr("遥设名称");
    }
    if (column == QLatin1String("NEEDCHECKVALUE")) {
        return StudioUi::tr("需要核对值");
    }
    if (column == QLatin1String("PORTID")) {
        return StudioUi::tr("端口编号");
    }
    if (column == QLatin1String("IFOPENED")) {
        return StudioUi::tr("是否打开");
    }
    if (column == QLatin1String("PORTUSAGE")) {
        return StudioUi::tr("端口用途");
    }
    if (column == QLatin1String("PORTINSECTID")) {
        return StudioUi::tr("端口序号");
    }
    if (column == QLatin1String("MAINSLAVE")) {
        return StudioUi::tr("主从");
    }
    if (column == QLatin1String("PORTNAME")) {
        return StudioUi::tr("端口名称");
    }
    if (column == QLatin1String("PORTALIANAMEQ")) {
        return StudioUi::tr("端口别名");
    }
    if (column == QLatin1String("PORTTYPE")) {
        return StudioUi::tr("端口类型");
    }
    if (column == QLatin1String("PORTPROTOCOLID")) {
        return StudioUi::tr("端口规约");
    }
    if (column == QLatin1String("PARAASYNMODE")) {
        return StudioUi::tr("串口模式");
    }
    if (column == QLatin1String("PARAASYNBAUD")) {
        return StudioUi::tr("串口波特率");
    }
    if (column == QLatin1String("PARAASYNDATABIT")) {
        return StudioUi::tr("串口数据位");
    }
    if (column == QLatin1String("PARAASYNSTOPBIT")) {
        return StudioUi::tr("串口停止位");
    }
    if (column == QLatin1String("PARAASYNCHECKBIT")) {
        return StudioUi::tr("串口校验位");
    }
    if (column == QLatin1String("PARANETPORT")) {
        return StudioUi::tr("网络端口");
    }
    if (column == QLatin1String("PARANETADDR")) {
        return StudioUi::tr("网络地址");
    }
    if (column == QLatin1String("PARANETMASK")) {
        return StudioUi::tr("网络掩码");
    }
    if (column == QLatin1String("PARANETGATE")) {
        return StudioUi::tr("网络网关");
    }
    if (column == QLatin1String("PARANETSPEED")) {
        return StudioUi::tr("网络速率");
    }
    if (column == QLatin1String("PARANETRUNMODE")) {
        return StudioUi::tr("网络运行方式");
    }
    if (column == QLatin1String("PARACANMODE")) {
        return StudioUi::tr("控制器局域网模式");
    }
    if (column == QLatin1String("PARACANSPEED")) {
        return StudioUi::tr("控制器局域网速率");
    }
    if (column == QLatin1String("PARANETADDRB")) {
        return StudioUi::tr("B 网网络地址");
    }
    if (column == QLatin1String("PORTDESCRIPTION")) {
        return StudioUi::tr("端口说明");
    }
    if (column == QLatin1String("BOUNDNET")) {
        return StudioUi::tr("绑定网络");
    }
    if (column == QLatin1String("IFUSEFLOATIP")) {
        return StudioUi::tr("使用浮动地址");
    }
    if (column == QLatin1String("POLLINGINTV")) {
        return StudioUi::tr("轮询间隔");
    }
    if (column == QLatin1String("IDLEINTV")) {
        return StudioUi::tr("空闲间隔");
    }
    if (column == QLatin1String("ID")) {
        return StudioUi::tr("编号");
    }
    if (column == QLatin1String("PROTOCOLID")) {
        return StudioUi::tr("规约编号");
    }
    if (column == QLatin1String("PROTOCOLNAME")) {
        return StudioUi::tr("规约名称");
    }
    if (column == QLatin1String("REALPROTOCOLID")) {
        return StudioUi::tr("实际规约编号");
    }
    if (column == QLatin1String("NODEID")) {
        return StudioUi::tr("节点编号");
    }
    if (column == QLatin1String("NODENAME")) {
        return StudioUi::tr("节点名称");
    }
    if (column == QLatin1String("NODEALIANAME")) {
        return StudioUi::tr("节点别名");
    }
    if (column == QLatin1String("NODETYPE")) {
        return StudioUi::tr("节点类型");
    }
    if (column == QLatin1String("NODEIP1")) {
        return StudioUi::tr("节点地址一");
    }
    if (column == QLatin1String("NODEIP2")) {
        return StudioUi::tr("节点地址二");
    }
    if (column == QLatin1String("HOSTSLAVEPROP")) {
        return StudioUi::tr("主备属性");
    }
    if (column == QLatin1String("MAINSLAVESTATUS")) {
        return StudioUi::tr("主从状态");
    }
    if (column == QLatin1String("NODESTATUS")) {
        return StudioUi::tr("节点状态");
    }
    if (column == QLatin1String("CARD1STATUS")) {
        return StudioUi::tr("网卡一状态");
    }
    if (column == QLatin1String("CARD2STATUS")) {
        return StudioUi::tr("网卡二状态");
    }
    if (column == QLatin1String("CARD1YXID")) {
        return StudioUi::tr("网卡一遥信");
    }
    if (column == QLatin1String("CARD2YXID")) {
        return StudioUi::tr("网卡二遥信");
    }
    if (column == QLatin1String("VERSIONINFO")) {
        return StudioUi::tr("版本信息");
    }
    if (column == QLatin1String("TIMECHECKBASE")) {
        return StudioUi::tr("对时基准");
    }
    if (column == QLatin1String("HAVEGPS")) {
        return StudioUi::tr("有卫星对时");
    }
    if (column == QLatin1String("HAVEPRN")) {
        return StudioUi::tr("有打印");
    }
    if (column == QLatin1String("HAVEVQC")) {
        return StudioUi::tr("有电压无功");
    }
    if (column == QLatin1String("HAVEXDL")) {
        return StudioUi::tr("有小电流");
    }
    if (column == QLatin1String("RELATEDUNITID")) {
        return StudioUi::tr("关联装置编号");
    }
    if (column == QLatin1String("HAVEGPS_BAK")) {
        return StudioUi::tr("有备用卫星对时");
    }
    if (column == QLatin1String("PROTOCOLTYPE")) {
        return StudioUi::tr("规约类型");
    }
    if (column == QLatin1String("BDOUBLENET")) {
        return StudioUi::tr("双网标志");
    }
    if (column == QLatin1String("GPSTYPE")) {
        return StudioUi::tr("对时类型");
    }
    if (column == QLatin1String("NODEIP3")) {
        return StudioUi::tr("节点地址三");
    }
    if (column == QLatin1String("CARD3YXID")) {
        return StudioUi::tr("网卡三遥信");
    }
    if (column == QLatin1String("SERVERLINKYD")) {
        return StudioUi::tr("服务器连接远动");
    }
    if (column == QLatin1String("DOUBLEMAINORMAINSLAVE")) {
        return StudioUi::tr("双主或主备");
    }
    if (column == QLatin1String("INITTIME")) {
        return StudioUi::tr("初始化时间");
    }
    if (column == QLatin1String("USEALLCLOCK")) {
        return StudioUi::tr("使用全部时钟");
    }
    if (column == QLatin1String("CLOCKINFOFILEID")) {
        return StudioUi::tr("时钟信息文件");
    }
    if (column == QLatin1String("SWITCHINFOFILEID")) {
        return StudioUi::tr("切换信息文件");
    }
    if (column == QLatin1String("ABFLAG")) {
        return StudioUi::tr("主备标志");
    }
    if (column == QLatin1String("MAINPORTSEQINSECT")) {
        return StudioUi::tr("主端口在区段序号");
    }
    if (column == QLatin1String("SLAVEPORTSEQINSECT")) {
        return StudioUi::tr("从端口在区段序号");
    }
    if (column == QLatin1String("PERSONID")) {
        return StudioUi::tr("人员编号");
    }
    if (column == QLatin1String("PERSONNAME")) {
        return StudioUi::tr("人员名称");
    }
    if (column == QLatin1String("USERGROUPID")) {
        return StudioUi::tr("用户组编号");
    }
    if (column == QLatin1String("USERAUTHORITY")) {
        return StudioUi::tr("用户权限");
    }
    if (column == QLatin1String("PASSWORD")) {
        return StudioUi::tr("口令");
    }
    if (column == QLatin1String("EMPLOYEE")) {
        return StudioUi::tr("工号");
    }
    if (column == QLatin1String("USERROLEID")) {
        return StudioUi::tr("用户角色");
    }
    if (column == QLatin1String("WFAUTHORITY")) {
        return StudioUi::tr("五防权限");
    }
    if (column == QLatin1String("ALLOWOPER")) {
        return StudioUi::tr("允许操作");
    }
    if (column == QLatin1String("ALLOWMON")) {
        return StudioUi::tr("允许监视");
    }
    if (column == QLatin1String("MONITORAUTHORITYBASE")) {
        return StudioUi::tr("监视权限基值");
    }
    if (column == QLatin1String("WFAUTHORITYBASE")) {
        return StudioUi::tr("五防权限基值");
    }
    if (column == QLatin1String("WFAUTHORITYEXPAND")) {
        return StudioUi::tr("五防权限扩展");
    }
    if (column == QLatin1String("MONITORAUTHORITYEXPAND")) {
        return StudioUi::tr("监视权限扩展");
    }
    if (column == QLatin1String("USERGROUPNAME")) {
        return StudioUi::tr("用户组名称");
    }
    if (column == QLatin1String("USERGROUPAUTHORITY")) {
        return StudioUi::tr("用户组权限");
    }
    if (column == QLatin1String("SAMEAUTHORITY")) {
        return StudioUi::tr("相同权限");
    }
    if (column == QLatin1String("SUPERUSERGROUP")) {
        return StudioUi::tr("超级用户组");
    }
    if (column == QLatin1String("GROUPAUTHORITY")) {
        return StudioUi::tr("组权限");
    }
    if (column == QLatin1String("UNITMODELNAME")) {
        return StudioUi::tr("装置型号");
    }
    if (column == QLatin1String("UNITTYPE")) {
        return StudioUi::tr("单元类型");
    }
    if (column == QLatin1String("VIRTUALFLAG")) {
        return StudioUi::tr("虚装置标志");
    }
    if (column == QLatin1String("COMPANYNAME")) {
        return StudioUi::tr("装置厂家");
    }
    if (column == QLatin1String("SERVERNAME61850")) {
        return StudioUi::tr("61850 服务名");
    }
    if (column == QLatin1String("ICDFILE")) {
        return StudioUi::tr("ICD 文件");
    }
    const QByteArray key = column.toLatin1();
    const ColumnWord *end = kColumnWords + sizeof(kColumnWords) / sizeof(kColumnWords[0]);
    const ColumnWord *found = std::lower_bound(
        kColumnWords, end, key.constData(),
        [](const ColumnWord &word, const char *name) { return qstrcmp(word.column, name) < 0; });
    if (found != end && qstrcmp(found->column, key.constData()) == 0) {
        return StudioUi::tr(found->label);
    }
    /* 词表里也没有的列直接显示原列名，不显示含糊的占位文字。 */
    return column;
}

QString tableLabel(const QString& table) {
    if (table == QLatin1String("CFGSITE")) {
        return StudioUi::tr("厂站");
    }
    if (table == QLatin1String("CFGBAY")) {
        return StudioUi::tr("间隔");
    }
    if (table == QLatin1String("CFGEQUIP")) {
        return StudioUi::tr("设备");
    }
    if (table == QLatin1String("RTUNITINFO")) {
        return StudioUi::tr("装置");
    }
    if (table == QLatin1String("RTANALOG")) {
        return StudioUi::tr("遥测");
    }
    if (table == QLatin1String("RTDIGITAL")) {
        return StudioUi::tr("遥信");
    }
    if (table == QLatin1String("RTCONTROL")) {
        return StudioUi::tr("遥控");
    }
    if (table == QLatin1String("RTPOWER")) {
        return StudioUi::tr("遥脉");
    }
    if (table == QLatin1String("ARPSET")) {
        return StudioUi::tr("遥设");
    }
    if (table == QLatin1String("CFGCOMMPORT")) {
        return StudioUi::tr("前置端口");
    }
    if (table == QLatin1String("PROTOCOLS")) {
        return StudioUi::tr("规约");
    }
    if (table == QLatin1String("RTNODEINFO")) {
        return StudioUi::tr("节点");
    }
    if (table == QLatin1String("CFGSYSUSER")) {
        return StudioUi::tr("用户");
    }
    if (table == QLatin1String("CFGSYSUSERGROUP")) {
        return StudioUi::tr("用户组");
    }
    if (table == QLatin1String("STDUSERGROUPAUTHORITY")) {
        return StudioUi::tr("标准组权限");
    }
    if (table == QLatin1String("CFGUNITMODEL")) {
        return StudioUi::tr("二次设备模板");
    }
    if (table == QLatin1String("SYSINFOTABLE")) {
        return StudioUi::tr("系统参数");
    }
    if (table == QLatin1String("WFHOSTCFG")) {
        return StudioUi::tr("五防通讯");
    }
    if (table == QLatin1String("LDTABLE61850")) {
        return StudioUi::tr("61850 逻辑设备");
    }
    if (table == QLatin1String("RCBTABLE61850")) {
        return StudioUi::tr("61850 报告控制块");
    }
    if (table == QLatin1String("SGCBTABLE61850")) {
        return StudioUi::tr("61850 定值控制块");
    }
    if (table == QLatin1String("GOCBTABLE61850")) {
        return StudioUi::tr("61850 GOOSE 控制块");
    }
    if (table == QLatin1String("VARASSOCTABLE61850")) {
        return StudioUi::tr("61850 变量关联");
    }
    if (table == QLatin1String("SOEASSOCTABLE61850")) {
        return StudioUi::tr("61850 SOE 关联");
    }
    if (table == QLatin1String("AGVCADJUSTOBJ")) {
        return StudioUi::tr("AGVC 调节对象");
    }
    if (table == QLatin1String("CFGAGVCPARAM")) {
        return StudioUi::tr("AGVC 控制参数");
    }
    if (table == QLatin1String("CFGAGVCUNIT")) {
        return StudioUi::tr("AGVC 可控机组");
    }
    if (table == QLatin1String("CFGAGVCVIRTUAL")) {
        return StudioUi::tr("AGVC 虚装置映射");
    }
    return table;
}

}  // namespace studio
}  // namespace arp

