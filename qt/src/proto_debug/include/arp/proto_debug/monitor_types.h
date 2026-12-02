#ifndef ARP_PROTO_DEBUG_MONITOR_TYPES_H
#define ARP_PROTO_DEBUG_MONITOR_TYPES_H

#include "arp/proto_debug/export.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace proto_debug {

// 过滤器和约束里用负数表示“不限”。
const int kMatchAny = -1;

// 直连 103 的监视配置只保留这一项。单位毫秒。不生成链路报文。
const int kDirect103DefaultSendIntervalMs = 500;

// 监视对象。对应 NS3000 报文监视的模块，不是通信进程本身。
enum MonitorModule {
    kModuleServer = 0,         // 服务器
    kModuleRealtimeDb = 1,     // 实时库
    kModuleClient = 2,         // 客户端
    kModuleOnlineDbEdit = 3,   // 在线改库
    kModuleWfKeyComm = 4,      // 五防钥匙通讯
    kModuleFrontProtocol = 5,  // 前置规约
    kModuleCount = 6
};

// 前九类是通用报文。后三类只属于直连装置。
enum MessageCategory {
    kCatYc = 0,                   // 遥测
    kCatYx = 1,                   // 遥信
    kCatYm = 2,                   // 遥脉
    kCatCommand = 3,              // 命令
    kCatYxChange = 4,             // 遥信变位
    kCatSoe = 5,                  // SOE
    kCatSelfCheck = 6,            // 自检
    kCatProtectEvent = 7,         // 保护事件
    kCatRaw = 8,                  // 原始数据
    kCatDirectAChannelTest = 9,   // A网通道测试
    kCatDirectBChannelTest = 10,  // B网通道测试
    kCatDirectGeneral = 11,       // 一般数据
    kCatCount = 12
};

enum MessageDirection {
    kDirReceive = 0,  // 接收
    kDirSend = 1      // 发送
};

// 61850 调试输出项。只决定是否收录，默认全部关闭。
enum Iec61850DebugItem {
    kIec61850YcChange = 0,  // 遥测变化
    kIec61850YcGi = 1,      // 遥测总召
    kIec61850YxChange = 2,  // 遥信变化
    kIec61850YxGi = 3,      // 遥信总召
    kIec61850Command = 4,   // 命令
    kIec61850DebugCount = 5
};

// 监视配置档。直连 103 不是新的规约类，只表示配置里仅保留发送间隔。
enum WatchProfile {
    kProfileNormal = 0,
    kProfileDirectDevice = 1,
    kProfileDirectIec103 = 2
};

// 端口或节点引用。编号对应已有表，-1 表示这条记录没有该编号。
struct ARP_PROTO_DEBUG_EXPORT PortNodeRef {
    qint64 portId;        // CFGCOMMPORT.PORTID
    qint64 portLogicId;   // CFGCOMMPORT.PORTLOGICID
    qint64 portInSectId;  // CFGCOMMPORT.PORTINSECTID 或 PORTMODEL.PORTINSECTID
    qint64 nodeId;        // RTNODEINFO.NODEID
    qint64 nodeAliaId;    // RTNODEINFO.NODEALIAID，也用于端口和板卡
    qint64 sectId;        // CFGSECTION.SECTID
    qint64 protocolId;    // PROTOCOLS / STDPROTOCOL 的规约编号，调用方照已有库填写
    qint64 portModelId;   // PORTMODEL.ID

    PortNodeRef();
    void clear();
};

// 双网通道状态。不是新表，只保存端口和节点上已有列的原值。
// A 网通道对应 RTNODEINFO.CARD1STATUS，B 网通道对应 RTNODEINFO.CARD2STATUS。
// 报文落在哪张网看 CFGCOMMPORT.BOUNDNET，是否双网看 RTNODEINFO.BDOUBLENET。
// -1 表示这条记录没有带上该列。本库不把原值改写成另一套状态码。
struct ARP_PROTO_DEBUG_EXPORT DualNetChannel {
    qint64 bDoubleNet;   // RTNODEINFO.BDOUBLENET
    qint64 abFlag;       // RTNODEINFO.ABFLAG
    qint64 card1Status;  // RTNODEINFO.CARD1STATUS
    qint64 card2Status;  // RTNODEINFO.CARD2STATUS
    qint64 boundNet;     // CFGCOMMPORT.BOUNDNET
    qint64 ifOpened;     // CFGCOMMPORT.IFOPENED

