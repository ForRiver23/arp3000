#ifndef ARP_REALTIME_DEBUG_CONTROL_PORT_H
#define ARP_REALTIME_DEBUG_CONTROL_PORT_H

#include "arp/realtime/export.h"

#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace realtime {

// 调试对点遥控/遥调下发请求。
// targetKind：0 对应 RTCONTROL，1 对应 ARPSET（与 scada::control_target 一致）。
// controlType：0 单点、1 双点、2 线圈、3 寄存器、4 归一化设点、5 标度设点、6 浮点设点、7 步调节。
// operType：0 分闸/降档、1 合闸/升档/设点、2 急停。
// controlStep：0 直控执行、1 选择、2 执行、3 撤销。
struct DebugControlRequest {
    int targetKind;
    qint64 signalId;
    qint64 controlType;
    qint64 operType;
    int controlStep;
    double settingValue;

    DebugControlRequest()
        : targetKind(0)
        , signalId(0)
        , controlType(0)
        , operType(1)
        , controlStep(0)
        , settingValue(0.0)
    {
    }
};

struct DebugControlOutcome {
    qint64 requestId;
    int targetKind;
    qint64 signalId;
    int controlStep;
    int resultCode;
    QString reason;

    DebugControlOutcome()
        : requestId(0)
        , targetKind(0)
        , signalId(0)
        , controlStep(0)
        , resultCode(0)
        , reason()
    {
    }
};

// 调试对点期间遥控与遥调试发令出口（仅在开启了 manualSetEnabled 的调试对点窗口中启用）。
class ARP_REALTIME_EXPORT DebugControlPort {
public:
    virtual ~DebugControlPort()
    {
    }

    virtual bool canControl(QString *why) const = 0;
    virtual bool send(const DebugControlRequest &request, qint64 *requestId, QString *error) = 0;
    virtual quint64 mark() const = 0;
    virtual QList<DebugControlOutcome> resultsSince(quint64 *mark, bool *lost) = 0;
};

// 自检与离线演示用的内存遥控/遥调回环实现。
class ARP_REALTIME_EXPORT MemoryDebugControlPort : public DebugControlPort {
public:
    MemoryDebugControlPort();

    void setControllable(bool ok, const QString &whyNot = QString());
    void setAutoReply(bool autoReply, int resultCode = 0, const QString &reason = QString());
    void pushOutcome(const DebugControlOutcome &outcome);
    const QList<DebugControlRequest> &requests() const;

    bool canControl(QString *why) const override;
    bool send(const DebugControlRequest &request, qint64 *requestId, QString *error) override;
    quint64 mark() const override;
    QList<DebugControlOutcome> resultsSince(quint64 *mark, bool *lost) override;

private:
    bool m_controllable;
    QString m_whyNot;
    bool m_autoReply;
    int m_autoResultCode;
    QString m_autoReason;
    qint64 m_nextRequestId;
    QList<DebugControlRequest> m_requests;
    QList<DebugControlOutcome> m_outcomes;
};

}  // namespace realtime
}  // namespace arp

#endif  // ARP_REALTIME_DEBUG_CONTROL_PORT_H
