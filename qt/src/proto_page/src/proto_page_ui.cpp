#include "arp/proto_page/proto_page_ui.h"

#include <QDateTime>

namespace arp {
namespace proto_page {
namespace {

QString trPage(const char* sourceText) {
    ProtoPageUi context;
    return context.tr(sourceText);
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
    case kCatDirectAChannelTest:
        return trPage("A网通道测试");
    case kCatDirectBChannelTest:
        return trPage("B网通道测试");
    case kCatDirectGeneral:
        return trPage("一般数据");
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
    return time.toLocalTime().toString(QLatin1String("yyyy-MM-dd HH:mm:ss.zzz"));
}

QString ProtoPageUi::dualNetValueText(qint64 value) {
    if (value < 0) {
        return trPage("未上报");
    }
    return QString::number(value);
}

QString ProtoPageUi::boundNetText(qint64 value) {
    if (value == 1) {
        return netName(1);
    }
    if (value == 2) {
        return netName(2);
    }
    return dualNetValueText(value);
}

QString ProtoPageUi::netName(int net) {
    return net == 2 ? trPage("B网") : trPage("A网");
}

QString ProtoPageUi::portText(qint64 portId) {
    return portId < 0 ? QString() : QString::number(portId);
}

QString ProtoPageUi::parseText(const MonitorRecord& record) {
    return record.parseOk ? record.briefParse : trPage("未解析");
}

QString ProtoPageUi::noSourceText() {
    return trPage("未接入实时库，没有报文来源");
}

QString ProtoPageUi::sourceText(bool connected) {
    return connected ? trPage("已连上前置进程") : trPage("前置进程未连上，每秒重试");
}

QString ProtoPageUi::demoWindowTitle() {
    return trPage("报文监视");
}

}  // namespace proto_page
}  // namespace arp
