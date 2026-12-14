#ifndef ARP_WF_RULE_EVALUATOR_H
#define ARP_WF_RULE_EVALUATOR_H

#include "arp/wf/export.h"

#include "arp/wf/ns3000_rule_translator.h"
#include "arp/wf/rule_translator.h"

#include <QHash>
#include <QString>
#include <QtGlobal>

#include <memory>

namespace arp {
namespace calc {
class Engine;
}

namespace wf {

class StateView;

// 一条规则的求值结果。
struct ARP_WF_EXPORT RuleOutcome {
    enum class Verdict {
        Satisfied,     // 满足
        Violated,      // 不满足
        StateUnknown,  // 用到的点不在断面或品质不可用
        Invalid,       // 规则写错、转换失败、算不出
    };

    Verdict verdict = Verdict::Invalid;
    qint64 warningCode = 0;  // Violated 且规则给了提示编码时大于 0
    QString detail;          // Invalid 时的原因（给维护人员看）
};

class ARP_WF_EXPORT RuleEvaluator {
public:
    RuleEvaluator() = default;
    virtual ~RuleEvaluator();

    RuleEvaluator(const RuleEvaluator &) = delete;
    RuleEvaluator &operator=(const RuleEvaluator &) = delete;

    virtual RuleOutcome evaluate(const QString &WFEXP, const StateView &view) = 0;
};

// 用 arp_calc 的 Lua 沙箱求值（报表分道的计算引擎，沙箱、步数和内存上限见 qt/src/calc/README.md）。
// 规则里取点用 yx(遥信号)、yc(遥测号)，比较用 EQ、NE、GT 等（缺数会传下去，按状态不明处理），
// 另有两个五防函数：
//   NEED(条件, 提示编码)：条件满足得 1；不满足得 -提示编码；条件缺数时缺数传下去。
//   ALL(a, b, ...)：依次看各项，第一个不是「满足」的项就是结果；都满足得 1。
// 例：合 2001 号刀闸前，断路器 1001 与接地刀闸 3001 都要在分位：
//   ALL(NEED(EQ(yx(1001), 0), 11), NEED(EQ(yx(3001), 0), 12))
// 结果的约定见 wf_convention.h。编译结果按表达式文字缓存。不是线程安全的，一个线程一个求值器。
class ARP_WF_EXPORT LuaRuleEvaluator : public RuleEvaluator {
public:
    // translator 为空时缺省用 Ns3000RuleTranslator（原样透传 Lua ALL/NEED 公式，同时兼容 NS3000 布尔写法）。
    // translator 不归本类所有。
    explicit LuaRuleEvaluator(const RuleTranslator *translator = nullptr);
    ~LuaRuleEvaluator() override;

    RuleOutcome evaluate(const QString &WFEXP, const StateView &view) override;

private:
    // 返回编译句柄；失败返回 0 并写 detail。
    int handleOf(const QString &WFEXP, QString *detail);

    Ns3000RuleTranslator m_defaultTranslator;
    const RuleTranslator *m_translator;
    std::unique_ptr<calc::Engine> m_engine;
    QString m_initError;
    QHash<QString, int> m_handles;
    QHash<QString, QString> m_failures;
};

}  // namespace wf
}  // namespace arp

#endif
