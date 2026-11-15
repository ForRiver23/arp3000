#ifndef ARP_SCADA_RUNTIME_H
#define ARP_SCADA_RUNTIME_H

#include "arp/scada/records.h"

#include <QObject>

#include <memory>

namespace arp {
namespace scada {

// 进程内运行。遥信、遥测、遥控的行由调用方装入，本对象保存这份内存图像。
// 选择、执行、撤销的过程只留在进程里，超时由 QTimer 或 setNowMs 的整数毫秒驱动。
// 调用停留在对象所在线程。
class ScadaRuntime : public QObject {
    Q_OBJECT

public:
    explicit ScadaRuntime(QObject* parent = 0);
    ~ScadaRuntime() override;

    // setNowMs 改用整数毫秒时钟并停下 QTimer。useSystemClock 恢复系统时钟。
    void setNowMs(qint64 nowMs);
    void useSystemClock();
    qint64 nowMs() const;

    void setSysInfo(const SysInfo& info);
    SysInfo sysInfo() const;
    // 小于 0 时使用 SYSINFOTABLE.OPERTIMEOUT（秒）换算成毫秒。
    void setOperTimeoutOverrideMs(qint64 ms);
    // 启动时从 HTLOCALID 与各事件表的最大序号装入上次用到的值，新事件从它往后编号，
    // 避免重启后与已有行的主键 (LOCALID, REMOTEID) 冲突。
    void setSequences(qint64 lastCos, qint64 lastSoe, qint64 lastLimit, qint64 lastOper);
    // 给不经遥控状态机的操作记录（人工置数、封锁）分一个 HTOPERATIONLOG 序号，与遥控共用一个序列。
    qint64 nextOperationId();

    void setDigital(const RtDigital& row);
    bool hasDigital(qint64 YXSIGNALID) const;
    RtDigital digital(qint64 YXSIGNALID) const;

    void setAnalog(const RtAnalog& row);
    bool hasAnalog(qint64 YCSIGNALID) const;
    RtAnalog analog(qint64 YCSIGNALID) const;

    // 装入的全部遥测、遥信点号（无序）。scada 由备升主时按断面重置运行库的值用。
    QVector<qint64> analogIds() const;
    QVector<qint64> digitalIds() const;

    void setControl(const RtControl& row);
    bool hasControl(qint64 CTRLSIGNALID) const;
    RtControl control(qint64 CTRLSIGNALID) const;

    DigitalUpdateResult applyDigital(qint64 YXSIGNALID, const DigitalSample& sample);
    AnalogUpdateResult applyAnalog(qint64 YCSIGNALID, const AnalogSample& sample);

    HtOperationLog select(const ControlCommand& command);
    HtOperationLog execute(const ControlCommand& command);
    HtOperationLog cancel(const ControlCommand& command);
    HtOperationLog confirm(qint64 CTRLSIGNALID, bool deviceOk);
    int controlPhase(qint64 CTRLSIGNALID) const;
    // 当前会话的请求信息；没有会话时返回假。
    bool controlSession(qint64 CTRLSIGNALID, ControlSessionInfo* out) const;

    // 处理防抖、告警延迟、长期不变和遥控超时。
    // 选择、执行、撤销和确认也会结算已经到达的超时，超时后不再下发执行。
    // 系统时钟下 QTimer 到时也会结算；那时产生的事件留着，下一次 poll 时排在前面一起返回。
    ScadaEvents poll();

Q_SIGNALS:
    void controlTimedOut(qint64 CTRLSIGNALID);

private:
    class Private;
    std::unique_ptr<Private> d_;
    void onTick();
    Q_DISABLE_COPY(ScadaRuntime)
};

}  // namespace scada
}  // namespace arp

#endif
