#include "arp/proto_page/proto_page_ui.h"

#include <QDateTime>

namespace arp {
namespace proto_page {
namespace {

QString trPage(const char* sourceText) {
    ProtoPageUi context;
    return context.tr(sourceText);
}

void appendField(QString* text, const char* labelKey, qint64 value) {
    if (text == 0) {
        return;
    }
    if (!text->isEmpty()) {
        text->append(QLatin1Char(' '));
    }
    text->append(trPage(labelKey));
    text->append(QLatin1Char('='));
    if (value < 0) {
        text->append(trPage("未上报"));
        return;
    }
    text->append(QString::number(value));
}

QString formatDualNetFields(const DualNetChannel& channel) {
    QString text;
    appendField(&text, "双网", channel.bDoubleNet);
    appendField(&text, "主备标志", channel.abFlag);
    appendField(&text, "甲网通道", channel.card1Status);
    appendField(&text, "乙网通道", channel.card2Status);
    appendField(&text, "端口绑定", channel.boundNet);
    appendField(&text, "端口打开", channel.ifOpened);
    return text;
}

}  // namespace

QString ProtoPageUi::moduleText(MonitorModule module) {
    switch (module) {
    case kModuleServer:
        return trPage("服务器");
    case kModuleRealtimeDb:
        return trPage("实时库");
    case kModuleClient:
        return trPage("客户端");
    case kModuleOnlineDbEdit:
        return trPage("在线改库");
    case kModuleWfKeyComm:
        return trPage("五防钥匙通讯");
    case kModuleFrontProtocol:
        return trPage("前置规约");
    default:
        break;
    }
    return trPage("未知模块");
}

QString ProtoPageUi::categoryText(MessageCategory category) {
    switch (category) {
    case kCatYc:
        return trPage("遥测");
    case kCatYx:
        return trPage("遥信");
    case kCatYm:
        return trPage("遥脉");
    case kCatCommand:
        return trPage("命令");
    case kCatYxChange:
        return trPage("变位");
    case kCatSoe:
        return trPage("顺序事件");
    case kCatSelfCheck:
        return trPage("自检");
    case kCatProtectEvent:
        return trPage("保护事件");
    case kCatRaw:
        return trPage("原始数据");
#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)
    case proto_debug::kCatDirectAChannelTest:
        return trPage("甲网通道测试");
    case proto_debug::kCatDirectBChannelTest:
        return trPage("乙网通道测试");
    case proto_debug::kCatDirectGeneral:
        return trPage("一般数据");
#endif
    default:
        break;
    }
    return trPage("未知类别");
}

QString ProtoPageUi::directionText(MessageDirection direction) {
    switch (direction) {
    case kDirReceive:
        return trPage("接收");
    case kDirSend:
        return trPage("发送");
    default:
        break;
    }
    return trPage("未知方向");
}

QString ProtoPageUi::recordTimeText(const QDateTime& time) {
    if (!time.isValid()) {
        return trPage("时间无效");
    }
    return time.toString(QLatin1String("yyyy-MM-dd HH:mm:ss.zzz"));
}

QString ProtoPageUi::dualNetColumnText(const DualNetChannel& channel) {
    return formatDualNetFields(channel);
}

QString ProtoPageUi::dualNetSummaryText(const DualNetChannel& channel) {
    QString text = trPage("双网通道：");
    text.append(formatDualNetFields(channel));
    return text;
}

QString ProtoPageUi::demoWindowTitle() {
    return trPage("报文监视");
}

QString ProtoPageUi::dualNetBarTitle() {
    return trPage("双网通道状态");
}

QString ProtoPageUi::noSelectionText() {
    return trPage("未选择记录");
}

}  // namespace proto_page
}  // namespace arp
