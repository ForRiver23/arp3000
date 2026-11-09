#include "proto_page_ui.h"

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
        text->append(trPage("Not reported"));
        return;
    }
    text->append(QString::number(value));
}

QString formatDualNetFields(const DualNetChannel& channel) {
    QString text;
    appendField(&text, "Dual network", channel.bDoubleNet);
    appendField(&text, "AB flag", channel.abFlag);
    appendField(&text, "A-network channel", channel.card1Status);
    appendField(&text, "B-network channel", channel.card2Status);
    appendField(&text, "Port binding", channel.boundNet);
    appendField(&text, "Port open", channel.ifOpened);
    return text;
}

}  // namespace

QString ProtoPageUi::moduleText(MonitorModule module) {
    switch (module) {
    case kModuleServer:
        return trPage("Server");
    case kModuleRealtimeDb:
        return trPage("Realtime DB");
    case kModuleClient:
        return trPage("Client");
    case kModuleOnlineDbEdit:
        return trPage("Online DB edit");
    case kModuleWfKeyComm:
        return trPage("Interlock key comm");
    case kModuleFrontProtocol:
        return trPage("Front protocol");
    default:
        break;
    }
    return trPage("Unknown module");
}

QString ProtoPageUi::categoryText(MessageCategory category) {
    switch (category) {
    case kCatYc:
        return trPage("Telemetry");
    case kCatYx:
        return trPage("Indication");
    case kCatYm:
        return trPage("Pulse");
    case kCatCommand:
        return trPage("Command");
    case kCatYxChange:
        return trPage("Indication change");
    case kCatSoe:
        return trPage("SOE");
    case kCatSelfCheck:
        return trPage("Self-check");
    case kCatProtectEvent:
        return trPage("Protection event");
    case kCatRaw:
        return trPage("Raw data");
#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)
    case proto_debug::kCatDirectAChannelTest:
        return trPage("A-network channel test");
    case proto_debug::kCatDirectBChannelTest:
        return trPage("B-network channel test");
    case proto_debug::kCatDirectGeneral:
        return trPage("General data");
#endif
    default:
        break;
    }
    return trPage("Unknown category");
}

QString ProtoPageUi::directionText(MessageDirection direction) {
    switch (direction) {
    case kDirReceive:
        return trPage("Receive");
    case kDirSend:
        return trPage("Send");
    default:
        break;
    }
    return trPage("Unknown direction");
}

QString ProtoPageUi::recordTimeText(const QDateTime& time) {
    if (!time.isValid()) {
        return trPage("Invalid time");
    }
    return time.toString(QLatin1String("yyyy-MM-dd HH:mm:ss.zzz"));
}

QString ProtoPageUi::dualNetColumnText(const DualNetChannel& channel) {
    return formatDualNetFields(channel);
}

QString ProtoPageUi::dualNetSummaryText(const DualNetChannel& channel) {
    QString text = trPage("A/B channels: ");
    text.append(formatDualNetFields(channel));
    return text;
}

QString ProtoPageUi::demoWindowTitle() {
    return trPage("Message monitor demo");
}

QString ProtoPageUi::dualNetBarTitle() {
    return trPage("Dual-network channel status");
}

QString ProtoPageUi::noSelectionText() {
    return trPage("No record selected");
}

}  // namespace proto_page
}  // namespace arp
