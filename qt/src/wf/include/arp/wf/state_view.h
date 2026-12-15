#ifndef ARP_WF_STATE_VIEW_H
#define ARP_WF_STATE_VIEW_H

#include "arp/wf/export.h"

#include <QHash>
#include <QSet>
#include <QtGlobal>

#include <memory>

namespace arp {
namespace wf {

// 一个点的当前值。quality 是实时库 STATUS 的品质位；usable 为假（无效、非当前、封锁）时
// 五防按「状态不明」处理。
struct PointState {
    double value = 0.0;
    qint64 quality = 0;
    bool usable = false;
};

// 五防看的断面：取遥信、遥测的当前值。实时库断面见 rtdb_state_view.h，预演用 SimulatedStateView。
class ARP_WF_EXPORT StateView {
public:
    StateView() = default;
    virtual ~StateView();

    StateView(const StateView &) = delete;
    StateView &operator=(const StateView &) = delete;

    // 找不到这个点时返回假。
    virtual bool readDigital(qint64 YXSIGNALID, PointState *out) const = 0;
    virtual bool readAnalog(qint64 YCSIGNALID, PointState *out) const = 0;
};

// 模拟断面。
//  - 预演：base 是实时断面，freezeBase 为真。每个点第一次读到时从 base 取一次并记住，之后 base
//    再变也不跟，
//    预演过程中看到的是一个不变的断面；通过的票项把目标位置 set 进来，下一项在新位置上校验。
//  - 执行：base 是实时断面，freezeBase 为假。没 set 过的点每次都读 base；人工项确认后把目标位置
//    set 进来（没有遥信上送的设备，五防只能按操作结果记位置）。
//  - base 为空：只有 set 进来的点（自检、模拟五防机用）。
// base 不归本类所有，要比本对象活得长。
class ARP_WF_EXPORT SimulatedStateView : public StateView {
public:
    explicit SimulatedStateView(const StateView *base = nullptr, bool freezeBase = true);

    // quality 按实时库品质位，usable 由品质推出（与 scada 的 quality::blocksValue 一致）。
    void setDigital(qint64 YXSIGNALID, double value, qint64 quality = 0);
    void setAnalog(qint64 YCSIGNALID, double value, qint64 quality = 0);
    void removeDigital(qint64 YXSIGNALID);
    // 去掉 set 进来的和记住的点。
    void clear();

    bool readDigital(qint64 YXSIGNALID, PointState *out) const override;
    bool readAnalog(qint64 YCSIGNALID, PointState *out) const override;

    // 构造脱离外部栈/成员生命周期的独立只读断面副本（供异步组合校验安全持有）。
    std::shared_ptr<StateView> detachedSnapshot() const;

private:
    bool readPoint(bool digital, qint64 id, PointState *out) const;

    const StateView *m_base;
    bool m_freezeBase;
    // 预演时记住的 base 值也放在这里，所以是 mutable。
    mutable QHash<qint64, PointState> m_digital;
    mutable QHash<qint64, PointState> m_analog;
    mutable QSet<qint64> m_absentDigital;
    mutable QSet<qint64> m_absentAnalog;
};

// 由品质位推出 usable：无效、非当前、封锁时不可用（与 scada 的 quality::blocksValue 一致）。
ARP_WF_EXPORT bool qualityUsable(qint64 quality);

}  // namespace wf
}  // namespace arp

#endif
