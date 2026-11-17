#include "calc_runner.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"

#include <QCoreApplication>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace arp {
namespace scada {
namespace {

// 两个 double 按位相同（NaN 与 NaN、+0 与 -0 都按位比较），用来判断要不要再写。
bool sameBits(double a, double b)
{
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

// 遥信的结果：0 到 3 的整数才能写（与前置写 writeYx 的取值相同）。
bool validDigital(double value)
{
    return value >= 0.0 && value <= 3.0 && std::floor(value) == value;
}

}  // namespace

namespace {

calc::Engine::Limits limitsWithMemory(qint64 memoryBytes)
{
    calc::Engine::Limits limits;
    limits.maxMemoryBytes = memoryBytes;
    return limits;
}

}  // namespace

CalcRunner::CalcRunner(rtdb::RtdbMng *realtime, qint64 memoryBytes)
    : m_realtime(realtime)
    , m_capacityWarning(realtime)
    , m_engine(limitsWithMemory(memoryBytes))
    , m_program(&m_engine)
    , m_cycle(0)
    , m_evaluating(false)
    , m_current(0)
    , m_orderDirty(false)
    , m_newDependency(false)
    , m_writes(0)
    , m_writeFailures(0)
    , m_reorders(0)
{
    m_engine.setPointSource(this);
}

CalcRunner::~CalcRunner()
{
    m_engine.setPointSource(nullptr);
}

bool CalcRunner::ready(QString *error) const
{
    if (!m_engine.isReady()) {
        *error = m_engine.initError();
        return false;
    }
    return true;
}

bool CalcRunner::addFunction(const QString &name, const QByteArray &lua, QString *error)
{
    return m_program.addFunction(name, lua, error);
}

bool CalcRunner::addCalculation(qint64 calcId, const QByteArray &lua, QString *error)
{
    if (!m_program.addCalculation(calcId, lua, error)) {
        return false;
    }
    m_registered.insert(calcId);
    m_orderDirty = true;
    return true;
}

bool CalcRunner::hasCalculation(qint64 calcId) const
{
    return m_registered.contains(calcId);
}

void CalcRunner::addTarget(qint64 calcId, calc::PointType pointType, qint64 pointId)
{
    m_targets[calcId].append(qMakePair(pointType, pointId));
}

int CalcRunner::calculationCount() const
{
    return m_registered.size();
}

int CalcRunner::targetCount() const
{
    int count = 0;
    for (QHash<qint64, QList<QPair<calc::PointType, qint64>>>::const_iterator it
         = m_targets.constBegin();
         it != m_targets.constEnd(); ++it) {
        count += it.value().size();
    }
    return count;
}

qint64 CalcRunner::memoryInUse() const
{
    return m_engine.memoryInUse();
}

bool CalcRunner::memoryNearLimit() const
{
    return m_engine.memoryInUse() > m_engine.limits().maxMemoryBytes / 4 * 3;
}

void CalcRunner::runCycle(qint64 nowMs)
{
    evaluateAll(nowMs, true);
}

void CalcRunner::evaluateAll(qint64 nowMs, bool write)
{
    if (m_orderDirty) {
        m_orderDirty = false;
        rebuildOrder();
        if (m_newDependency) {
            m_newDependency = false;
            m_reorders += 1;
        }
    }
    m_cycle += 1;
    m_evaluating = true;
    for (int i = 0; i < m_order.size(); ++i) {
        const qint64 calcId = m_order.at(i);
        m_current = calcId;
        Result &slot = m_results[calcId];
        slot.value = m_program.evaluateCalculation(calcId);
        slot.cycle = m_cycle;
        if (write) {
            writeTargets(calcId, slot.value, nowMs);
        }
    }
    m_evaluating = false;
}

void CalcRunner::prime()
{
    // 上一轮结果取目标点断面上的值：目标点就是这个计算量上次写出的结果（主机同步过来的也是）。
    // cycle 记成当前轮，下一轮 runCycle 时它就是「上一轮」的值。
    for (auto it = m_targets.constBegin(); it != m_targets.constEnd(); ++it) {
        if (it.value().isEmpty()) {
            continue;
        }
        calc::PointValue image;
        if (readPoint(it.value().first().first, it.value().first().second, &image)
            && image.usable) {
            Result seeded;
            seeded.value = calc::Value::makeNumber(image.value);
            seeded.cycle = m_cycle;
            m_results.insert(it.key(), seeded);
        }
    }
    // 空算一轮只为记下依赖、排好顺序；算出的结果不留，轮数也退回去，免得自引用的计算量多走一步。
    const QHash<qint64, Result> seeded = m_results;
    const qint64 cycle = m_cycle;
    evaluateAll(0, false);
    m_results = seeded;
    m_cycle = cycle;
}

void CalcRunner::forgetWritten()
{
    m_written.clear();
}

bool CalcRunner::readPoint(calc::PointType type, qint64 id, calc::PointValue *out)
{
    switch (type) {
    case calc::PointType::Analog: {
        rtdb::AnalogValue value;
        if (!m_realtime->readYc(id, &value)) {
            return false;
        }
        out->value = value.REALVALUE;
        out->quality = value.STATUS;
        out->usable = !quality::blocksValue(value.STATUS);
        return true;
    }
    case calc::PointType::Digital: {
        rtdb::DigitalValue value;
        if (!m_realtime->readYx(id, &value)) {
            return false;
        }
        out->value = value.REALVALUE;
        out->quality = value.STATUS;
        out->usable = !quality::blocksValue(value.STATUS);
        return true;
    }
    case calc::PointType::Accumulator: {
        rtdb::PowerValue value;
        if (!m_realtime->readPower(id, &value)) {
            return false;
        }
        out->value = value.REALVALUE;
        out->quality = value.STATUS;
        out->usable = !quality::blocksValue(value.STATUS);
        return true;
    }
    case calc::PointType::Calculation:
        break;
    }
    QHash<qint64, Result>::const_iterator it = m_results.constFind(id);
    const bool stale = it == m_results.constEnd() || it.value().cycle != m_cycle;
    if (m_evaluating && stale && hasCalculation(id)) {
        QSet<qint64> &dependencies = m_dependencies[m_current];
        if (!dependencies.contains(id)) {
            dependencies.insert(id);
            m_orderDirty = true;
            m_newDependency = true;
        }
    }
    if (it == m_results.constEnd()) {
        return false;
    }
    const calc::Value &value = it.value().value;
    if (value.isNumber()) {
        out->value = value.number;
        out->quality = 0;
        out->usable = true;
    } else {
        out->value = 0.0;
        out->quality = quality::Invalid;
        out->usable = false;
    }
    return true;
}

bool CalcRunner::result(qint64 calcId, calc::Value *out) const
{
    QHash<qint64, Result>::const_iterator it = m_results.constFind(calcId);
    if (it == m_results.constEnd()) {
        return false;
    }
    *out = it.value().value;
    return true;
}

QList<qint64> CalcRunner::order() const
{
    return m_order;
}

qint64 CalcRunner::cycles() const
{
    return m_cycle;
}

qint64 CalcRunner::writes() const
{
    return m_writes;
}

qint64 CalcRunner::writeFailures() const
{
    return m_writeFailures;
}

int CalcRunner::reorders() const
{
    return m_reorders;
}

void CalcRunner::writeTargets(qint64 calcId, const calc::Value &value, qint64 nowMs)
{
    QHash<qint64, QList<QPair<calc::PointType, qint64>>>::const_iterator it
        = m_targets.constFind(calcId);
    if (it == m_targets.constEnd()) {
        return;
    }
    const QList<QPair<calc::PointType, qint64>> &targets = it.value();
    for (int i = 0; i < targets.size(); ++i) {
        const calc::PointType pointType = targets.at(i).first;
        const qint64 pointId = targets.at(i).second;
        bool good = value.isNumber() && std::isfinite(value.number);
        if (good && pointType == calc::PointType::Digital) {
            good = validDigital(value.number);
        }
        const qint64 status = good ? 0 : quality::Invalid;
        const PointKey key(static_cast<int>(pointType), pointId);
        QHash<PointKey, Written>::const_iterator last = m_written.constFind(key);
        // 品质无效时值沿用断面上原来的值；上次已经写过无效就不再读断面。
        if (!good && last != m_written.constEnd() && last.value().status == status) {
            continue;
        }
        const double number = good ? value.number : imageValue(pointType, pointId);
        if (last != m_written.constEnd() && last.value().status == status
            && sameBits(last.value().value, number)) {
            continue;
        }
        if (writePoint(pointType, pointId, number, status, nowMs)) {
            Written written;
            written.value = number;
            written.status = status;
            m_written.insert(key, written);
            m_writes += 1;
        } else {
            m_writeFailures += 1;
        }
    }
}

bool CalcRunner::writePoint(calc::PointType pointType, qint64 pointId, double value,
                            qint64 status, qint64 nowMs)
{
    rtdb::WriteStatus written = rtdb::kOk;
    rtdb::CapacityWarning::Target target = rtdb::CapacityWarning::Target::Analog;
    if (pointType == calc::PointType::Digital) {
        rtdb::DigitalValue digital;
        digital.YXSIGNALID = pointId;
        digital.REALVALUE = value;
        digital.STATUS = status;
        digital.CURRENTTIMETAG = nowMs;
        digital.unacked = 0;
        written = m_realtime->writeYx(digital);
        target = rtdb::CapacityWarning::Target::Digital;
    } else if (pointType == calc::PointType::Accumulator) {
        rtdb::PowerValue power;
        power.YMSIGNALID = pointId;
        power.REALVALUE = value;
        power.STATUS = status;
        power.CURRENTTIMETAG = nowMs;
        written = m_realtime->writeYm(power);
        target = rtdb::CapacityWarning::Target::Power;
    } else {
        rtdb::AnalogValue analog;
        analog.YCSIGNALID = pointId;
        analog.REALVALUE = value;
        analog.STATUS = status;
        analog.CURRENTTIMETAG = nowMs;
        analog.BREAKLIMIT = 0;
        written = m_realtime->writeYc(analog);
    }
    QString text;
    if (m_capacityWarning.note(target, written, pointId, &text)) {
        const QByteArray program = QCoreApplication::applicationName().toUtf8();
        const QByteArray bytes = text.toUtf8();
        std::fprintf(stderr, "%s: %s\n", program.constData(), bytes.constData());
    }
    return written == rtdb::kOk;
}

double CalcRunner::imageValue(calc::PointType pointType, qint64 pointId) const
{
    if (pointType == calc::PointType::Digital) {
        rtdb::DigitalValue digital;
        return m_realtime->readYx(pointId, &digital) ? digital.REALVALUE : 0.0;
    }
    if (pointType == calc::PointType::Accumulator) {
        rtdb::PowerValue power;
        return m_realtime->readPower(pointId, &power) ? power.REALVALUE : 0.0;
    }
    rtdb::AnalogValue analog;
    return m_realtime->readYc(pointId, &analog) ? analog.REALVALUE : 0.0;
}

// 按记下的依赖重排：深度优先，被依赖的先出；起点和每个点的依赖都按 CALCID 升序，结果是确定的。
// 用显式栈，依赖链再长也不会把调用栈用尽。
void CalcRunner::rebuildOrder()
{
    QList<qint64> ids = m_registered.values();
    std::sort(ids.begin(), ids.end());
    QHash<qint64, QVector<qint64>> sorted;
    for (QHash<qint64, QSet<qint64>>::const_iterator it = m_dependencies.constBegin();
         it != m_dependencies.constEnd(); ++it) {
        QVector<qint64> list;
        for (QSet<qint64>::const_iterator dep = it.value().constBegin();
             dep != it.value().constEnd(); ++dep) {
            if (m_registered.contains(*dep)) {
                list.append(*dep);
            }
        }
        std::sort(list.begin(), list.end());
        sorted.insert(it.key(), list);
    }
    // 0 没到过，1 正在展开（再遇到就是环，跳过），2 已排好。
    QHash<qint64, int> state;
    QList<qint64> order;
    QVector<QPair<qint64, int>> stack;
    for (int i = 0; i < ids.size(); ++i) {
        if (state.value(ids.at(i)) != 0) {
            continue;
        }
        state.insert(ids.at(i), 1);
        stack.append(qMakePair(ids.at(i), 0));
        while (!stack.isEmpty()) {
            QPair<qint64, int> &top = stack.last();
            const QVector<qint64> dependencies = sorted.value(top.first);
            if (top.second < dependencies.size()) {
                const qint64 next = dependencies.at(top.second);
                top.second += 1;
                if (state.value(next) == 0) {
                    state.insert(next, 1);
                    stack.append(qMakePair(next, 0));
                }
                continue;
            }
            state.insert(top.first, 2);
            order.append(top.first);
            stack.removeLast();
        }
    }
    m_order = order;
}

}  // namespace scada
}  // namespace arp
