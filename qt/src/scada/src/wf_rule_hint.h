#ifndef ARP_SCADA_WF_RULE_HINT_H
#define ARP_SCADA_WF_RULE_HINT_H

#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include <QString>
#include <QVector>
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
class IntegratedChecker;
class LuaRuleEvaluator;
class WfConfig;
}

namespace scada {

// 五防规则提示与服务端一体化五防独立复核器：
//   1. hintFor()：五防不通过时按规则号再求一次规则，取提示文字写进 HTOPERATIONLOG；
//   2. verify()：SEAM-01 服务端独立复核——当 SYSINFOTABLE 启用一体化五防（ISWFEXIST!=0 && WFTYPE==1）时，
//      基于实时库最新断面与挂牌独立复算挂牌硬闭锁与 CFGWFRULE，杜绝客户端伪造 wfResult==1 旁路五防。
class WfRuleHint {
public:
    WfRuleHint();
    ~WfRuleHint();

    // 启动或配置变更时装五防配置（arp_wf 的 WfConfigLoader）。
    bool load(arp::db::Database *db, QString *error);
    void swap(WfRuleHint *other);
    void syncSigns(const QVector<CfgSignModel> &models, const QVector<ActiveSign> &signs);
    QString hintFor(qint64 ruleId, const rtdb::RtdbMng *realtime);
    WfVerifyResult verify(const SysInfo &sysInfo, const RtControl &row,
                          const ControlCommand &command, const rtdb::RtdbMng *realtime);

private:
    WfRuleHint(const WfRuleHint &) = delete;
    WfRuleHint &operator=(const WfRuleHint &) = delete;

    std::unique_ptr<wf::WfConfig> m_config;
    std::unique_ptr<wf::LuaRuleEvaluator> m_evaluator;
    std::unique_ptr<wf::IntegratedChecker> m_integrated;
};

}  // namespace scada
}  // namespace arp

#endif
