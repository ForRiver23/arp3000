#ifndef ARP_CALC_CALCULATION_PROGRAM_H
#define ARP_CALC_CALCULATION_PROGRAM_H

#include "arp/calc/value.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace calc {

class Engine;

/*
 * 计算量与脚本，按 Lua 写法装进引擎求值。宿主（scada 一侧的实时计算）从配置库读出这三张表的行交给它：
 *  - 函数表 FUNCTABLE：NAME 是函数名，EXPRESSION（BLOB，按 UTF-8 文本）是 Lua 函数定义
 *    `function(a, b) ... end`，之后各计算量都能调用；
 *  - 计算量 RTCALCULATION：EXPRESSION（BLOB，按 UTF-8 文本）是 Lua 表达式（如 `yc(101) + yc(102)`）
 *    或语句块（用 return 给出结果），按 CALCID 登记；
 *  - 脚本 RTSCRIPTEXPRESSINFO：SCRIPTEXP 是 Lua 语句块，按 SCRIPTID 登记。
 * 一次编译，按需多次求值；取点经 Engine::setPointSource。
 * 不读写 MIDCODE、SCRIPTMIDCODE 等中间码列（原系统的编码格式未知），也不读写其余列。
 * NS3000 原有的表达式写法与 Lua 不同，转换器要等现场样例，见 README。
 */
class ARP_CALC_EXPORT CalculationProgram {
public:
    explicit CalculationProgram(Engine *engine);
    ~CalculationProgram();

    bool addFunction(const QString &name, const QByteArray &expression, QString *error);
    bool addCalculation(qint64 calcId, const QByteArray &expression, QString *error);
    bool addScript(qint64 scriptId, const QString &script, QString *error);

    QList<qint64> calculationIds() const;
    QList<qint64> scriptIds() const;

    /* 没有登记的编号返回错误。 */
    Value evaluateCalculation(qint64 calcId);
    Value evaluateScript(qint64 scriptId);

private:
    CalculationProgram(const CalculationProgram &) = delete;
    CalculationProgram &operator=(const CalculationProgram &) = delete;

    bool add(QHash<qint64, int> *table, qint64 id, const QString &source, QString *error);
    Value evaluate(const QHash<qint64, int> &table, qint64 id);

    Engine *m_engine;
    QHash<qint64, int> m_calculations;
    QHash<qint64, int> m_scripts;
};

} // namespace calc
} // namespace arp

#endif
