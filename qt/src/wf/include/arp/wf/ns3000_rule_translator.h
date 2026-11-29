#ifndef ARP_WF_NS3000_RULE_TRANSLATOR_H
#define ARP_WF_NS3000_RULE_TRANSLATOR_H

#include "arp/wf/export.h"

#include "arp/wf/rule_translator.h"

#include <QCoreApplication>

namespace arp {
namespace wf {

// NS3000 原生风格与经典国产厂站五防公式到 arp_calc Lua 的规则转换器：
//  - 兼容本仓库已有 Lua 写法（含 ALL(...)、NEED(...)、EQ(...)、yx(...)、yc(...) 等）原样透传；
//  - 支持经典布尔公式写法自动翻译：
//      点引用：YX[1001] / YX(1001) / @1001 -> yx(1001)；YC[2001] / YC(2001) -> yc(2001)；
//      逻辑符：&& / AND -> and；|| / OR -> or；! / NOT -> not；
//      比较符：!= / <> -> ~=；单等号 = -> ==；
//      纯布尔公式自动包装为返回 1/0 数值，兼容 LuaRuleEvaluator（>0 满足、0 不满足、负数提示码）。
class ARP_WF_EXPORT Ns3000RuleTranslator : public RuleTranslator {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::Ns3000RuleTranslator)

public:
    bool toLua(const QString &WFEXP, QString *lua, QString *error) const override;
};

}  // namespace wf
}  // namespace arp

#endif
