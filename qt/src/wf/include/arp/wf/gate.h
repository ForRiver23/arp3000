#ifndef ARP_WF_GATE_H
#define ARP_WF_GATE_H

#include "arp/wf/export.h"

#include "arp/wf/checker.h"

#include <QCoreApplication>

namespace arp {
namespace wf {

// 五防入口：单项遥控、操作票的预演和执行、前置的调度遥控都经它。
// 先按配置补齐请求（completeRequest），再按 wf_convention.h 的统一规则：
//  - 不查五防（ISWFEXIST 为 0、该遥控 NEEDWFCHECK 为 0）：允许下发，wfResult 为未经五防；
//  - 要查的交给与 WFTYPE 对应的校验器（一体化或独立装置）；五防方式不认识、独立装置方式下没有接入
//    五防装置时结论是五防不可用；
//  - 再按五防闭锁 WFLOCK 和该遥控的 WFINVALIDYK 定是否允许下发（decidePermit）。
class ARP_WF_EXPORT Gate : public Checker {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::Gate)

public:
    // inner 是与 SYSINFOTABLE.WFTYPE 对应的校验器（一体化 IntegratedChecker、独立装置
    // DeviceChecker）；没有五防、或独立装置还没有接入时为空。config、inner 不归本类所有。
    Gate(const WfConfig *config, Checker *inner);

    void check(const OperationRequest &request, const StateView &view, Callback done) override;

private:
    const WfConfig *m_config;
    Checker *m_inner;
};

// 是否允许下发（统一规则第 3 条，客户端、前置都经它；scada 按同一规则另写）：verdict
// 是一个要校验的遥控的 校验结论（wfResult 1、2、3）。按五防闭锁 WFLOCK、该遥控的 WFINVALIDYK 定
// allowed 与 permit， 把结论的原因放进 cause，message 写成给运行人员的完整提示：
//  通过        校验器的提示（「五防校验通过」等）
//  按设置允许  五防不可用（原因），按设置允许遥控
//  闭锁退出    五防不通过（原因），五防闭锁已退出，仍允许下发；不可用时是「五防不可用（原因）……」
//  不允许      五防不通过：原因；不可用时是「五防不可用：原因」
// 没有遥控的操作（票里的人工项）WFINVALIDYK 给 0。
ARP_WF_EXPORT CheckResult decidePermit(qint64 WFLOCK, qint64 WFINVALIDYK, const CheckResult &verdict);

}  // namespace wf
}  // namespace arp

#endif
