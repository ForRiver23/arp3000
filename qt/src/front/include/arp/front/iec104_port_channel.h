#ifndef ARP_FRONT_IEC104_PORT_CHANNEL_H
#define ARP_FRONT_IEC104_PORT_CHANNEL_H

#include "arp/front/export.h"
#include "arp/front/port_channel.h"

#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtCore/QVector>

#include <vector>

namespace arp {
namespace protocol {
class Iec104Session;
struct Iec104Apdu;
struct Iec104Object;
}  // namespace protocol

namespace front {

class Iec104FrontDriver;

// IEC 60870-5-104 主站端口。链路建立后、以及子站报初始化结束（M_EI_NA_1）后发站总召唤；
// 收到的 ASDU 按 VSQ 逐个信息体写实时库：单点、双点（带不带时标）写遥信，
// 带时标的同时进 SOE 队列；
// 归一化、标度化、短浮点、步位置（带不带时标）写遥测。累计量与位串没有实时库出口，暂不写。
// 遥控按选择-执行（SBO）下发：选择为 S/E=1，激活（COT 6）；执行为 S/E=0；撤销为 S/E=0、COT 8。
// 选择在 controlTimeoutMs 内有效，超时后执行被拒绝，选择清除。等待确认超过同样的时间判超时。
class ARP_FRONT_IO_EXPORT Iec104PortChannel : public PortChannel {
    Q_OBJECT
public:
    Iec104PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~Iec104PortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;
    void onLinkUp() override;
    void onLinkStateChanged(int state) override;
    bool supportsCommand(const ControlBinding& binding,
                         const rtdb::CommandValue& command) const override;
    bool isControlBusy() const override;
    bool startScheduledCommand(const ScheduledCommand& item) override;

private slots:
    void onApdu(const arp::protocol::Iec104Apdu& apdu);
    void onControlTimer();
    void onPeriodTimer();

private:
    // 已发出、等待确认的遥控。
    struct PendingControl {
        bool active;
        qint64 ctrlSignalId;
        int targetKind;
        int controlStep;
        quint16 commonAddress;
        int pointId;
        int typeId;  // 发出的命令类型标识，确认帧要与它相同
        quint8 expectedInfoByte;  // 期望回显的 SCO/DCO/RCO/QOS 字节
        quint8 infoMask;          // 需要严格比对的位（S/E 与方向位）
        qint64 deadlineMs;

        PendingControl()
            : active(false),
              ctrlSignalId(0),
              targetKind(0),
              controlStep(0),
              commonAddress(0),
              pointId(0),
              typeId(0),
              expectedInfoByte(0),
              infoMask(0),
              deadlineMs(0)
        {
        }
    };

    // 选择成功后的有效窗口。
    struct Selection {
        bool active;
        qint64 ctrlSignalId;
        int targetKind;
        quint16 commonAddress;
        int pointId;
        qint64 deadlineMs;

        Selection()
            : active(false),
              ctrlSignalId(0),
              targetKind(0),
              commonAddress(0),
              pointId(0),
              deadlineMs(0)
        {
        }
    };

    struct ApduWriteBatch {
        std::vector<rtdb::AnalogValue> analogs;
        std::vector<rtdb::DigitalValue> digitals;
        std::vector<rtdb::PowerValue> powers;
        std::vector<rtdb::SoeValue> soes;
    };

    const QVector<quint16>& targetCommonAddresses() const;
    bool sendControl(quint16 targetCommonAddress, int targetPointId,
                     const ControlBinding& binding, const rtdb::CommandValue& command,
                     int controlStep, quint8 cot, bool select);
    bool buildCommand(const ControlBinding& binding, const rtdb::CommandValue& command, bool select,
                      int* typeId, protocol::Iec104Object* object, quint8* infoMask) const;
    bool commonAddressMatches(quint16 address) const;
    void onControlConfirm(const protocol::Iec104Apdu& apdu);
    void finishControl(int result);
    void collectObject(quint16 commonAddress, int typeId, quint8 cot,
                       const protocol::Iec104Object& object, qint64 nowMs, ApduWriteBatch* batch);
    void collectDigital(quint16 commonAddress, int typeId, quint8 cot,
                        const protocol::Iec104Object& object, qint64 timeMs, ApduWriteBatch* batch);
    void collectAnalog(quint16 commonAddress, int typeId, const protocol::Iec104Object& object,
                       qint64 timeMs, ApduWriteBatch* batch);
    void collectCounter(quint16 commonAddress, const protocol::Iec104Object& object, qint64 timeMs,
                        ApduWriteBatch* batch);
    void collectBitstring(quint16 commonAddress, const protocol::Iec104Object& object,
                          qint64 timeMs, ApduWriteBatch* batch);

    protocol::Iec104Session* m_iec104;
    Iec104FrontDriver* m_iecDriver;
    void sendPeriodic(qint64 nowMs, bool firstAfterLinkUp);

    PendingControl m_pending;
    Selection m_selection;
    QTimer m_controlTimer;
    // 周期总召、电能召唤、对时（GIPERIOD、CIPERIOD、CSPERIOD）的下一次时间，0 表示不发。
    QTimer m_periodTimer;
    qint64 m_nextGiMs;
    qint64 m_nextCiMs;
    qint64 m_nextCsMs;
    // 构造期预编译端口下全部公共地址，避免每帧 APDU 与 200ms 周期定时器线性扫描点表。
    QSet<quint16> m_commonAddresses;
    QVector<quint16> m_targetCommonAddresses;
};

}  // namespace front
}  // namespace arp

#endif
