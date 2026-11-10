#include "arp/protocol/port_link.h"

namespace arp {
namespace protocol {

CommPortLink::CommPortLink()
    : portId(0)
    , portLogicId(0)
    , ifOpened(0)
    , portUsage(0)
    , nodeAliaId(0)
    , siteId(0)
    , portInSectId(0)
    , slavePortInSectId(0)
    , mainSlave(0)
    , portType(0)
    , portProtocolId(0)
    , pollingIntv(0)
    , idleIntv(0)
    , serial()
    , net()
    , can()
{
}

SerialParity serialParity(const SerialLink& link)
{
    if (link.paraAsynCheckBit == 0) {
        return SerialParityNone;
    }
    if (link.paraAsynCheckBit == 1) {
        return SerialParityOdd;
    }
    if (link.paraAsynCheckBit == 2) {
        return SerialParityEven;
    }
    return SerialParityUnspecified;
}

bool serialLinkUsable(const SerialLink& link)
{
    if (link.paraAsynBaud <= 0) {
        return false;
    }
    if (link.paraAsynDataBit < 5 || link.paraAsynDataBit > 8) {
        return false;
    }
    if (link.paraAsynStopBit != 1 && link.paraAsynStopBit != 2) {
        return false;
    }
    return true;
}

bool netLinkUsable(const NetLink& link)
{
    if (link.paraNetPort <= 0 || link.paraNetPort > 65535) {
        return false;
    }
    return !link.activeAddress().isEmpty();
}

bool canLinkUsable(const CanLink& link)
{
    return link.paraCanSpeed > 0;
}

bool commPortOpen(const CommPortLink& port)
{
    return port.ifOpened != 0;
}

int canIdentifierBits(int paraCanMode)
{
    return paraCanMode == 0 ? 11 : 29;
}

quint32 canIdentifierMask(int paraCanMode)
{
    return paraCanMode == 0 ? static_cast<quint32>(0x7FF) : static_cast<quint32>(0x1FFFFFFF);
}

}  // namespace protocol
}  // namespace arp
