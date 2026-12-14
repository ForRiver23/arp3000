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
// NEED：条件缺数或出错时原样传下去（状态不明、规则有误），满足得 1，不满足得负的提示编码。
const char kNeedDefinition[] =
    "function(cond, code)\n"
    "  if ISERROR(cond) == 1 then return __SCALAR(cond) end\n"
    "  if NE(cond, 0) == 1 then return 1 end\n"
    "  return -(tonumber(code) or 0)\n"
    "end";
// ALL：第一个不是「满足」（大于 0 的数或真）的项就是结果；没有参数的项按缺数。
const char kAllDefinition[] =
    "function(...)\n"
    "  for i = 1, select('#', ...) do\n"
    "    local v = select(i, ...)\n"
    "    if v == nil then return MISSING end\n"
    "    if not (v == true or (type(v) == 'number' and v > 0)) then return v end\n"
    "  end\n"
    "  return 1\n"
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
        if (!state.usable) {
            m_sawMissing = true;
        }
        out->value = state.value;
        out->quality = state.quality;
        out->usable = state.usable;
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
            if (value.number > 0.0) {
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
