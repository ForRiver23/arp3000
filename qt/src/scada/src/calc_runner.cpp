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

// 遥信的合法取值：单点 0/1 与双点 0/1/2/3（0 到 3 的整数，与前置写 writeYx 一致）。
bool validDigital(double value)
{
    return value >= 0.0 && value <= 3.0 && std::floor(value) == value;
}

// CALC-01：首周期直读、次周期批量预取与本轮回写缓存统一采用同一可用性判据。
bool usablePointValue(calc::PointType type, double value, qint64 status)
{
    if (quality::blocksValue(status) || !std::isfinite(value)) {
        return false;
    }
    if (type == calc::PointType::Digital) {
        return validDigital(value);
    }
    return true;
}

// CALC-02：虽不阻断计算求值、但须向派生计算点传播的扩展品质位（检修测试、人工置数、量程溢满）。
constexpr qint64 kPropagatedQualityMask =
    quality::Test | quality::Substituted | quality::Overflow;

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
    , m_currentPropagatedQuality(0)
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

void CalcRunner::prefetchInputs()
{
    m_cycleAnalog.clear();
    m_cycleDigital.clear();
    m_cyclePower.clear();
    if (!m_analogInputIds.empty()) {
        std::vector<rtdb::AnalogValue> values;
        std::vector<bool> found;
        m_realtime->readYcBatch(m_analogInputIds, &values, &found);
        m_cycleAnalog.reserve(static_cast<int>(m_analogInputIds.size()));
        for (std::size_t i = 0; i < m_analogInputIds.size() && i < found.size(); ++i) {
            CachedPoint cached;
            cached.present = found[i];
            if (found[i]) {
                cached.value.value = values[i].REALVALUE;
                cached.value.quality = values[i].STATUS;
                cached.value.usable =
                    usablePointValue(calc::PointType::Analog, values[i].REALVALUE, values[i].STATUS);
            }
            m_cycleAnalog.insert(m_analogInputIds[i], cached);
        }
    }
    if (!m_digitalInputIds.empty()) {
        std::vector<rtdb::DigitalValue> values;
        std::vector<bool> found;
        m_realtime->readYxBatch(m_digitalInputIds, &values, &found);
        m_cycleDigital.reserve(static_cast<int>(m_digitalInputIds.size()));
        for (std::size_t i = 0; i < m_digitalInputIds.size() && i < found.size(); ++i) {
            CachedPoint cached;
            cached.present = found[i];
            if (found[i]) {
                cached.value.value = values[i].REALVALUE;
                cached.value.quality = values[i].STATUS;
                cached.value.usable =
                    usablePointValue(calc::PointType::Digital, values[i].REALVALUE, values[i].STATUS);
            }
            m_cycleDigital.insert(m_digitalInputIds[i], cached);
        }
    }
    if (!m_powerInputIds.empty()) {
        std::vector<rtdb::PowerValue> values;
        std::vector<bool> found;
        m_realtime->readPowerBatch(m_powerInputIds, &values, &found);
        m_cyclePower.reserve(static_cast<int>(m_powerInputIds.size()));
        for (std::size_t i = 0; i < m_powerInputIds.size() && i < found.size(); ++i) {
            CachedPoint cached;
            cached.present = found[i];
            if (found[i]) {
                cached.value.value = values[i].REALVALUE;
                cached.value.quality = values[i].STATUS;
                cached.value.usable = usablePointValue(
                    calc::PointType::Accumulator, values[i].REALVALUE, values[i].STATUS);
            }
            m_cyclePower.insert(m_powerInputIds[i], cached);
        }
    }
}

void CalcRunner::cacheWrittenPoint(calc::PointType pointType, qint64 pointId, double value,
                                   qint64 status)
{
    CachedPoint cached;
    cached.present = true;
    cached.value.value = value;
    cached.value.quality = status;
    cached.value.usable = usablePointValue(pointType, value, status);
    if (pointType == calc::PointType::Analog) {
        if (m_analogInputSet.contains(pointId)) {
            m_cycleAnalog.insert(pointId, cached);
        }
    } else if (pointType == calc::PointType::Digital) {
        if (m_digitalInputSet.contains(pointId)) {
            m_cycleDigital.insert(pointId, cached);
        }
    } else if (pointType == calc::PointType::Accumulator) {
        if (m_powerInputSet.contains(pointId)) {
            m_cyclePower.insert(pointId, cached);
        }
    }
}

