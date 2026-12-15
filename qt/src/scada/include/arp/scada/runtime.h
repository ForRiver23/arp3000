#ifndef ARP_SCADA_RUNTIME_H
#define ARP_SCADA_RUNTIME_H

#include "arp/scada/export.h"
#include "arp/scada/records.h"

#include <QObject>

#include <functional>
#include <memory>

namespace arp {
namespace scada {

// 服务端五防复核结论（由宿主进程挂载一体化五防复算回调返回，运行库不直接依赖 arp_wf）。
struct WfVerifyResult {
    bool active = false;  // false 表示服务端无本地复核能力（如独立五防机或未启用），沿用命令携带结果
    qint64 wfResult = wf_result::Unchecked;
    qint64 wfRuleId = 0;
    QString wfHint;
};

using WfVerifyCallback =
    std::function<WfVerifyResult(const RtControl&, const ControlCommand&)>;

// 进程内运行。遥信、遥测、遥控的行由调用方装入，本对象保存这份内存图像。
// 选择、执行、撤销的过程只留在进程里，超时由 QTimer 或 setNowMs 的整数毫秒驱动。
// 调用停留在对象所在线程。
class ARP_SCADA_RUN_EXPORT ScadaRuntime : public QObject {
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
    qint64 operTimeoutMs() const;
    // 启动时从 HTLOCALID 与各事件表的最大序号装入上次用到的值，新事件从它往后编号，
    // 避免重启后与已有行的主键 (LOCALID, REMOTEID) 冲突。
    void setSequences(qint64 lastCos, qint64 lastSoe, qint64 lastLimit, qint64 lastOper);
    // 给不经遥控状态机的操作记录（人工置数、封锁）分一个 HTOPERATIONLOG 序号，与遥控共用一个序列。
    qint64 nextOperationId();

    void setDigital(const RtDigital& row);
    bool hasDigital(qint64 YXSIGNALID) const;
    RtDigital digital(qint64 YXSIGNALID) const;
    // 轻量读取运行态数值字段，避免对账时整行拷贝含 QString 的 RtDigital。
    bool digitalRuntimeState(qint64 YXSIGNALID, qint64* realValue, qint64* status,
                             qint64* timeTag) const;
    // 按 RTDIGITAL.LINKCTRLID 反查与遥控关联的位置遥信编号（多个关联时取最小 YXSIGNALID），无关联返回 0。
    qint64 linkedDigitalId(qint64 CTRLSIGNALID) const;

    void setAnalog(const RtAnalog& row);
    bool hasAnalog(qint64 YCSIGNALID) const;
    RtAnalog analog(qint64 YCSIGNALID) const;
    // 轻量读取运行态数值字段，避免对账与限值同步时整行拷贝含 QString 的 RtAnalog。
    bool analogRuntimeState(qint64 YCSIGNALID, double* realValue, qint64* status, qint64* timeTag,
                            qint64* breakLimit) const;

    // 装入的全部遥测、遥信点号（无序）。scada 由备升主时按断面重置运行库的值用。
    QVector<qint64> analogIds() const;
    QVector<qint64> digitalIds() const;

    void setControl(const RtControl& row);
    bool hasControl(qint64 CTRLSIGNALID) const;
    RtControl control(qint64 CTRLSIGNALID) const;
    QVector<qint64> controlIds() const;

    // 遥设（ARPSET）：与 RTCONTROL 按 (targetKind, id) 分开建会话与审计（HTOPERATIONLOG.CTRLTYPE=200+type）。
    void setSetpoint(const ArpSet& row);
    bool hasSetpoint(qint64 YSSIGNALID) const;
    ArpSet setpoint(qint64 YSSIGNALID) const;
    QVector<qint64> setpointIds() const;

    // 装置型号（CFGUNITMODEL.VIRTUALFLAG）与装置表（RTUNITINFO）：判别目标归属虚装置，路由至 kQueueVirtualDown。
    void setUnitModels(const QVector<CfgUnitModel>& models);
    void setUnits(const QVector<RtUnit>& units);
    bool isVirtualTarget(qint64 targetKind, qint64 signalId) const;

    // 挂牌硬闭锁与间隔五防闭锁所需的配置与在线挂牌快照（来自 CFGBAY / CFGEQUIP / CFGSIGNMODEL / HISSIGNDATA）。
    // 挂牌硬闭锁对本站人机、操作票与远方调度 IEC 104 遥控均强制生效，不受 WFLOCK/ISWFEXIST/NEEDWFCHECK 旁路。
    void setBays(const QVector<CfgBay>& bays);
    void setEquips(const QVector<CfgEquip>& equips);
    void reconfigureBay(const CfgBay& bay);
    void removeBay(qint64 BAYID);
    void reconfigureEquip(const CfgEquip& equip);
    void removeEquip(qint64 EQUIPID);
    void setSignModels(const QVector<CfgSignModel>& models);
    void setActiveSigns(const QVector<ActiveSign>& signs);
    // 挂载服务端五防复核回调（例如 arp_scada 在 WFTYPE==1 一体化五防下独立复算规则与挂牌，不再盲信客户端 wfResult==1）。
    void setWfVerifier(WfVerifyCallback verifier);

    // 在线改了配置（改库）后重装用：配置列换成新的，运行中的状态（值、品质、越限状态、时标、防抖与告警
    // 延迟、遥控会话）留着，不当成新点重来，免得重装后出假的变位、越限或丢掉进行中的遥控。
    // 点原来没有时同 setAnalog、setDigital、setControl。遥测的限值改了，当前值马上按新限值判一次，
    // 越限或恢复的记录由下一次 poll 返回。
    void reconfigureAnalog(const RtAnalog& row);
    void reconfigureDigital(const RtDigital& row);
    void reconfigureControl(const RtControl& row);
    void reconfigureSetpoint(const ArpSet& row);
    // 库里删掉的点、遥控、遥设。
    void removeAnalog(qint64 YCSIGNALID);
    void removeDigital(qint64 YXSIGNALID);
    void removeControl(qint64 CTRLSIGNALID);
    void removeSetpoint(qint64 YSSIGNALID);

    DigitalUpdateResult applyDigital(qint64 YXSIGNALID, const DigitalSample& sample);
    AnalogUpdateResult applyAnalog(qint64 YCSIGNALID, const AnalogSample& sample);

    HtOperationLog select(const ControlCommand& command);
    HtOperationLog execute(const ControlCommand& command);
    // 直接执行（不经选择，用于调度直控/设点/步调节）：仍执行远方/就地、五防、范围与并发校验。
    HtOperationLog directExecute(const ControlCommand& command);
    HtOperationLog cancel(const ControlCommand& command);
    HtOperationLog confirm(qint64 CTRLSIGNALID, bool deviceOk);
    HtOperationLog confirm(qint64 targetKind, qint64 signalId, bool deviceOk);
    // 无条件中止并释放当前进行中的控制会话（不分 Selected / Executing 阶段，供下行队列满等发送失败回滚）。
    bool abortSession(qint64 CTRLSIGNALID);
    bool abortSession(qint64 targetKind, qint64 signalId);
    int controlPhase(qint64 CTRLSIGNALID) const;
    int controlPhase(qint64 targetKind, qint64 signalId) const;
    // 当前会话的请求信息；没有会话时返回假。
    bool controlSession(qint64 CTRLSIGNALID, ControlSessionInfo* out) const;
    bool controlSession(qint64 targetKind, qint64 signalId, ControlSessionInfo* out) const;
    // 清空所有进行中的遥控会话并重排定时（由主降备时调用，避免旧会话在备机期间超时误写）。
    void clearControlSessions();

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
