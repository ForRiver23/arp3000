#ifndef ARP_SEQCTRL_CONDITION_EVALUATOR_H
#define ARP_SEQCTRL_CONDITION_EVALUATOR_H

#include "arp/calc/engine.h"
#include "arp/calc/point_source.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QString>
#include <QtGlobal>

#include <memory>

namespace arp {
namespace seqctrl {

// 条件公式求值结论（严格区分满足、不满足、测点缺失/品质无效、公式错误）。
enum class ConditionVerdict {
    Satisfied = 0,
    NotSatisfied = 1,
    Unknown = 2,
    Error = 3
};

struct ConditionOutcome {
    ConditionVerdict verdict;
    double numericValue;
    QString detail;

    ConditionOutcome()
        : verdict(ConditionVerdict::Error)
        , numericValue(0.0)
    {
    }
};

// 实时库取点适配器：供 arp_calc Lua 沙箱读取 yc(id)/yx(id)/ym(id)，并自动拦截坏品质点。
class RtdbPointSource : public calc::PointSource {
public:
    explicit RtdbPointSource(const rtdb::RtdbMng* rtdb);

    bool readPoint(calc::PointType type, qint64 id, calc::PointValue* out) override;

private:
    const rtdb::RtdbMng* m_rtdb;
};

// 模拟断面取点适配器：供模拟预演与纯内存单元测试使用，可叠加模拟操作后的开关变位。
class SimulatedPointSource : public calc::PointSource {
public:
    explicit SimulatedPointSource(calc::PointSource* base = nullptr);

    void setAnalog(qint64 id, double value, qint64 quality = 0, bool usable = true);
    void setDigital(qint64 id, double value, qint64 quality = 0, bool usable = true);
    void setPower(qint64 id, double value, qint64 quality = 0, bool usable = true);

    bool readPoint(calc::PointType type, qint64 id, calc::PointValue* out) override;

private:
    calc::PointSource* m_base;
    QHash<qint64, calc::PointValue> m_analogs;
    QHash<qint64, calc::PointValue> m_digitals;
    QHash<qint64, calc::PointValue> m_powers;
};

// 顺控条件表达式求值器：基于 arp_calc 的 Lua 5.4 安全沙箱，缓存编译句柄。
// 支持 yc(id)、yx(id)、ym(id) 与 EQ/NE/LT/LE/GT/GE/AND/OR/NOT/ABS/SUM 等全部内置函数，
// 以及标准 Lua 布尔/数值表达式（非 0 / true 为满足，0 / false 为不满足，MISSING 为 Unknown）。
class ConditionEvaluator {
public:
    ConditionEvaluator();
    ~ConditionEvaluator();

    bool isReady() const;
    QString initError() const;

    // 仅检查语法是否可编译（供静态校验器调用）。
    bool validateExpression(const QString& expression, QString* error);

    // 在指定取点源上求值表达式。
    ConditionOutcome evaluate(const QString& expression, calc::PointSource* source);

    // 清空编译缓存（配置热重载时调用）。
    void clearCache();

private:
    ConditionEvaluator(const ConditionEvaluator&) = delete;
    ConditionEvaluator& operator=(const ConditionEvaluator&) = delete;

    int compileCached(const QString& expression, QString* error);

    std::unique_ptr<calc::Engine> m_engine;
    QHash<QString, int> m_handles;
    QHash<QString, QString> m_compileErrors;
};

}  // namespace seqctrl
}  // namespace arp

#endif  // ARP_SEQCTRL_CONDITION_EVALUATOR_H
