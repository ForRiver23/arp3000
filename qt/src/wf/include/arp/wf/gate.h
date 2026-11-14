#ifndef ARP_WF_GATE_H
#define ARP_WF_GATE_H

#include "arp/wf/checker.h"

#include <QCoreApplication>

namespace arp {
namespace wf {

// 五防入口：单项遥控、操作票的预演和执行、前置的调度遥控都经它。
// 先按配置补齐请求（completeRequest），再按系统参数和该遥控的配置决定要不要经五防，
// 要经五防时交给具体的校验器（一体化或独立装置）：
//  - 没有五防（ISWFEXIST 为 0）、该遥控 NEEDWFCHECK 为 0：允许，wfResult 为未经五防；
//  - 五防方式不认识、独立装置方式下没有接入五防装置：五防不可用；
//  - 其余照校验器的结果；
//  - 五防不可用（上一条，或校验器给的超时、断线、没连上）时：该遥控 WFINVALIDYK 非 0 按设置允许
//    （allowed 为真、wfResult 仍是五防不可用，见 CheckResult::allowedBySetting），否则不通过。
//    违反规则、五防机禁止一律不通过，WFINVALIDYK 不管。
// 五防闭锁 SYSINFOTABLE.WFLOCK 由 scada 按命令里的 wfResult 再判一次（README 第六节），这里不看。
class Gate : public Checker {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::Gate)

public:
    // inner 是与 SYSINFOTABLE.WFTYPE 对应的校验器（一体化 IntegratedChecker、独立装置
    // DeviceChecker）；没有五防、或独立装置还没有接入时为空。config、inner 不归本类所有。
    Gate(const WfConfig *config, Checker *inner);

    void check(const OperationRequest &request, const StateView &view, Callback done) override;

private:
    // 五防不可用的结果按该遥控的 WFINVALIDYK 处理。
    static CheckResult applyUnavailableSetting(bool allowWhenUnavailable, CheckResult result);

    const WfConfig *m_config;
    Checker *m_inner;
};

}  // namespace wf
}  // namespace arp

#endif
