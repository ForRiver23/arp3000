#ifndef ARP_FRONT_IEC104_PORT_CHANNEL_H
#define ARP_FRONT_IEC104_PORT_CHANNEL_H

#include "arp/front/port_channel.h"

namespace arp {
namespace protocol {
class Iec104Session;
struct Iec104Apdu;
}  // namespace protocol

namespace front {

class Iec104FrontDriver;

// IEC 60870-5-104 主站端口。链路建立后发站总召唤；收到的遥信、遥测和带时标的遥信变位写实时库。
// 点的绑定按信息体地址（POINTID）查找，没有绑定的点直接忽略。
class Iec104PortChannel : public PortChannel {
    Q_OBJECT
public:
    Iec104PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~Iec104PortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;
    void onLinkUp() override;

private slots:
    void onApdu(const arp::protocol::Iec104Apdu& apdu);

private:
    void writeDigitalApdu(const protocol::Iec104Apdu& apdu, qint64 timeMs);
    void writeAnalogApdu(const protocol::Iec104Apdu& apdu, qint64 timeMs);

    protocol::Iec104Session* m_iec104;
    Iec104FrontDriver* m_iecDriver;
};

}  // namespace front
}  // namespace arp

#endif
