#ifndef ARP_WF_RULE_TRANSLATOR_H
#define ARP_WF_RULE_TRANSLATOR_H

#include "arp/wf/export.h"

#include <QString>

namespace arp {
namespace wf {

// 规则写法转换的挂接点：把 CFGWFRULE.WFEXP 转成 Lua。
// NS3000 原写法没有样例，现在只有 LuaRuleTranslator（WFEXP 已经是 Lua，原样交出）。拿到用户样例后，
// 另写一个实现（原写法到 Lua），交给 LuaRuleEvaluator 即可，校验器和其余代码不用改。
class ARP_WF_EXPORT RuleTranslator {
public:
    RuleTranslator() = default;
    virtual ~RuleTranslator();

    RuleTranslator(const RuleTranslator &) = delete;
    RuleTranslator &operator=(const RuleTranslator &) = delete;

    // 转换失败返回假，error 是原因（给维护人员看）。
    virtual bool toLua(const QString &WFEXP, QString *lua, QString *error) const = 0;
};

class ARP_WF_EXPORT LuaRuleTranslator : public RuleTranslator {
public:
    bool toLua(const QString &WFEXP, QString *lua, QString *error) const override;
};

}  // namespace wf
}  // namespace arp

#endif
