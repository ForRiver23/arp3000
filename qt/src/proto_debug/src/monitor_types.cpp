#include "arp/proto_debug/monitor_types.h"

namespace arp {
namespace proto_debug {
namespace {

QString failedParseNote() {
    return QString::fromUtf8("解析失败，已保留十六进制原文");
}

}  // namespace

PortNodeRef::PortNodeRef() {
    clear();
}

void PortNodeRef::clear() {
    portId = -1;
    portLogicId = -1;
    portInSectId = -1;
    nodeId = -1;
    nodeAliaId = -1;
    sectId = -1;
    protocolId = -1;
    portModelId = -1;
}

DualNetChannel::DualNetChannel() {
    clear();
}

void DualNetChannel::clear() {
    bDoubleNet = -1;
    abFlag = -1;
    card1Status = -1;
    card2Status = -1;
    boundNet = -1;
    ifOpened = -1;
}

PortStatus::PortStatus()
    : portId(-1), link(kPortLinkUnknown), downSince(), receivedTotal(-1), sentTotal(-1), time() {}

DebugRecord::DebugRecord()
    : time(),
      direction(kDirReceive),
      module(kModuleFrontProtocol),
      dualNet(),
      category(kCatRaw),
      endpoint(),
      raw(),
      hexText(),
      briefParse(),
      parseOk(false),
      iec61850(false),
      iec61850Item(kIec61850YcChange),
      profile(kProfileNormal),
      peerEndpoint() {
    briefParse = failedParseNote();
}

ObservedDraft::ObservedDraft()
    : time(),
      direction(kDirReceive),
      module(kModuleFrontProtocol),
      dualNet(),
      category(kCatRaw),
      endpoint(),
      raw(),
      hexText(),
      briefParse(),
      parseOk(false),
      iec61850(false),
      iec61850Item(kIec61850YcChange),
      profile(kProfileNormal),
      peerEndpoint() {
}

const char* moduleName(MonitorModule module) {
    switch (module) {
    case kModuleServer:
        return "服务器";
    case kModuleRealtimeDb:
        return "实时库";
    case kModuleClient:
        return "客户端";
    case kModuleOnlineDbEdit:
        return "在线改库";
    case kModuleWfKeyComm:
        return "五防钥匙通讯";
    case kModuleFrontProtocol:
        return "前置规约";
    case kModuleCount:
        break;
    }
    return "未知模块";
}

const char* categoryName(MessageCategory category) {
    switch (category) {
    case kCatYc:
        return "遥测";
    case kCatYx:
        return "遥信";
    case kCatYm:
        return "遥脉";
    case kCatCommand:
        return "命令";
    case kCatYxChange:
        return "遥信变位";
    case kCatSoe:
        return "SOE";
    case kCatSelfCheck:
        return "自检";
    case kCatProtectEvent:
        return "保护事件";
    case kCatRaw:
        return "原始数据";
    case kCatDirectAChannelTest:
        return "A网通道测试";
    case kCatDirectBChannelTest:
        return "B网通道测试";
    case kCatDirectGeneral:
        return "一般数据";
    case kCatCount:
        break;
    }
    return "未知类别";
}

const char* directionName(MessageDirection direction) {
    switch (direction) {
    case kDirReceive:
        return "接收";
    case kDirSend:
        return "发送";
    }
    return "未知方向";
}

const char* iec61850DebugItemName(Iec61850DebugItem item) {
    switch (item) {
    case kIec61850YcChange:
        return "遥测变化";
    case kIec61850YcGi:
        return "遥测总召";
    case kIec61850YxChange:
        return "遥信变化";
    case kIec61850YxGi:
        return "遥信总召";
    case kIec61850Command:
        return "命令";
    case kIec61850DebugCount:
        break;
    }
    return "未知调试项";
}

const char* profileName(WatchProfile profile) {
    switch (profile) {
    case kProfileNormal:
        return "常规";
    case kProfileDirectDevice:
        return "直连装置";
    case kProfileDirectIec103:
        return "直连103";
    }
    return "未知配置";
}

bool isDirectOnlyCategory(MessageCategory category) {
    return category == kCatDirectAChannelTest
        || category == kCatDirectBChannelTest
        || category == kCatDirectGeneral;
}

bool isDirectProfile(WatchProfile profile) {
    return profile == kProfileDirectDevice || profile == kProfileDirectIec103;
}

QString formatHex(const QByteArray& raw) {
    static const char kDigits[] = "0123456789ABCDEF";
    QString text;
    const int size = raw.size();
    if (size <= 0) {
        return text;
    }
    text.reserve(size * 3);
    for (int i = 0; i < size; ++i) {
        if (i > 0) {
            text.append(QLatin1Char(' '));
        }
        const unsigned char byte = static_cast<unsigned char>(raw.at(i));
        text.append(QLatin1Char(kDigits[byte >> 4]));
        text.append(QLatin1Char(kDigits[byte & 0x0F]));
    }
    return text;
}

QString formatRecordTime(const QDateTime& time) {
    if (!time.isValid()) {
        return QString::fromUtf8("时间无效");
    }
    return time.toString(QLatin1String("yyyy-MM-dd HH:mm:ss.zzz"));
}

namespace {

void appendStatus(QString* text, const char* label, qint64 value) {
    if (text == 0 || label == 0) {
        return;
    }
    if (!text->isEmpty()) {
        text->append(QLatin1Char(' '));
    }
    text->append(QString::fromUtf8(label));
    text->append(QLatin1Char('='));
    if (value < 0) {
        text->append(QString::fromUtf8("未上送"));
        return;
    }
    text->append(QString::number(value));
}

}  // namespace

QString formatDualNetStatus(const DualNetChannel& channel) {
    QString text;
    appendStatus(&text, "双网", channel.bDoubleNet);
    appendStatus(&text, "AB标志", channel.abFlag);
    appendStatus(&text, "A网通道", channel.card1Status);
    appendStatus(&text, "B网通道", channel.card2Status);
    appendStatus(&text, "端口绑定", channel.boundNet);
    appendStatus(&text, "端口打开", channel.ifOpened);
    return text;
}

void retainOriginal(DebugRecord* record) {
    if (record == 0) {
        return;
    }
    if (!record->raw.isEmpty()) {
        record->hexText = formatHex(record->raw);
    }
    if (record->parseOk && !record->briefParse.isEmpty()) {
        return;
    }
    record->parseOk = false;
    if (record->briefParse.isEmpty()) {
        record->briefParse = failedParseNote();
    }
}

DebugRecord sealObserved(const ObservedDraft& draft) {
    DebugRecord record;
    record.time = draft.time;
    record.direction = draft.direction;
    record.module = draft.module;
    record.dualNet = draft.dualNet;
    record.category = draft.category;
    record.endpoint = draft.endpoint;
    record.raw = draft.raw;
    record.hexText = draft.hexText;
    record.briefParse = draft.briefParse;
    record.parseOk = draft.parseOk;
    record.iec61850 = draft.iec61850;
    record.iec61850Item = draft.iec61850Item;
    record.profile = draft.profile;
    record.peerEndpoint = draft.peerEndpoint;
    retainOriginal(&record);
    return record;
}

}  // namespace proto_debug
}  // namespace arp
