#include "aligned_record.h"

namespace arp {
namespace proto_page {

#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)

const char* monitorModuleLabel(MonitorModule module) {
    return proto_debug::moduleName(module);
}

const char* messageCategoryLabel(MessageCategory category) {
    return proto_debug::categoryName(category);
}

const char* messageDirectionLabel(MessageDirection direction) {
    return proto_debug::directionName(direction);
}

QString formatRecordTime(const QDateTime& time) {
    return proto_debug::formatRecordTime(time);
}

QString formatHexText(const QByteArray& raw) {
    return proto_debug::formatHex(raw);
}

QString formatDualNetColumn(const DualNetChannel& channel) {
    return proto_debug::formatDualNetStatus(channel);
}

QString formatDualNetSummary(const DualNetChannel& channel) {
    return proto_debug::formatDualNetStatus(channel);
}

MonitorRecord makeEmptyRecord() {
    return MonitorRecord();
}

#else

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

MonitorRecord::MonitorRecord()
    : time(),
      direction(kDirReceive),
      module(kModuleFrontProtocol),
      dualNet(),
      category(kCatRaw),
      raw(),
      hexText() {
}

const char* monitorModuleLabel(MonitorModule module) {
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

const char* messageCategoryLabel(MessageCategory category) {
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
    case kCatCount:
        break;
    }
    return "未知类别";
}

const char* messageDirectionLabel(MessageDirection direction) {
    switch (direction) {
    case kDirReceive:
        return "接收";
    case kDirSend:
        return "发送";
    }
    return "未知方向";
}

QString formatHexText(const QByteArray& raw) {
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

void appendField(QString* text, const char* label, qint64 value) {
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

QString formatDualNetInternal(const DualNetChannel& channel) {
    QString text;
    appendField(&text, "双网", channel.bDoubleNet);
    appendField(&text, "AB标志", channel.abFlag);
    appendField(&text, "A网通道", channel.card1Status);
    appendField(&text, "B网通道", channel.card2Status);
    appendField(&text, "端口绑定", channel.boundNet);
    appendField(&text, "端口打开", channel.ifOpened);
    return text;
}

}  // namespace

QString formatDualNetColumn(const DualNetChannel& channel) {
    return formatDualNetInternal(channel);
}

QString formatDualNetSummary(const DualNetChannel& channel) {
    QString text = QString::fromUtf8("A/B 通道：");
    text.append(formatDualNetInternal(channel));
    return text;
}

MonitorRecord makeEmptyRecord() {
    return MonitorRecord();
}

#endif

}  // namespace proto_page
}  // namespace arp
