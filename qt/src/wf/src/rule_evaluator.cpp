#include "arp/wf/rule_evaluator.h"

#include "arp/wf/state_view.h"

#include "arp/calc/engine.h"
#include "arp/calc/point_source.h"
#include "arp/calc/value.h"

#include <QCoreApplication>

#include <cmath>

namespace arp {
namespace wf {

namespace {

// 五防规则用的两个函数，结果约定见 wf_convention.h。只用沙箱里有的 base 函数和公共函数库。
// NEED：条件缺数、非有限数或出错时原样传下去（状态不明、规则有误），严格大于 0 满足得 1，否则得负的提示编码。
const char kNeedDefinition[] =
    "function(cond, code)\n"
    "  local s = __SCALAR(cond)\n"
    "  if ISERROR(s) == 1 then return s end\n"
    "  if type(s) ~= 'number' or (s - s) ~= 0 then return MISSING end\n"
    "  if s > 0 then return 1 end\n"
    "  return -(tonumber(code) or 0)\n"
    "end";
// ALL：第一个不是「满足」（大于 0 的有限数或真）的项就是结果；没有参数的项按缺数。
const char kAllDefinition[] =
    "function(...)\n"
    "  for i = 1, select('#', ...) do\n"
    "    local v = select(i, ...)\n"
    "    if v == nil then return MISSING end\n"
    "    if type(v) == 'number' and (v - v) ~= 0 then return MISSING end\n"
    "    if not (v == true or (type(v) == 'number' and v > 0)) then return v end\n"
    "  end\n"
    "  return 1\n"
    "end";
// WF_NOT / WF_AND / WF_OR：与 ALL()/evaluate() 统一真值口径（有限数 > 0 为真，<= 0 为假），
// 严格拦截 NaN/Inf（返回 MISSING 故障安全）并传播 MISSING/BLANK/错误对象（错误优先于缺数），
// 同时保留 NEED() 违反时返回的负提示码（避免 -code 因 ~= 0 被误判为真而 fail-open）。
const char kWfNotDefinition[] =
    "function(a)\n"
    "  local s = __SCALAR(a)\n"
    "  if ISERROR(s) == 1 then return s end\n"
    "  if type(s) ~= 'number' or (s - s) ~= 0 then return MISSING end\n"
    "  return (s > 0) and 0 or 1\n"
    "end";
const char kWfAndDefinition[] =
    "function(a, b)\n"
    "  local sa = __SCALAR(a)\n"
    "  local sb = __SCALAR(b)\n"
    "  if ISERROR(sa) == 1 then\n"
    "    if ISERROR(sb) == 1 and ISMISSING(sa) and not ISMISSING(sb) then return sb end\n"
    "    return sa\n"
    "  end\n"
    "  if ISERROR(sb) == 1 then return sb end\n"
    "  if type(sa) ~= 'number' or (sa - sa) ~= 0 or type(sb) ~= 'number' or (sb - sb) ~= 0 then\n"
    "    return MISSING\n"
    "  end\n"
    "  if sa <= 0 then return (sa < 0) and sa or 0 end\n"
    "  if sb <= 0 then return (sb < 0) and sb or 0 end\n"
    "  return 1\n"
    "end";
const char kWfOrDefinition[] =
    "function(a, b)\n"
    "  local sa = __SCALAR(a)\n"
    "  local sb = __SCALAR(b)\n"
    "  if ISERROR(sa) == 1 then\n"
    "    if ISERROR(sb) == 1 and ISMISSING(sa) and not ISMISSING(sb) then return sb end\n"
    "    return sa\n"
    "  end\n"
    "  if ISERROR(sb) == 1 then return sb end\n"
    "  if type(sa) ~= 'number' or (sa - sa) ~= 0 or type(sb) ~= 'number' or (sb - sb) ~= 0 then\n"
    "    return MISSING\n"
    "  end\n"
    "  if sa > 0 or sb > 0 then return 1 end\n"
    "  if sa < 0 then return sa end\n"
    "  if sb < 0 then return sb end\n"
    "  return 0\n"
    "end";

// 把五防断面交给计算引擎取点：yx 读遥信、yc 读遥测，其他类型找不到。
// 同时记录求值期间是否读到缺数或品质不可用点，防止 Lua 原生 `~=` / `not (==)` 把 MISSING 当作真值放行。
class ViewPointSource : public calc::PointSource {
public:
    explicit ViewPointSource(const StateView *view) : m_view(view), m_sawMissing(false) {}

    bool sawMissing() const { return m_sawMissing; }

