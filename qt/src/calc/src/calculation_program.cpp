#include "arp/calc/calculation_program.h"

#include "arp/calc/engine.h"

#include <QObject>

#include <algorithm>

namespace arp {
namespace calc {

CalculationProgram::CalculationProgram(Engine *engine)
    : m_engine(engine)
{
}

CalculationProgram::~CalculationProgram()
{
    const QList<int> handles = m_calculations.values() + m_scripts.values();
    for (int i = 0; i < handles.size(); ++i) {
        m_engine->release(handles.at(i));
    }
}

bool CalculationProgram::addFunction(const QString &name, const QByteArray &expression, QString *error)
{
    return m_engine->defineFunction(name.trimmed(), QString::fromUtf8(expression), error);
}

bool CalculationProgram::add(QHash<qint64, int> *table, qint64 id, const QString &source, QString *error)
{
    const int handle = m_engine->compileLua(source, error);
    if (handle == 0) {
        return false;
    }
    if (table->contains(id)) {
        m_engine->release(table->value(id));
    }
    table->insert(id, handle);
    return true;
}

bool CalculationProgram::addCalculation(qint64 calcId, const QByteArray &expression, QString *error)
{
    return add(&m_calculations, calcId, QString::fromUtf8(expression), error);
}

bool CalculationProgram::addScript(qint64 scriptId, const QString &script, QString *error)
{
    return add(&m_scripts, scriptId, script, error);
}

QList<qint64> CalculationProgram::calculationIds() const
{
    QList<qint64> ids = m_calculations.keys();
    std::sort(ids.begin(), ids.end());
    return ids;
}

QList<qint64> CalculationProgram::scriptIds() const
{
    QList<qint64> ids = m_scripts.keys();
    std::sort(ids.begin(), ids.end());
    return ids;
}

Value CalculationProgram::evaluate(const QHash<qint64, int> &table, qint64 id)
{
    if (!table.contains(id)) {
        return Value::makeError(QObject::tr("编号 %1 没有登记。").arg(id));
    }
    return m_engine->execute(table.value(id));
}

Value CalculationProgram::evaluateCalculation(qint64 calcId)
{
    return evaluate(m_calculations, calcId);
}

Value CalculationProgram::evaluateScript(qint64 scriptId)
{
    return evaluate(m_scripts, scriptId);
}

} // namespace calc
} // namespace arp
