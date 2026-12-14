#ifndef ARP_FRONT_IEC103_PORT_CHANNEL_H
#define ARP_FRONT_IEC103_PORT_CHANNEL_H

#include "arp/front/export.h"
#include "arp/front/port_channel.h"
#include "arp/protocol/iec103_session.h"

#include <QtCore/QTimer>

namespace arp {
namespace front {

class Iec103FrontDriver;

// IEC 60870-5-103 端口（串口，非平衡方式）。会话建好后：先复位链路，再总召唤一次，之后每个轮询周期召唤
// 二级数据（循环被测值）；子站应答里 ACD=1（有一级数据：总召唤数据、变位、事件）时立即召唤一级数据，直到 ACD=0。
// 收到的数据帧按 FUN/INF 找点：遥信（类型 1、2）写 RoleDigital 的点，DPI 不是 1、2 时品质置 IV；
// 自发（COT 1）和操作引起（COT 11、12）的带时标遥信同时进 SOE 队列，时标取 CP32（日期取本机当天）；
// 被测值（类型 3、9）一帧多个，第 i 个写点号 iec103PointKey(FUN, INF + i)，ER 置 IV、OV 置 OV；
// 短路位置（类型 4）按短浮点 SCL 写入对应的模拟量点。
// 总召唤周期取端口的 GIPERIOD（与 IEC 104 同一套键，库里端口保留信息或本机 front.ini），缺省 15 分钟，0 不再周期召唤；
// 显式配置了 CSPERIOD > 0 时按周期下发 ASDU 6 对时。
// 遥控支持单点/双点一般命令（ASDU 20），按 FUN/INF 下发并等待子站 COT 20（肯定）或 COT 21（否定）回执。
class ARP_FRONT_IO_EXPORT Iec103PortChannel : public PortChannel {
    Q_OBJECT
public:
    Iec103PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~Iec103PortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;
    bool handleLinkTimeout() override;
    bool supportsCommand(const ControlBinding& binding,
                         const rtdb::CommandValue& command) const override;
    bool isControlBusy() const override;
    bool startScheduledCommand(const ScheduledCommand& item) override;

private slots:
    void onPollTimer();
    void onControlTimer();
    void onFrame(const arp::protocol::Iec103Frame& frame);
    // 一侧连上或断开：会话可能换了发送侧，重新复位链路并总召唤，让数据经新的侧更新。
    void onSideChanged(int netSide, bool up);

private:
    // 单串口总线多机轮询时每台装置的独立链路状态（独立 FCB、复位、总召、ACD、周期时刻）。
    struct UnitState {
        quint8 addr;
        bool fcb;
        bool resetSent;
        bool giSent;
        bool class1Pending;
        qint64 nextGiMs;
        qint64 nextCsMs;
        qint64 backoffUntilMs;

        UnitState()
            : addr(0)
            , fcb(false)
            , resetSent(false)
            , giSent(false)
            , class1Pending(false)
            , nextGiMs(0)
            , nextCsMs(0)
            , backoffUntilMs(0)
        {
        }
    };

    struct PendingControl {
        bool active;
        bool sent;
        bool isGeneric;
        qint64 ctrlSignalId;
        int controlStep;
        quint8 unitAddress;
        int fun;
        int inf;
        quint8 dco;
        quint8 rii;
        protocol::Iec103GenericItem genericItem;
        qint64 deadlineMs;

        PendingControl()
            : active(false)
            , sent(false)
            , isGeneric(false)
            , ctrlSignalId(0)
            , controlStep(0)
            , unitAddress(0)
            , fun(0)
            , inf(0)
            , dco(0)
            , rii(0)
            , genericItem()
            , deadlineMs(0)
        {
        }
    };

    int findUnitIndex(quint8 addr) const;
    void initUnits();
    void writeDigitalFrame(const protocol::Iec103Frame& frame, qint64 nowMs);
    void writeMeasurands(const protocol::Iec103Frame& frame, qint64 nowMs);
    void writeMeasurandRelative(const protocol::Iec103Frame& frame, qint64 nowMs);
    void writeGenericData(const protocol::Iec103Frame& frame, qint64 nowMs);
    void finishControl(int result);

    protocol::Iec103Session* m_iec103;
    Iec103FrontDriver* m_iec103Driver;
    QTimer m_pollTimer;
    QTimer m_controlTimer;
    QVector<UnitState> m_units;
    QSet<int> m_failedUnits;
    int m_activeUnitIndex;
    int m_nextUnitCursor;
    PendingControl m_pending;
    quint8 m_nextRii;
};

}  // namespace front
}  // namespace arp

#endif