    DualNetChannel();
    void clear();
};

// 一条监视记录。解析失败时 raw 和 hexText 仍保留。
// 没有遥测值、遥信状态等实时量字段，调试开关无法改写运行值。
struct ARP_PROTO_DEBUG_EXPORT DebugRecord {
    QDateTime time;
    MessageDirection direction;
    MonitorModule module;
    DualNetChannel dualNet;
    MessageCategory category;
    PortNodeRef endpoint;
    QByteArray raw;
    QString hexText;
    QString briefParse;
    bool parseOk;
    bool iec61850;
    Iec61850DebugItem iec61850Item;
    WatchProfile profile;
    // 对端网络地址/串口端点（如 IP:Port），用于多连接调度口与采集口区分来源，缺省为空。
    QString peerEndpoint;

    DebugRecord();
};

// 已观察到的报文。本库只封存，不构造待发送帧。
struct ARP_PROTO_DEBUG_EXPORT ObservedDraft {
    QDateTime time;
    MessageDirection direction;
    MonitorModule module;
    DualNetChannel dualNet;
    MessageCategory category;
    PortNodeRef endpoint;
    QByteArray raw;
    QString hexText;
    QString briefParse;
    bool parseOk;
    bool iec61850;
    Iec61850DebugItem iec61850Item;
    WatchProfile profile;
    QString peerEndpoint;

    ObservedDraft();
};

// 端口的通断（报文监视页的端口树画状态灯、写断了多久用）。
enum PortLinkState {
    kPortLinkUnknown = 0,  // 不知道：发布方没给，或监视通道断了
    kPortLinkUp = 1,       // 通：规约链路已建立
    kPortLinkDown = 2      // 断：规约链路没建立（连不上、超时、对端断开、端口没起来）
};

// 一个端口的状态。不是报文，不进报文列表：前置在订阅方连上时先发全部端口的，之后状态变化时再发
// （见 README「端口状态」）。
struct ARP_PROTO_DEBUG_EXPORT PortStatus {
    qint64 portId;          // CFGCOMMPORT.PORTID
    PortLinkState link;
    QDateTime downSince;    // link 为断时断开的起始时刻；通或不知道时无效
    qint64 receivedTotal;   // 前置启动以来收到的帧数（与报文记录一一对应），-1 为没给
    qint64 sentTotal;       // 前置启动以来发出的帧数，-1 为没给
    QDateTime time;         // 发布方记下这份状态的时刻

    PortStatus();
};

ARP_PROTO_DEBUG_EXPORT const char* moduleName(MonitorModule module);
ARP_PROTO_DEBUG_EXPORT const char* categoryName(MessageCategory category);
ARP_PROTO_DEBUG_EXPORT const char* directionName(MessageDirection direction);
ARP_PROTO_DEBUG_EXPORT const char* iec61850DebugItemName(Iec61850DebugItem item);
ARP_PROTO_DEBUG_EXPORT const char* profileName(WatchProfile profile);

ARP_PROTO_DEBUG_EXPORT bool isDirectOnlyCategory(MessageCategory category);
ARP_PROTO_DEBUG_EXPORT bool isDirectProfile(WatchProfile profile);

// 空格分隔的大写十六进制。不修改 raw。
ARP_PROTO_DEBUG_EXPORT QString formatHex(const QByteArray& raw);
ARP_PROTO_DEBUG_EXPORT QString formatRecordTime(const QDateTime& time);

// 展示 A/B 双网通道。只拼已有列的原值，缺列时写“未上送”。
ARP_PROTO_DEBUG_EXPORT QString formatDualNetStatus(const DualNetChannel& channel);

// 补齐十六进制原文。解析失败或解析说明为空时保留原文，不把记录作废。
ARP_PROTO_DEBUG_EXPORT void retainOriginal(DebugRecord* record);

// 拷贝草稿并封存。不修改草稿里的原始字节。
ARP_PROTO_DEBUG_EXPORT DebugRecord sealObserved(const ObservedDraft& draft);

}  // namespace proto_debug
}  // namespace arp

#endif