    bool readPoint(calc::PointType type, qint64 id, calc::PointValue *out) override {
        PointState state;
        bool found = false;
        if (type == calc::PointType::Digital) {
            found = m_view->readDigital(id, &state);
        } else if (type == calc::PointType::Analog) {
            found = m_view->readAnalog(id, &state);
        }
        if (!found) {
            m_sawMissing = true;
            return false;
        }
        if (!state.usable || !std::isfinite(state.value)) {
            m_sawMissing = true;
            out->usable = false;
        } else {
            out->usable = true;
        }
        out->value = state.value;
        out->quality = state.quality;
        return true;
    }

private:
    const StateView *m_view;
    bool m_sawMissing;
};

}  // namespace

RuleTranslator::~RuleTranslator() {}

bool LuaRuleTranslator::toLua(const QString &WFEXP, QString *lua, QString *error) const {
    const QString trimmed = WFEXP.trimmed();
    if (trimmed.isEmpty()) {
        *error = QCoreApplication::translate("arp::wf::LuaRuleTranslator", "规则表达式为空");
        return false;
    }
    *lua = trimmed;
    return true;
}

RuleEvaluator::~RuleEvaluator() {}

LuaRuleEvaluator::LuaRuleEvaluator(const RuleTranslator *translator)
    : m_translator(translator == nullptr ? &m_defaultTranslator : translator),
      m_engine(new calc::Engine()) {
    if (!m_engine->isReady()) {
        m_initError = m_engine->initError();
        return;
    }
    QString error;
    if (!m_engine->defineFunction(QStringLiteral("NEED"), QString::fromLatin1(kNeedDefinition),
                                  &error) ||
        !m_engine->defineFunction(QStringLiteral("ALL"), QString::fromLatin1(kAllDefinition),
                                  &error) ||
        !m_engine->defineFunction(QStringLiteral("WF_NOT"), QString::fromLatin1(kWfNotDefinition),
                                  &error) ||
        !m_engine->defineFunction(QStringLiteral("WF_AND"), QString::fromLatin1(kWfAndDefinition),
                                  &error) ||
        !m_engine->defineFunction(QStringLiteral("WF_OR"), QString::fromLatin1(kWfOrDefinition),
                                  &error)) {
        m_initError = error;
    }
}

LuaRuleEvaluator::~LuaRuleEvaluator() {}

int LuaRuleEvaluator::handleOf(const QString &WFEXP, QString *detail) {
    const auto known = m_handles.constFind(WFEXP);
    if (known != m_handles.constEnd()) {
        return known.value();
    }
    const auto failed = m_failures.constFind(WFEXP);
    if (failed != m_failures.constEnd()) {
        *detail = failed.value();
        return 0;
    }
    QString lua;
    QString error;
    int handle = 0;
    if (m_translator->toLua(WFEXP, &lua, &error)) {
        handle = m_engine->compileLua(lua, &error);
    }
    if (handle == 0) {
        m_failures.insert(WFEXP, error);
        *detail = error;
        return 0;
    }
    m_handles.insert(WFEXP, handle);
    return handle;
}

RuleOutcome LuaRuleEvaluator::evaluate(const QString &WFEXP, const StateView &view) {
    RuleOutcome outcome;
    if (!m_initError.isEmpty()) {
        outcome.verdict = RuleOutcome::Verdict::Invalid;
        outcome.detail = m_initError;
        return outcome;
    }
    const int handle = handleOf(WFEXP, &outcome.detail);
    if (handle == 0) {
        outcome.verdict = RuleOutcome::Verdict::Invalid;
        return outcome;
    }
    ViewPointSource points(&view);
    m_engine->setPointSource(&points);
    const calc::Value value = m_engine->execute(handle);
    m_engine->setPointSource(nullptr);

    switch (value.kind) {
        case calc::Value::Kind::Number:
            if (!std::isfinite(value.number)) {
                outcome.verdict = RuleOutcome::Verdict::StateUnknown;
                outcome.detail = QStringLiteral("规则表达式返回非有限数值");
            } else if (value.number > 0.0) {
                outcome.verdict = points.sawMissing() ? RuleOutcome::Verdict::StateUnknown
                                                      : RuleOutcome::Verdict::Satisfied;
            } else {
                outcome.verdict = RuleOutcome::Verdict::Violated;
                outcome.warningCode =
                    value.number < 0.0 ? static_cast<qint64>(std::llround(-value.number)) : 0;
            }
            break;
        case calc::Value::Kind::Missing:
        case calc::Value::Kind::Blank:
            outcome.verdict = RuleOutcome::Verdict::StateUnknown;
            break;
        case calc::Value::Kind::Text:
            outcome.verdict = RuleOutcome::Verdict::Invalid;
            outcome.detail = QStringLiteral("规则表达式返回了文本值，应返回数值");
            break;
        case calc::Value::Kind::Error:
            outcome.verdict = RuleOutcome::Verdict::Invalid;
            outcome.detail = value.message;
            break;
    }
    return outcome;
}

}  // namespace wf
}  // namespace arp
