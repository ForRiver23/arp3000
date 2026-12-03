#ifndef ARP_FRONT_IEC104_FRONT_DRIVER_H
#define ARP_FRONT_IEC104_FRONT_DRIVER_H

#include "arp/front/export.h"
#include "arp/front/session_driver.h"

#include <QtCore/QDateTime>

namespace arp {
namespace protocol {
class Iec104Session;
struct Iec104Apdu;
struct Iec104Object;
}  // namespace protocol

namespace front {

// IEC 60870-5-104 主站驱动。传输打开后自动发 STARTDT；收到的 APDU 逐个以 apduReceived 发出。
// 动作函数编码后写到传输；编码失败时报告会话错误并返回 false。
class ARP_FRONT_IO_EXPORT Iec104FrontDriver : public SessionDriver {
    Q_OBJECT
public:
    Iec104FrontDriver(protocol::Iec104Session* session, ByteTransport* transportA,
                      ByteTransport* transportB, QObject* parent = nullptr);

    protocol::Iec104Session* iec104() const;

    bool startDt();
    bool stopDt();
    // 总召唤。qoi 是限定词，20 表示站总召唤；commonAddress >= 0 时覆盖会话默认公共地址。
    bool generalInterrogation(quint8 qoi, int commonAddress = -1);
    // 电能召唤。qcc 是限定词，5 表示总请求；commonAddress >= 0 时覆盖会话默认公共地址。
    bool counterInterrogation(quint8 qcc, int commonAddress = -1);
    // 对时，时间按会话的 CP56 时基编码；commonAddress >= 0 时覆盖会话默认公共地址。
    bool clockSync(const QDateTime& time, int commonAddress = -1);
    // 任一种命令（单点、双点、设点、步调节），信息元素在 object 里，cot 为 6 激活或 8 撤销；
    // commonAddress >= 0 时路由到指定装置公共地址（ASDU CA）。
    bool command(int typeId, const protocol::Iec104Object& object, quint8 cot,
                 int commonAddress = -1);
    // 单点、双点遥控命令。sco、dco 为命令字节（含 S/E 选择位），cot 为传送原因：6 激活，8 撤销。
    bool singleCommand(quint32 pointId, quint8 sco, quint8 cot);
    bool doubleCommand(quint32 pointId, quint8 dco, quint8 cot);

signals:
    void apduReceived(const arp::protocol::Iec104Apdu& apdu);

protected:
    protocol::SessionError feedSession(const QByteArray& bytes, qint64 nowMs, int netSide) override;
    void takeQueued(QVector<QByteArray>* frames, QVector<int>* sides) override;
    void afterFeed() override;
    void onOpened() override;
};

}  // namespace front
}  // namespace arp

#endif
