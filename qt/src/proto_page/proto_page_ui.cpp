#include "proto_page_ui.h"

#include <QCoreApplication>
#include <QDateTime>

namespace arp {
namespace proto_page {
namespace {

QString trUi(const char* text) {
    return QCoreApplication::translate("ProtoPageUi", text);
}

void appendField(QString* text, const char* label, qint64 value) {
    if (text == 0) {
        return;
    }
    if (!text->isEmpty()) {
        text->append(QLatin1Char(' '));
    }
    text->append(trUi(label));
    text->append(QLatin1Char('='));
    if (value < 0) {
        text->append(trUi("未上送"));
        return;
    }
    text->append(QString::number(value));
}

QString formatDualNetFields(const DualNetChannel& channel) {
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

QString ProtoPageUi::moduleText(MonitorModule module) {
    switch (module) {
    case kModuleServer:
        return trUi("服务器");
    case kModuleRealtimeDb:
        return trUi("实时库");
    case kModuleClient:
        return trUi("客户端");
    case kModuleOnlineDbEdit:
        return trUi("在线改库");
    case kModuleWfKeyComm:
        return trUi("五防钥匙通讯");
    case kModuleFrontProtocol:
        return trUi("前置规约");
    default:
        break;
    }
    return trUi("未知模块");
}

QString ProtoPageUi::categoryText(MessageCategory category) {
    switch (category) {
    case kCatYc:
        return trUi("遥测");
    case kCatYx:
        return trUi("遥信");
    case kCatYm:
        return trUi("遥脉");
    case kCatCommand:
        return trUi("命令");
    case kCatYxChange:
        return trUi("遥信变位");
    case kCatSoe:
        return trUi("SOE");
    case kCatSelfCheck:
        return trUi("自检");
    case kCatProtectEvent:
        return trUi("保护事件");
    case kCatRaw:
        return trUi("原始数据");
#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)
    case proto_debug::kCatDirectAChannelTest:
        return trUi("A网通道测试");
    case proto_debug::kCatDirectBChannelTest:
        return trUi("B网通道测试");
    case proto_debug::kCatDirectGeneral:
        return trUi("一般数据");
#endif
    default:
        break;
    }
    return trUi("未知类别");
}

QString ProtoPageUi::directionText(MessageDirection direction) {
    switch (direction) {
    case kDirReceive:
        return trUi("接收");
    case kDirSend:
        return trUi("发送");
    default:
        break;
    }
    return trUi("未知方向");
}

QString ProtoPageUi::recordTimeText(const QDateTime& time) {
    if (!time.isValid()) {
        return trUi("时间无效");
    }
    return time.toString(QLatin1String("yyyy-MM-dd HH:mm:ss.zzz"));
}

QString ProtoPageUi::dualNetColumnText(const DualNetChannel& channel) {
    return formatDualNetFields(channel);
}

QString ProtoPageUi::dualNetSummaryText(const DualNetChannel& channel) {
    QString text = trUi("A/B 通道：");
    text.append(formatDualNetFields(channel));
    return text;
}

QString ProtoPageUi::demoWindowTitle() {
    return trUi("报文监视页演示");
}

QString ProtoPageUi::dualNetBarTitle() {
    return trUi("双网通道状态");
}

QString ProtoPageUi::noSelectionText() {
    return trUi("未选择记录");
}

}  // namespace proto_page
}  // namespace arp
