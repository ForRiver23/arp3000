#include "arp/proto_page/proto_page_ui.h"

#include "arp/proto_page/port_directory.h"
#include "arp/ui/status_tone.h"

#include <QDateTime>
#include <QStringList>

namespace arp {
namespace proto_page {
namespace {

// 记录说解析不了时 proto_debug 填的说明（retainOriginal）本身已经以「解析失败」开头，不再加前缀。
// 这是记录里的原文，不是界面源串。
const char kFailedPrefix[] = "解析失败";

}  // namespace

QString ProtoPageUi::moduleText(MonitorModule module) {
    switch (module) {
    case kModuleServer:
        return tr("服务器");
    case kModuleRealtimeDb:
        return tr("实时库");
    case kModuleClient:
        return tr("客户端");
    case kModuleOnlineDbEdit:
        return tr("在线改库");
    case kModuleWfKeyComm:
        return tr("五防钥匙通讯");
    case kModuleFrontProtocol:
        return tr("前置规约");
    default:
        break;
    }
    return tr("未知模块");
}

QString ProtoPageUi::categoryText(MessageCategory category) {
    switch (category) {
    case kCatYc:
        return tr("遥测");
    case kCatYx:
        return tr("遥信");
    case kCatYm:
        return tr("遥脉");
    case kCatCommand:
        return tr("命令");
    case kCatYxChange:
        return tr("遥信变位");
    case kCatSoe:
        return tr("SOE");
    case kCatSelfCheck:
        return tr("自检");
    case kCatProtectEvent:
        return tr("保护事件");
    case kCatRaw:
        return tr("原始数据");
    case kCatDirectAChannelTest:
        return tr("A网通道测试");
    case kCatDirectBChannelTest:
        return tr("B网通道测试");
    case kCatDirectGeneral:
        return tr("一般数据");
    default:
        break;
    }
    return tr("未知类别");
}

QString ProtoPageUi::directionText(MessageDirection direction) {
    switch (direction) {
    case kDirReceive:
        return tr("接收");
    case kDirSend:
        return tr("发送");
    default:
        break;
    }
    return tr("未知方向");
}

QString ProtoPageUi::directionMark(MessageDirection direction) {
    return direction == kDirSend ? tr("← 发") : tr("→ 收");
}

QColor ProtoPageUi::directionColor(MessageDirection direction) {
    // 收用检修色的深字（深蓝），发用深绿：白底上都看得清，色弱也分得开。
    if (direction == kDirSend) {
        return QColor(0, 110, 40);
    }
    return ui::StatusColors::paperForeground(ui::StatusTone::Maintenance, true);
}

QString ProtoPageUi::recordTimeText(const QDateTime &time) {
    if (!time.isValid()) {
        return tr("时间无效");
    }
    return time.toLocalTime().toString(QStringLiteral("HH:mm:ss.zzz"));
}

QString ProtoPageUi::recordDayTimeText(const QDateTime &time) {
    if (!time.isValid()) {
        return tr("时间无效");
    }
    return time.toLocalTime().toString(QStringLiteral("MM-dd HH:mm:ss.zzz"));
}

QString ProtoPageUi::recordFullTimeText(const QDateTime &time) {
    if (!time.isValid()) {
        return tr("时间无效");
    }
    return time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

QString ProtoPageUi::dualNetValueText(qint64 value) {
    if (value < 0) {
        return tr("未上报");
    }
    return QString::number(value);
}

namespace {

/* 0、1 两个取值各写一个词，没上报和别的取值同 dualNetValueText。 */
QString twoStateText(qint64 value, const QString &zero, const QString &one) {
    if (value == 0) {
        return zero;
    }
    if (value == 1) {
        return one;
    }
    return ProtoPageUi::dualNetValueText(value);
}

}  // namespace

QString ProtoPageUi::doubleNetText(qint64 value) {
    return twoStateText(value, tr("单网"), tr("双网"));
}

QString ProtoPageUi::abFlagText(qint64 value) {
    return twoStateText(value, tr("A机"), tr("B机"));
}

QString ProtoPageUi::channelStateText(qint64 value) {
    return twoStateText(value, tr("断开"), tr("连通"));
}

QString ProtoPageUi::portOpenedText(qint64 value) {
    return twoStateText(value, tr("关闭"), tr("打开"));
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

QString ProtoPageUi::netName(int net) { return net == 2 ? tr("B网") : tr("A网"); }

QString ProtoPageUi::portText(qint64 portId) {
    return hasPort(portId) ? QString::number(portId) : QString();
}

QString ProtoPageUi::portLabel(qint64 portId, const PortDirectory *directory) {
    PortInfo info;
    if (directory == nullptr || !directory->portInfo(portId, &info) || info.name.isEmpty()) {
        return tr("端口 %1").arg(portId);
    }
    QStringList parts;
    parts << info.name;
    if (!info.protocolName.isEmpty()) {
        parts << info.protocolName;
    }
    if (!info.usage.isEmpty()) {
        parts << info.usage;
    }
    return parts.join(QStringLiteral(" · "));
}

QString ProtoPageUi::boardText(const QString &boardName) { return tr("板卡 %1").arg(boardName); }

QString ProtoPageUi::portPlaceText(qint64 portId, const PortDirectory *directory) {
    PortInfo info;
    QStringList lines;
    if (directory != nullptr && directory->portInfo(portId, &info)) {
        if (info.node >= 0) {
            lines << info.nodeName;
        }
        if (info.board >= 0) {
            lines << boardText(info.boardName);
        }
    }
    lines << portLabel(portId, directory);
    return lines.join(QLatin1Char('\n'));
}

QString ProtoPageUi::recordPortText(const MonitorRecord &record, const PortDirectory *directory) {
    if (!hasPort(record.endpoint.portId)) {
        return moduleText(record.module);
    }
    PortInfo info;
    const QString label = portLabel(record.endpoint.portId, directory);
    if (directory != nullptr && directory->portInfo(record.endpoint.portId, &info) &&
        info.board >= 0 && !info.boardName.isEmpty()) {
        return info.boardName + QLatin1Char(' ') + label;
    }
    return label;
}

bool ProtoPageUi::parseFailed(const MonitorRecord &record) { return !record.parseOk; }

QString ProtoPageUi::parseText(const MonitorRecord &record) {
    if (record.parseOk) {
        return record.briefParse;
    }
    if (record.briefParse.isEmpty()) {
        return tr("解析失败");
    }
    if (record.briefParse.startsWith(QString::fromUtf8(kFailedPrefix))) {
        return record.briefParse;
    }
    return tr("解析失败：%1").arg(record.briefParse);
}

QString ProtoPageUi::noSourceText() { return tr("未接入实时库，没有报文来源"); }

QString ProtoPageUi::sourceText(bool connected) {
    return connected ? tr("已连上前置进程") : tr("前置进程未连上，每秒重试");
}

QString ProtoPageUi::fileSourceText(const QString &fileName) {
    return tr("文件 %1（只读）").arg(fileName);
}

QString ProtoPageUi::demoWindowTitle() { return tr("报文监视"); }

}  // namespace proto_page
}  // namespace arp
