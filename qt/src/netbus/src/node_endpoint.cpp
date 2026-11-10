#include "arp/netbus/net_bus.h"

namespace arp {
namespace netbus {

namespace {

// 只收录 RTNODEINFO、CFGCOMMPORT、RTUNITINFO、SYSINFOTABLE 里本模块用到的已有列。
const char* kKnownFields[] = {
    "NODEID",
    "NODENAME",
    "NODEALIAID",
    "NODEALIANAME",
    "SITEID",
    "NODEIP1",
    "NODEIP2",
    "BDOUBLENET",
    "CARD1STATUS",
    "CARD2STATUS",
    "CARD1YXID",
    "CARD2YXID",
    "HOSTSLAVEPROP",
    "MAINSLAVESTATUS",
    "PARANETADDR",
    "PARANETADDRB",
    "BOUNDNET",
    "IFUSEFLOATIP",
    "PARANETMASK",
    "PARANETGATE",
    "PARANETPORT",
    "PORTINSECTID",
    "SLAVEPORTINSECTID",
    "MAINSLAVE",
    "DOUBLENET",
    "IPA",
    "IPB",
    "PORTA",
    "PORTB",
    "ACHANNELUSINGYXID",
    "BCHANNELUSINGYXID",
    "MAINPORTINSECTID",
    "NETMODE",
    "ANETYXID",
    "BNETYXID",
    0
};

const char* kAddressFields[] = {
    "NODEIP1",
    "NODEIP2",
    "PARANETADDR",
    "PARANETADDRB",
    "IPA",
    "IPB",
    0
};

bool listed(const char* table[], const QString& fieldName) {
    for (int i = 0; table[i] != 0; ++i) {
        if (fieldName == QLatin1String(table[i])) {
            return true;
        }
    }
    return false;
}

}  // namespace

NodeEndpoint::NodeEndpoint() {
}

NodeEndpoint NodeEndpoint::fieldNamePlaceholder() {
    NodeEndpoint endpoint;
    for (int i = 0; kKnownFields[i] != 0; ++i) {
        endpoint.addField(QString::fromLatin1(kKnownFields[i]));
    }
    return endpoint;
}

bool NodeEndpoint::isKnownField(const QString& fieldName) {
    return listed(kKnownFields, fieldName);
}

bool NodeEndpoint::isAddressField(const QString& fieldName) {
    return listed(kAddressFields, fieldName);
}

bool NodeEndpoint::addField(const QString& fieldName) {
    if (!listed(kKnownFields, fieldName)) {
        return false;
    }
    if (fields_.contains(fieldName)) {
        return true;
    }
    fields_.append(fieldName);
    return true;
}

bool NodeEndpoint::contains(const QString& fieldName) const {
    return fields_.contains(fieldName);
}

QString NodeEndpoint::token(const QString& fieldName) const {
    if (!fields_.contains(fieldName)) {
        return QString();
    }
    return fieldName;
}

QStringList NodeEndpoint::fieldNames() const {
    return fields_;
}

}  // namespace netbus
}  // namespace arp
