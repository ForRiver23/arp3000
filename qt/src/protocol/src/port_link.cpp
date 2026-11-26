#include "arp/protocol/port_link.h"

namespace arp {
namespace protocol {

CommPortLink::CommPortLink()
    : PORTID(0)
    , PORTLOGICID(0)
    , IFOPENED(0)
    , PORTUSAGE(0)
    , NODEALIAID(0)
    , SITEID(0)
    , PORTINSECTID(0)
    , SLAVEPORTINSECTID(0)
    , MAINSLAVE(0)
    , PORTTYPE(0)
    , PORTPROTOCOLID(0)
    , POLLINGINTV(0)
    , IDLEINTV(0)
    , serial()
    , net()
    , can()
{
}

SerialParity serialParity(const SerialLink& link)
{
    if (link.PARAASYNCHECKBIT == 0) {
        return SerialParityNone;
    }
    if (link.PARAASYNCHECKBIT == 1) {
        return SerialParityOdd;
    }
    if (link.PARAASYNCHECKBIT == 2) {
        return SerialParityEven;
    }
    return SerialParityUnspecified;
}

bool serialLinkUsable(const SerialLink& link)
{
    if (link.PARAASYNBAUD <= 0) {
        return false;
    }
    if (link.PARAASYNDATABIT < 5 || link.PARAASYNDATABIT > 8) {
        return false;
    }
    if (link.PARAASYNSTOPBIT < SerialStopBitsOne || link.PARAASYNSTOPBIT > SerialStopBitsTwo) {
        return false;
    }
    return true;
}

bool netLinkUsable(const NetLink& link)
{
    if (link.PARANETPORT <= 0 || link.PARANETPORT > 65535) {
        return false;
    }
    return !link.activeAddress().isEmpty();
}

bool canLinkUsable(const CanLink& link)
{
    return link.PARACANSPEED > 0;
}

bool commPortOpen(const CommPortLink& port)
{
    return port.IFOPENED != 0;
}

int canIdentifierBits(int PARACANMODE)
{
    return PARACANMODE == 0 ? 11 : 29;
}

quint32 canIdentifierMask(int PARACANMODE)
{
    return PARACANMODE == 0 ? static_cast<quint32>(0x7FF) : static_cast<quint32>(0x1FFFFFFF);
}

}  // namespace protocol
}  // namespace arp
