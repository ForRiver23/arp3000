#ifndef ARP_SCADA_WF_RULE_HINT_H
#define ARP_SCADA_WF_RULE_HINT_H

#include <QString>
#include <QtGlobal>

#include <memory>

namespace arp {
namespace db {
class Database;
}
namespace rtdb {
class RtdbMng;
}
namespace wf {
class LuaRuleEvaluator;
class WfConfig;
}

namespace scada {

// 五防不通过时写进 HTOPERATIONLOG.OPERATIONMSG 的规则提示。命令里只带违反的规则号（CFGWFRULE.RULEID），
// 规则与提示没有固定的对应列：按 arp_wf 的约定（wf_convention.h），提示编码由规则求值得出（NEED(条件, 编码)
// 不满足得 -编码），再按 CFGWFRULEWARNINGTYPE.WARNINGCODE 取 WARNINGINFO。所以这里用 arp_wf 的配置装载与
// 求值器，对当前实时断面把这条规则再求一次，与人机校验同一套写法。
// 规则找不到或已失效、现在已经满足、状态不明、规则有误、没有提示编码或提示为空时返回空串（记录里只记规则号）。
class WfRuleHint {
public:
    WfRuleHint();
    ~WfRuleHint();

    // 启动时装五防配置（arp_wf 的 WfConfigLoader）。装不上返回假，之后 hintFor 一律返回空串。
    bool load(arp::db::Database *db, QString *error);
    void swap(WfRuleHint *other);
    QString hintFor(qint64 ruleId, const rtdb::RtdbMng *realtime);

private:
    WfRuleHint(const WfRuleHint &) = delete;
    WfRuleHint &operator=(const WfRuleHint &) = delete;

    std::unique_ptr<wf::WfConfig> m_config;
    std::unique_ptr<wf::LuaRuleEvaluator> m_evaluator;
};

}  // namespace scada
}  // namespace arp

#endif