bool CalcRunner::readDirect(calc::PointType type, qint64 id, calc::PointValue *out) const
{
    switch (type) {
    case calc::PointType::Analog: {
        rtdb::AnalogValue value;
        if (!m_realtime->readYc(id, &value)) {
            return false;
        }
        out->value = value.REALVALUE;
        out->quality = value.STATUS;
        out->usable = usablePointValue(calc::PointType::Analog, value.REALVALUE, value.STATUS);
        return true;
    }
    case calc::PointType::Digital: {
        rtdb::DigitalValue value;
        if (!m_realtime->readYx(id, &value)) {
            return false;
        }
        out->value = value.REALVALUE;
        out->quality = value.STATUS;
        out->usable = usablePointValue(calc::PointType::Digital, value.REALVALUE, value.STATUS);
        return true;
    }
    case calc::PointType::Accumulator: {
        rtdb::PowerValue value;
        if (!m_realtime->readPower(id, &value)) {
            return false;
        }
        out->value = value.REALVALUE;
        out->quality = value.STATUS;
        out->usable = usablePointValue(calc::PointType::Accumulator, value.REALVALUE, value.STATUS);
        return true;
    }
    case calc::PointType::Calculation:
        break;
    }
    return false;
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
    prefetchInputs();
    m_cycle += 1;
    m_evaluating = true;
    for (int i = 0; i < m_order.size(); ++i) {
        const qint64 calcId = m_order.at(i);
        m_current = calcId;
        m_currentPropagatedQuality = 0;
        Result &slot = m_results[calcId];
        slot.value = m_program.evaluateCalculation(calcId);
        slot.quality = (slot.value.isNumber() && std::isfinite(slot.value.number))
            ? (m_currentPropagatedQuality & kPropagatedQualityMask)
            : quality::Invalid;
        slot.cycle = m_cycle;
        if (write) {
            writeTargets(calcId, slot.value, slot.quality, nowMs);
        }
    }
    m_evaluating = false;
}

