#ifndef ARP_AGVC_ENGINE_H
#define ARP_AGVC_ENGINE_H

#include "arp/agvc/types.h"

namespace arp {
namespace agvc {

// 单个调节对象（AGVCADJUSTOBJ）的纯内存闭环控制引擎：
//   - 四级安全闭锁矩阵 + 采样品质/人工置数拦截 + 挂牌/人工保持剔除；
//   - AGC 有功闭环（斜坡/死区/抗饱和 PI + 等裕度/等比例/优先级迭代分配）；
//   - AVC 连续两层无功协调（SVG 快速优先 + 逆变器/PCS 平稳置换）+ P/Q 视在功率圆仲裁；
//   - 一次调频（PFR）双模（默认外部硬件协调冻结反向 AGC；高速直连 PCS 可选 50ms 软件快环）；
//   - 虚装置命令真实裁决（ACTCON+/ACTCON-）、热重载无扰继承、备机跟踪与升主 CRC32 联锁。
class Engine {
public:
    explicit Engine(const ObjectPackage& pkg);

    const ObjectPackage& package() const;
    RuntimeSnapshot runtimeSnapshot(qint64 nowUtcMs) const;
    void restoreSnapshot(const RuntimeSnapshot& snap);

    // 策略热重载：在拍边界原子替换配置并平滑继承目标、PI 积分与运行开关。
    VqcLogEntry reloadPackage(const ObjectPackage& newPkg, qint64 nowUtcMs);
    // 同步 AGVCADJUSTOBJ 表上的运行开关（AGCISON / AVCISON / AGVCISDEBUG）。
    void applyDatabaseFlags(bool agcOn, bool avcOn, bool debugMode, qint64 nowUtcMs,
                            QVector<VqcLogEntry>* logs = nullptr);

    // 处理经 arp_scada 路由至 kQueueVirtualDown 的虚装置命令，返回真实裁决（ACTCON+ / ACTCON-）。
    VirtualCmdDecision handleVirtualCommand(const rtdb::CommandValue& cmd, int effectiveRole,
                                            qint64 nowUtcMs);

    // 执行单拍控制计算（单调时钟驱动，纯函数式无 I/O，便于单元测试与物理仿真）。
    TickOutput step(const TickInput& input);

    // 仅在实时库自动遥调邮箱实际写入成功（kOk）后确认已下发值，避免槽满/写失败导致漏重发。
    void confirmSetpointDispatched(qint64 targetKind, qint64 targetId, double value);

    bool agcOn() const { return m_agcOn; }
    bool avcOn() const { return m_avcOn; }
    bool debugMode() const { return m_debugMode; }
    bool remoteMode() const { return m_remoteMode; }
    bool crcLocked() const { return m_crcLocked; }
    double activePTargetMw() const { return m_activePTargetMw; }
    double activeAvcTarget() const { return m_activeAvcTarget; }
    double agcIntegralMw() const { return m_agcIntegralMw; }
    double avcIntegralMvar() const { return m_avcIntegralMvar; }
    quint32 lastLockMask() const { return m_lastLockMask; }

    static bool isAnalogHealthy(const AnalogSample& sample, qint64 nowMonoMs, qint64 maxAgeMs);
    static bool isDigitalHealthy(const DigitalSample& sample);
    static QString describeLockMask(quint32 mask);

private:
    double clampPTarget(double mw) const;
    double clampAvcTarget(double val) const;
    VqcLogEntry makeLog(qint64 recType, qint64 tactic, const QString& result,
                        const QString& actSet, const QString& before, const QString& after,
                        const QString& orig, const QString& op, qint64 utcMs) const;

    ObjectPackage m_pkg;
    bool m_agcOn;
    bool m_avcOn;
    bool m_debugMode;
    bool m_remoteMode;

    double m_activePTargetMw;
    bool m_hasPTarget;
    double m_activeAvcTarget;
    double m_agcRampedTargetMw;
    bool m_hasRampedTarget;
    double m_agcIntegralMw;
    double m_avcIntegralMvar;

    qint64 m_lastStepMonoMs;
    qint64 m_lastAgcMonoMs;
    qint64 m_lastAvcMonoMs;
    quint32 m_lastLockMask;
    bool m_hasStepped;

    bool m_seenStandby;
    quint32 m_lastPeerCrc;
    bool m_crcLocked;
    int m_promotionHoldTicks;

    bool m_pfrLatched;
    bool m_svgSaturated;
    QVector<double> m_pfrBaseP;
    QVector<bool> m_hasPfrBaseP;

    QVector<double> m_lastCmdP;
    QVector<bool> m_hasLastCmdP;
    QVector<double> m_lastCmdQ;
    QVector<bool> m_hasLastCmdQ;
};

}  // namespace agvc
}  // namespace arp

#endif  // ARP_AGVC_ENGINE_H
