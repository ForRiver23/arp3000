#include "arp/seqctrl/condition_evaluator.h"

#include "arp/calc/engine.h"
#include "arp/calc/value.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"

#include <cmath>

namespace arp {
namespace seqctrl {

namespace {

// 代理 PointSource：记录求值期间是否读到缺失或品质不可用的测点，
// 杜绝 Lua 原生 `~=` / `not (==)` 在 MISSING 上误判为真值放行，也避免 `==` 在缺失点上误判为假。
class TrackingPointSource : public calc::PointSource {
public:
    explicit TrackingPointSource(calc::PointSource *inner)
        : m_inner(inner), m_sawMissing(false) {}

    bool sawMissing() const { return m_sawMissing; }

    bool readPoint(calc::PointType type, qint64 id, calc::PointValue *out) override {
        if (m_inner == nullptr) {
            m_sawMissing = true;
            return false;
        }
        if (!m_inner->readPoint(type, id, out)) {
            m_sawMissing = true;
            return false;
        }
        if (out == nullptr || !out->usable) {
            m_sawMissing = true;
        }
        return true;
    }

private:
    calc::PointSource *m_inner;
    bool m_sawMissing;
};

}  // namespace

RtdbPointSource::RtdbPointSource(const rtdb::RtdbMng *rtdb) : m_rtdb(rtdb) {}

bool RtdbPointSource::readPoint(calc::PointType type, qint64 id, calc::PointValue *out) {
    if (m_rtdb == nullptr || !m_rtdb->isOpen() || out == nullptr || id <= 0) {
        return false;
    }
    if (type == calc::PointType::Analog || type == calc::PointType::Calculation) {
        rtdb::AnalogValue v = rtdb::AnalogValue::empty();
        if (!m_rtdb->readYc(id, &v)) {
            return false;
        }
        out->value = v.REALVALUE;
        out->quality = v.STATUS;
        // 与五防 StateView 口径一致：仅 Blocked/NonTopical/Invalid 不可用，允许人工置数 Substituted。
        out->usable = !scada::quality::blocksValue(v.STATUS);
        return true;
    }
    if (type == calc::PointType::Digital) {
        rtdb::DigitalValue v = rtdb::DigitalValue::empty();
        if (!m_rtdb->readYx(id, &v)) {
            return false;
        }
        out->value = v.REALVALUE;
        out->quality = v.STATUS;
        out->usable =
            !scada::quality::blocksValue(v.STATUS) && (v.REALVALUE == 0.0 || v.REALVALUE == 1.0);
        return true;
    }
    if (type == calc::PointType::Accumulator) {
        rtdb::PowerValue v = rtdb::PowerValue::empty();
        if (!m_rtdb->readPower(id, &v)) {
            return false;
        }
        out->value = v.REALVALUE;
        out->quality = v.STATUS;
        out->usable = !scada::quality::blocksValue(v.STATUS);
        return true;
    }
    return false;
}

SimulatedPointSource::SimulatedPointSource(calc::PointSource *base) : m_base(base) {}

void SimulatedPointSource::setDigital(qint64 id, double value, qint64 quality, bool usable) {
    calc::PointValue pv;
    pv.value = value;
    pv.quality = quality;
    pv.usable = usable && !scada::quality::blocksValue(quality);
    m_digitals.insert(id, pv);
}

bool SimulatedPointSource::readPoint(calc::PointType type, qint64 id, calc::PointValue *out) {
    if (out == nullptr) {
        return false;
    }
    if (type == calc::PointType::Digital && m_digitals.contains(id)) {
        *out = m_digitals.value(id);
        return true;
    }
    return m_base != nullptr ? m_base->readPoint(type, id, out) : false;
}

ConditionEvaluator::ConditionEvaluator() : m_engine(new calc::Engine()) {}

ConditionEvaluator::~ConditionEvaluator() { clearCache(); }

bool ConditionEvaluator::isReady() const { return m_engine && m_engine->isReady(); }

QString ConditionEvaluator::initError() const {
    return m_engine ? m_engine->initError() : QStringLiteral("计算引擎未初始化");
}

void ConditionEvaluator::clearCache() {
    if (m_engine) {
        for (QHash<QString, int>::const_iterator it = m_handles.constBegin();
             it != m_handles.constEnd(); ++it) {
            if (it.value() > 0) {
                m_engine->release(it.value());
            }
        }
    }
    m_handles.clear();
    m_compileErrors.clear();
}

int ConditionEvaluator::compileCached(const QString &expression, QString *error) {
    const QString trimmed = expression.trimmed();
    if (trimmed.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("条件表达式为空");
        }
        return 0;
    }
    const QHash<QString, int>::const_iterator hit = m_handles.constFind(trimmed);
    if (hit != m_handles.constEnd()) {
        return hit.value();
    }
    const QHash<QString, QString>::const_iterator errIt = m_compileErrors.constFind(trimmed);
    if (errIt != m_compileErrors.constEnd()) {
        if (error != nullptr) {
            *error = errIt.value();
        }
        return 0;
    }
    QString err;
    const int handle = m_engine->compileLua(trimmed, &err);
    if (handle <= 0) {
        m_compileErrors.insert(trimmed, err);
        if (error != nullptr) {
            *error = err;
        }
        return 0;
    }
    m_handles.insert(trimmed, handle);
    return handle;
}

bool ConditionEvaluator::validateExpression(const QString &expression, QString *error) {
    if (!isReady()) {
        if (error != nullptr) {
            *error = initError();
        }
        return false;
    }
    return compileCached(expression, error) > 0;
}

ConditionOutcome ConditionEvaluator::evaluate(const QString &expression,
                                              calc::PointSource *source) {
    ConditionOutcome out;
    if (!isReady()) {
        out.verdict = ConditionVerdict::Error;
        out.detail = initError();
        return out;
    }
    QString compileErr;
    const int handle = compileCached(expression, &compileErr);
    if (handle <= 0) {
        out.verdict = ConditionVerdict::Error;
        out.detail = compileErr;
        return out;
    }

    TrackingPointSource tracker(source);
    m_engine->setPointSource(&tracker);
    const calc::Value val = m_engine->execute(handle);
    m_engine->setPointSource(nullptr);

    if (val.kind == calc::Value::Kind::Number) {
        if (!std::isfinite(val.number)) {
            out.verdict = ConditionVerdict::Error;
            out.detail = QStringLiteral("表达式求值结果为非有限数");
            return out;
        }
        if (tracker.sawMissing()) {
            out.verdict = ConditionVerdict::Unknown;
            out.detail = QStringLiteral("测点缺失或品质不可用");
            return out;
        }
        out.numericValue = val.number;
        out.verdict = (std::fabs(val.number) > 1e-9) ? ConditionVerdict::Satisfied
                                                     : ConditionVerdict::NotSatisfied;
        return out;
    }
    if (val.kind == calc::Value::Kind::Missing || val.kind == calc::Value::Kind::Blank) {
        out.verdict = ConditionVerdict::Unknown;
        out.detail = QStringLiteral("测点缺失或品质不可用");
        return out;
    }
    out.verdict = ConditionVerdict::Error;
    out.detail = val.message.isEmpty() ? QStringLiteral("表达式求值错误") : val.message;
    return out;
}

}  // namespace seqctrl
}  // namespace arp