void CalcRunner::prime()
{
    // 上一轮结果取目标点断面上的值：目标点就是这个计算量上次写出的结果（主机同步过来的也是）。
    // 先把所有目标点成批读出来，避免万点级启动时逐点加锁。
    std::vector<std::int64_t> analogIds;
    std::vector<std::int64_t> digitalIds;
    std::vector<std::int64_t> powerIds;
    for (auto it = m_targets.constBegin(); it != m_targets.constEnd(); ++it) {
        if (it.value().isEmpty()) {
            continue;
        }
        const calc::PointType type = it.value().first().first;
        const qint64 id = it.value().first().second;
        if (type == calc::PointType::Analog) {
            analogIds.push_back(id);
        } else if (type == calc::PointType::Digital) {
            digitalIds.push_back(id);
        } else if (type == calc::PointType::Accumulator) {
            powerIds.push_back(id);
        }
    }
    QHash<qint64, calc::PointValue> seededAnalogs;
    if (!analogIds.empty()) {
        std::vector<rtdb::AnalogValue> values;
        std::vector<bool> found;
        m_realtime->readYcBatch(analogIds, &values, &found);
        for (std::size_t i = 0; i < analogIds.size() && i < found.size(); ++i) {
            if (found[i]
                && usablePointValue(calc::PointType::Analog, values[i].REALVALUE, values[i].STATUS)) {
                calc::PointValue pv;
                pv.value = values[i].REALVALUE;
                pv.quality = values[i].STATUS;
                pv.usable = true;
                seededAnalogs.insert(analogIds[i], pv);
            }
        }
    }
    QHash<qint64, calc::PointValue> seededDigitals;
    if (!digitalIds.empty()) {
        std::vector<rtdb::DigitalValue> values;
        std::vector<bool> found;
        m_realtime->readYxBatch(digitalIds, &values, &found);
        for (std::size_t i = 0; i < digitalIds.size() && i < found.size(); ++i) {
            if (found[i]
                && usablePointValue(calc::PointType::Digital, values[i].REALVALUE, values[i].STATUS)) {
                calc::PointValue pv;
                pv.value = values[i].REALVALUE;
                pv.quality = values[i].STATUS;
                pv.usable = true;
                seededDigitals.insert(digitalIds[i], pv);
            }
        }
    }
    QHash<qint64, calc::PointValue> seededPowers;
    if (!powerIds.empty()) {
        std::vector<rtdb::PowerValue> values;
        std::vector<bool> found;
        m_realtime->readPowerBatch(powerIds, &values, &found);
        for (std::size_t i = 0; i < powerIds.size() && i < found.size(); ++i) {
            if (found[i]
                && usablePointValue(calc::PointType::Accumulator, values[i].REALVALUE,
                                    values[i].STATUS)) {
                calc::PointValue pv;
                pv.value = values[i].REALVALUE;
                pv.quality = values[i].STATUS;
                pv.usable = true;
                seededPowers.insert(powerIds[i], pv);
            }
        }
    }
    for (auto it = m_targets.constBegin(); it != m_targets.constEnd(); ++it) {
        if (it.value().isEmpty()) {
            continue;
        }
        const calc::PointType type = it.value().first().first;
        const qint64 id = it.value().first().second;
        const QHash<qint64, calc::PointValue> *table = nullptr;
        if (type == calc::PointType::Analog) {
            table = &seededAnalogs;
        } else if (type == calc::PointType::Digital) {
            table = &seededDigitals;
        } else if (type == calc::PointType::Accumulator) {
            table = &seededPowers;
        }
        if (table != nullptr) {
            auto foundIt = table->constFind(id);
            if (foundIt != table->constEnd()) {
                Result seeded;
                seeded.value = calc::Value::makeNumber(foundIt.value().value);
                seeded.quality = foundIt.value().quality & kPropagatedQualityMask;
                seeded.cycle = m_cycle;
                m_results.insert(it.key(), seeded);
            }
        }
    }
    // 空算一轮只为记下依赖、排好顺序和发现输入点集；算出的结果不留，轮数也退回去，免得自引用的计算量多走一步。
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
    if (type != calc::PointType::Calculation) {
        if (m_evaluating) {
            QHash<qint64, CachedPoint> *cache = nullptr;
            QSet<qint64> *knownSet = nullptr;
            std::vector<std::int64_t> *knownIds = nullptr;
            if (type == calc::PointType::Analog) {
                cache = &m_cycleAnalog;
                knownSet = &m_analogInputSet;
                knownIds = &m_analogInputIds;
            } else if (type == calc::PointType::Digital) {
                cache = &m_cycleDigital;
                knownSet = &m_digitalInputSet;
                knownIds = &m_digitalInputIds;
            } else if (type == calc::PointType::Accumulator) {
                cache = &m_cyclePower;
                knownSet = &m_powerInputSet;
                knownIds = &m_powerInputIds;
            }
            if (cache != nullptr) {
                QHash<qint64, CachedPoint>::const_iterator hit = cache->constFind(id);
                if (hit != cache->constEnd()) {
                    if (!hit.value().present) {
                        return false;
                    }
                    *out = hit.value().value;
                    if (out->usable) {
                        m_currentPropagatedQuality |= (out->quality & kPropagatedQualityMask);
                    }
                    return true;
                }
                CachedPoint fresh;
                fresh.present = readDirect(type, id, &fresh.value);
                cache->insert(id, fresh);
                if (!knownSet->contains(id)) {
                    knownSet->insert(id);
                    knownIds->push_back(id);
                }
                if (!fresh.present) {
                    return false;
                }
                *out = fresh.value;
                if (out->usable) {
                    m_currentPropagatedQuality |= (out->quality & kPropagatedQualityMask);
                }
                return true;
            }
        }
        return readDirect(type, id, out);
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
    if (value.isNumber() && std::isfinite(value.number)) {
        out->value = value.number;
        out->quality = it.value().quality & kPropagatedQualityMask;
        out->usable = true;
        if (m_evaluating) {
            m_currentPropagatedQuality |= out->quality;
        }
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

void CalcRunner::writeTargets(qint64 calcId, const calc::Value &value, qint64 propagatedQuality,
                              qint64 nowMs)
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
        const qint64 status = good ? (propagatedQuality & kPropagatedQualityMask) : quality::Invalid;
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
            cacheWrittenPoint(pointType, pointId, number, status);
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
