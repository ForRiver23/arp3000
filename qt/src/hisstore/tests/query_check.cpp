/*
 * arp_hisstore_query_check：历史查询的准确性自检，与存储后端无关。
 *
 * 用法：arp_hisstore_query_check <arp_db_sqlite 驱动路径> <01_schema.sql>
 *       arp_hisstore_query_check --help | --version
 *
 * 用确定的伪随机序列生成标准答案：分钟级 3 天和另一个分钟级 2 天（含缺数时段），秒级 50 小时（含跨小时、
 * 长空档、重复值、品质无效段），遥脉表底 3 天（含回零、换表和缺数）。标准答案写入后端，再用
 * HistoryQuery 查询 valueAt、rawRange、aggregate、invalidIntervals、表底增量 energyDelta、
 * 多登记一次读的 rawRanges，与独立实现的参考答案逐点、逐聚合比对，必须完全一致。
 * 值是二的幂分数（k/1024），时长是整数毫秒，所以加权和与平均都是精确的，比较用按位相等。
 * 同一套测试跑两个后端：关系库（经 arp_db）和内存。以后的时序数据库后端也要通过它。
 */

#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/energy_delta.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/memory_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/scada/quality.h"

#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTime>
#include <QtGlobal>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace arp {
namespace hisstore {

namespace {

const char kProgramName[] = "arp_hisstore_query_check";
const char kVersionText[] = "arp_hisstore_query_check 1.0";

const qint64 kMsPerHour = 3600000;
const qint64 kMsPerDay = 86400000;

int fail(const QString &message) {
    std::fprintf(stderr, "%s: %s\n", kProgramName, message.toUtf8().constData());
    return 1;
}

void printUsage() {
    std::printf("用法: arp_hisstore_query_check <arp_db_sqlite 驱动路径> <01_schema.sql>\n"
                "      arp_hisstore_query_check --help | --version\n"
                "用标准答案核对历史查询（关系库后端和内存后端）。\n");
}

/* 确定的伪随机序列（xorshift64），同样的种子在任何机器上生成同样的数据。 */
class Rng {
public:
    explicit Rng(quint64 seed) : m_state(seed ? seed : 0x9e3779b97f4a7c15ULL) {}

    quint64 next() {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 7;
        m_state ^= m_state << 17;
        return m_state;
    }

    qint64 below(qint64 bound) {
        return static_cast<qint64>(next() % static_cast<quint64>(bound));
    }

private:
    quint64 m_state;
};

/* 一个登记的标准答案：点按时间升序，与写入后端的段一致。 */
struct Truth {
    qint64 linkId;
    int storeMode;
    qint64 periodMs;
    QList<HistoryPoint> points;
    QList<Segment> segments;
};

/* 二的幂分数的值：精确表示，加权和也精确。 */
double dyadicValue(Rng &rng) {
    return static_cast<double>(rng.below(2000001) - 1000000) / 1024.0;
}

bool bitsEqual(double a, double b) {
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

bool sameState(const HistoryPoint &a, const HistoryPoint &b) {
    const bool sameValue = (qIsNaN(a.value) && qIsNaN(b.value)) || bitsEqual(a.value, b.value);
    return a.quality == b.quality && sameValue;
}

/* 参考答案：独立实现，不复用 HistoryQuery 或 aggregatePoints。 */
bool refValueAt(const QList<HistoryPoint> &points, qint64 t, HistoryPoint *out) {
    bool found = false;
    for (int i = 0; i < points.size(); ++i) {
        if (points.at(i).timeMs <= t) {
            *out = points.at(i);
            found = true;
        }
    }
    return found;
}

bool refGood(bool found, const HistoryPoint &p) {
    return found && !scada::quality::blocksValue(p.quality) && !qIsNaN(p.value);
}

QList<HistoryPoint> refRawRange(const QList<HistoryPoint> &points, qint64 t1, qint64 t2) {
    QList<HistoryPoint> out;
    HistoryPoint state;
    bool haveState = refValueAt(points, t1, &state);
    if (haveState) {
        out.append(HistoryPoint(t1, state.value, state.quality));
    }
    for (int i = 0; i < points.size(); ++i) {
        const HistoryPoint &p = points.at(i);
        if (p.timeMs <= t1 || p.timeMs >= t2) {
            continue;
        }
        if (!haveState || !sameState(state, p)) {
            out.append(p);
        }
        state = p;
        haveState = true;
    }
    return out;
}

struct RefAggregate {
    bool hasValue;
    double maxValue;
    double minValue;
    qint64 maxTime;
    qint64 minTime;
    double avgValue;
    bool hasFirst;
    double firstValue;
    bool hasLast;
    double lastValue;
    qint64 validMs;
    qint64 invalidMs;
    QList<TimeInterval> invalid;
};

RefAggregate refAggregate(const QList<HistoryPoint> &points, qint64 t1, qint64 t2) {
    RefAggregate out;
    out.hasValue = false;
    out.maxValue = out.minValue = out.avgValue = out.firstValue = out.lastValue = 0.0;
    out.maxTime = out.minTime = 0;
    out.hasFirst = out.hasLast = false;
    out.validMs = out.invalidMs = 0;
    QList<qint64> cuts;
    cuts.append(t1);
    for (int i = 0; i < points.size(); ++i) {
        if (points.at(i).timeMs > t1 && points.at(i).timeMs < t2) {
            cuts.append(points.at(i).timeMs);
        }
    }
    cuts.append(t2);
    double weighted = 0.0;
    for (int k = 0; k + 1 < cuts.size(); ++k) {
        const qint64 a = cuts.at(k);
        const qint64 b = cuts.at(k + 1);
        if (b <= a) {
            continue;
        }
        HistoryPoint state;
        const bool found = refValueAt(points, a, &state);
        const bool good = refGood(found, state);
        if (a == t1) {
            out.hasFirst = good;
            out.firstValue = state.value;
        }
        out.hasLast = good;
        out.lastValue = state.value;
        const qint64 length = b - a;
        if (!good) {
            out.invalidMs += length;
            if (!out.invalid.isEmpty() && out.invalid.last().endMs == a) {
                out.invalid[out.invalid.size() - 1].endMs = b;
            } else {
                out.invalid.append(TimeInterval(a, b));
            }
            continue;
        }
        out.validMs += length;
        weighted += state.value * static_cast<double>(length);
        if (!out.hasValue || state.value > out.maxValue) {
            out.maxValue = state.value;
            out.maxTime = a;
        }
        if (!out.hasValue || state.value < out.minValue) {
            out.minValue = state.value;
            out.minTime = a;
        }
        out.hasValue = true;
    }
    if (out.validMs > 0) {
        out.avgValue = weighted / static_cast<double>(out.validMs);
    }
    return out;
}

/* 标准答案的生成。分钟级：每个时段一个点，缺数为 NaN 且品质无效。 */
Truth makeMinuteTruth(Rng &rng, qint64 linkId, const QDate &firstDay, int days) {
    Truth truth;
    truth.linkId = linkId;
    truth.storeMode = kStoreMinute;
    truth.periodMs = 5 * 60000;
    for (int d = 0; d < days; ++d) {
        const qint64 dayStart = QDateTime(firstDay.addDays(d), QTime(0, 0, 0)).toMSecsSinceEpoch();
        Segment segment;
        segment.linkId = linkId;
        segment.storeMode = kStoreMinute;
        segment.startMs = dayStart;
        segment.periodMs = truth.periodMs;
        for (int slot = 0; slot < kMsPerDay / truth.periodMs; ++slot) {
            const qint64 at = dayStart + slot * truth.periodMs;
            if (rng.below(9) == 0) {
                segment.points.append(HistoryPoint(at, CurveCodec::missingValue(),
                                                   scada::quality::Invalid));
            } else {
                segment.points.append(HistoryPoint(at, dyadicValue(rng), 0));
            }
        }
        truth.segments.append(segment);
        truth.points += segment.points;
    }
    return truth;
}

/*
 * 秒级标准答案：变化点按随机间隔生成，包含长空档、重复值（不同品质）、品质无效段。
 * 段按整点切分；每个整点段开头带承接点（整点时刻，值为整点前的最后一个值），
 * 和实际采集器写出的形式一致。没有变化的整点也有段。
 */
Truth makeSecondTruth(Rng &rng, qint64 linkId, qint64 startMs, int hours) {
    Truth truth;
    truth.linkId = linkId;
    truth.storeMode = kStoreSecond;
    truth.periodMs = 0;
    const qint64 endMs = startMs + static_cast<qint64>(hours) * kMsPerHour;
    qint64 at = startMs + 1234;
    double lastValue = dyadicValue(rng);
    while (at < endMs) {
        if (rng.below(10) != 0) {
            lastValue = dyadicValue(rng);
        }
        const qint64 quality = rng.below(6) == 0 ? scada::quality::Invalid : 0;
        if (at == segmentStartOf(kStoreSecond, at)) {
            at += 1000;
        }
        truth.points.append(HistoryPoint(at, lastValue, quality));
        const qint64 roll = rng.below(100);
        if (roll < 3) {
            at += kMsPerHour * (1 + rng.below(3)) + rng.below(1000);
        } else {
            at += 1000 + rng.below(900000);
        }
    }
    for (qint64 hourStart = startMs; hourStart < endMs; hourStart += kMsPerHour) {
        Segment segment;
        segment.linkId = linkId;
        segment.storeMode = kStoreSecond;
        segment.startMs = hourStart;
        segment.periodMs = 0;
        HistoryPoint carry;
        bool hasCarry = false;
        QList<HistoryPoint> inHour;
        for (int i = 0; i < truth.points.size(); ++i) {
            const HistoryPoint &p = truth.points.at(i);
            if (p.timeMs < hourStart) {
                carry = p;
                hasCarry = true;
            } else if (p.timeMs < hourStart + kMsPerHour) {
                inHour.append(p);
            }
        }
        if (hasCarry && (inHour.isEmpty() || inHour.first().timeMs != hourStart)) {
            segment.points.append(HistoryPoint(hourStart, carry.value, carry.quality));
        }
        segment.points += inHour;
        truth.segments.append(segment);
    }
    return truth;
}

/*
 * 遥脉表底的标准答案（分钟级，5 分钟一个时段）：读数每个时段加一个二的幂分数，偶尔回零或换表
 * （跳到一个小读数），有缺数时段。
 */
Truth makeMeterTruth(Rng &rng, qint64 linkId, const QDate &firstDay, int days) {
    Truth truth;
    truth.linkId = linkId;
    truth.storeMode = kStoreMinute;
    truth.periodMs = 5 * 60000;
    double reading = 5000.0;
    for (int d = 0; d < days; ++d) {
        const qint64 dayStart = QDateTime(firstDay.addDays(d), QTime(0, 0, 0)).toMSecsSinceEpoch();
        Segment segment;
        segment.linkId = linkId;
        segment.storeMode = kStoreMinute;
        segment.startMs = dayStart;
        segment.periodMs = truth.periodMs;
        segment.energy = true;
        for (int slot = 0; slot < kMsPerDay / truth.periodMs; ++slot) {
            const qint64 at = dayStart + slot * truth.periodMs;
            reading += static_cast<double>(rng.below(64)) / 1024.0;
            if (rng.below(150) == 0) {
                reading = static_cast<double>(rng.below(100)) / 8.0;
            }
            if (rng.below(12) == 0) {
                segment.points.append(HistoryPoint(at, CurveCodec::missingValue(),
                                                   scada::quality::Invalid));
            } else {
                segment.points.append(HistoryPoint(at, reading, 0));
            }
        }
        truth.segments.append(segment);
        truth.points += segment.points;
    }
    return truth;
}

/* 一个查询窗口：起点、终点，窗口长度从短到长都有。 */
void pickWindow(Rng &rng, qint64 spanStart, qint64 spanEnd, qint64 *t1, qint64 *t2) {
    const qint64 span = spanEnd - spanStart;
    *t1 = spanStart + rng.below(span);
    qint64 length = 1 + rng.below(3 * kMsPerHour);
    switch (rng.below(5)) {
    case 0:
        length = 1 + rng.below(2000);
        break;
    case 1:
        length = 1 + rng.below(30 * kMsPerHour);
        break;
    default:
        break;
    }
    if (rng.below(6) == 0) {
        *t1 = segmentStartOf(kStoreSecond, *t1);
    }
    *t2 = *t1 + length;
    if (rng.below(8) == 0) {
        *t2 = segmentStartOf(kStoreSecond, *t2);
        if (*t2 <= *t1) {
            *t2 = *t1 + 1;
        }
    }
}

bool checkValueAt(HistoryQuery &query, const Truth &truth, qint64 t, QString *error) {
    HistoryPoint got;
    bool found = false;
    QString queryError;
    if (!query.valueAt(truth.linkId, truth.storeMode, t, &got, &found, &queryError)) {
        *error = QStringLiteral("valueAt 出错 link=%1 t=%2: %3").arg(truth.linkId).arg(t).arg(queryError);
        return false;
    }
    HistoryPoint want;
    const bool wantFound = refValueAt(truth.points, t, &want);
    if (found != wantFound || (found && !sameState(got, want))) {
        *error = QStringLiteral("valueAt 不一致 link=%1 t=%2").arg(truth.linkId).arg(t);
        return false;
    }
    return true;
}

bool checkRawRange(HistoryQuery &query, const Truth &truth, qint64 t1, qint64 t2, QString *error) {
    QList<HistoryPoint> got;
    QString queryError;
    if (!query.rawRange(truth.linkId, truth.storeMode, t1, t2, &got, &queryError)) {
        *error = QStringLiteral("rawRange 出错: %1").arg(queryError);
        return false;
    }
    const QList<HistoryPoint> want = refRawRange(truth.points, t1, t2);
    if (got.size() != want.size()) {
        *error = QStringLiteral("rawRange 点数不一致 link=%1 [%2,%3) 得到 %4 期望 %5")
                     .arg(truth.linkId).arg(t1).arg(t2).arg(got.size()).arg(want.size());
        return false;
    }
    for (int i = 0; i < got.size(); ++i) {
        if (got.at(i).timeMs != want.at(i).timeMs || !sameState(got.at(i), want.at(i))) {
            *error = QStringLiteral("rawRange 第 %1 点不一致 link=%2").arg(i).arg(truth.linkId);
            return false;
        }
    }
    return true;
}

/*
 * 参考答案：表底增量（独立实现，逐步相加）。起点读数只在 t1 所在段和前一段里找，与查询的回溯范围相同，
 * 所以在存下来的段（含秒级段开头的承接点）上算。
 */
EnergyDelta refEnergy(const Truth &truth, qint64 t1, qint64 t2) {
    const qint64 lookFrom = segmentStartOf(truth.storeMode, t1) - segmentLengthMs(truth.storeMode);
    QList<HistoryPoint> stored;
    for (int s = 0; s < truth.segments.size(); ++s) {
        if (truth.segments.at(s).startMs >= lookFrom) {
            stored += truth.segments.at(s).points;
        }
    }
    EnergyDelta out;
    int baseIndex = -1;
    for (int i = 0; i < stored.size(); ++i) {
        if (stored.at(i).timeMs <= t1 && refGood(true, stored.at(i))) {
            baseIndex = i;
        }
    }
    if (baseIndex < 0) {
        for (int i = 0; i < stored.size() && baseIndex < 0; ++i) {
            if (stored.at(i).timeMs > t1 && stored.at(i).timeMs <= t2 && refGood(true, stored.at(i))) {
                baseIndex = i;
            }
        }
    }
    if (baseIndex < 0) {
        return out;
    }
    out.hasBase = true;
    out.firstMs = out.lastMs = stored.at(baseIndex).timeMs;
    out.firstValue = out.lastValue = stored.at(baseIndex).value;
    for (int i = baseIndex + 1; i < stored.size() && stored.at(i).timeMs <= t2; ++i) {
        const HistoryPoint &p = stored.at(i);
        if (!refGood(true, p)) {
            continue;
        }
        if (p.value < out.lastValue) {
            out.resets.append(EnergyReset(out.lastMs, out.lastValue, p.timeMs, p.value));
        } else {
            out.delta += p.value - out.lastValue;
        }
        out.lastMs = p.timeMs;
        out.lastValue = p.value;
    }
    return out;
}

bool sameEnergy(const EnergyDelta &a, const EnergyDelta &b) {
    if (a.hasBase != b.hasBase || a.resets.size() != b.resets.size()) {
        return false;
    }
    if (!a.hasBase) {
        return true;
    }
    if (a.firstMs != b.firstMs || a.lastMs != b.lastMs || !bitsEqual(a.firstValue, b.firstValue)
        || !bitsEqual(a.lastValue, b.lastValue) || !bitsEqual(a.delta, b.delta)) {
        return false;
    }
    for (int i = 0; i < a.resets.size(); ++i) {
        const EnergyReset &x = a.resets.at(i);
        const EnergyReset &y = b.resets.at(i);
        if (x.beforeMs != y.beforeMs || x.afterMs != y.afterMs
            || !bitsEqual(x.beforeValue, y.beforeValue) || !bitsEqual(x.afterValue, y.afterValue)) {
            return false;
        }
    }
    return true;
}

/* 表底增量：经后端逐段累计的 energyDelta 与参考答案按位相同（二的幂分数，相加是精确的）。 */
bool checkEnergy(HistoryQuery &query, const Truth &truth, qint64 t1, qint64 t2, QString *error) {
    EnergyDelta got;
    QString queryError;
    if (!query.energyDelta(truth.linkId, truth.storeMode, t1, t2, &got, &queryError)) {
        *error = QStringLiteral("energyDelta 出错: %1").arg(queryError);
        return false;
    }
    if (!sameEnergy(got, refEnergy(truth, t1, t2))) {
        *error = QStringLiteral("energyDelta 与参考不一致 link=%1 (%2,%3]")
                     .arg(truth.linkId).arg(t1).arg(t2);
        return false;
    }
    return true;
}

/*
 * 多登记一次读：分钟级、秒级混在一起，同一登记出现两次、没有数据的登记也在，
 * 每一份都要与参考答案（独立实现的 rawRange）相同。
 */
bool checkRawRanges(HistoryQuery &query, const QList<Truth> &truths, qint64 t1, qint64 t2,
                    QString *error) {
    QList<SeriesKey> keys;
    QList<int> truthOf;
    for (int t = truths.size() - 1; t >= 0; --t) {
        keys << SeriesKey(truths.at(t).linkId, truths.at(t).storeMode);
        truthOf << t;
    }
    keys << SeriesKey(truths.at(0).linkId, truths.at(0).storeMode) << SeriesKey(4242, kStoreMinute);
    truthOf << 0 << -1;
    QList<QList<HistoryPoint> > got;
    QString queryError;
    if (!query.rawRanges(keys, t1, t2, &got, &queryError)) {
        *error = QStringLiteral("rawRanges 出错: %1").arg(queryError);
        return false;
    }
    if (got.size() != keys.size()) {
        *error = QStringLiteral("rawRanges 份数不对");
        return false;
    }
    for (int k = 0; k < keys.size(); ++k) {
        const QList<HistoryPoint> want = truthOf.at(k) < 0
                                             ? QList<HistoryPoint>()
                                             : refRawRange(truths.at(truthOf.at(k)).points, t1, t2);
        bool same = got.at(k).size() == want.size();
        for (int i = 0; same && i < want.size(); ++i) {
            same = got.at(k).at(i).timeMs == want.at(i).timeMs && sameState(got.at(k).at(i), want.at(i));
        }
        if (!same) {
            *error = QStringLiteral("rawRanges 第 %1 份与参考不一致 [%2,%3)").arg(k).arg(t1).arg(t2);
            return false;
        }
    }
    return true;
}

bool checkAggregate(HistoryQuery &query, const Truth &truth, qint64 t1, qint64 t2, QString *error) {
    HistoryAggregate got;
    QList<TimeInterval> gotInvalid;
    QString queryError;
    if (!query.aggregate(truth.linkId, truth.storeMode, t1, t2, &got, &gotInvalid, &queryError)) {
        *error = QStringLiteral("aggregate 出错: %1").arg(queryError);
        return false;
    }
    const RefAggregate want = refAggregate(truth.points, t1, t2);
    const QString where = QStringLiteral("link=%1 [%2,%3)").arg(truth.linkId).arg(t1).arg(t2);
    if (got.hasValue != want.hasValue || got.validMs != want.validMs
        || got.invalidMs != want.invalidMs || got.hasFirst != want.hasFirst
        || got.hasLast != want.hasLast) {
        *error = QStringLiteral("aggregate 计数不一致 %1").arg(where);
        return false;
    }
    if (got.hasValue && (!bitsEqual(got.maxValue, want.maxValue)
                         || !bitsEqual(got.minValue, want.minValue)
                         || got.maxTimeMs != want.maxTime || got.minTimeMs != want.minTime
                         || !bitsEqual(got.avgValue, want.avgValue))) {
        *error = QStringLiteral("aggregate 最大最小或平均不一致 %1").arg(where);
        return false;
    }
    if ((got.hasFirst && !bitsEqual(got.firstValue, want.firstValue))
        || (got.hasLast && !bitsEqual(got.lastValue, want.lastValue))) {
        *error = QStringLiteral("aggregate 首末值不一致 %1").arg(where);
        return false;
    }
    if (gotInvalid.size() != want.invalid.size()) {
        *error = QStringLiteral("invalidIntervals 个数不一致 %1").arg(where);
        return false;
    }
    for (int i = 0; i < gotInvalid.size(); ++i) {
        if (gotInvalid.at(i).startMs != want.invalid.at(i).startMs
            || gotInvalid.at(i).endMs != want.invalid.at(i).endMs) {
            *error = QStringLiteral("invalidIntervals 第 %1 段不一致 %2").arg(i).arg(where);
            return false;
        }
    }
    return true;
}

/* 同一套测试：写入标准答案，逐点、逐聚合比对，再验证清理只删过期的秒级段。 */
/*
 * 成批写。atomic 为真的后端（驱动支持事务的关系库，一批一个事务，会校验时段长度）：一批里有一段
 * 不合法时整批返回假，一段也不留。然后两种后端都重写只含好段的一批，好段只有一份。
 */
bool checkBatchWrite(HistoryBackend *backend, const Truth &truth, bool atomic, const QString &label,
                     QString *error) {
    const qint64 linkId = 99;
    Segment good = truth.segments.first();
    good.linkId = linkId;
    Segment bad = good;
    bad.startMs += kMsPerDay;
    bad.periodMs = 7;
    QList<Segment> batch;
    batch << good << bad;
    QList<Segment> held;
    if (atomic) {
        QString ignored;
        if (backend->writeSegments(batch, &ignored)) {
            *error = QStringLiteral("%1: 含坏段的一批应当写失败").arg(label);
            return false;
        }
        if (!backend->readSegments(linkId, kStoreMinute, good.startMs, good.startMs + kMsPerDay,
                                   &held, error)) {
            return false;
        }
        if (!held.isEmpty()) {
            *error = QStringLiteral("%1: 写失败的一批留下了 %2 段").arg(label).arg(held.size());
            return false;
        }
    }
    batch.removeLast();
    if (!backend->writeSegments(batch, error)
        || !backend->readSegments(linkId, kStoreMinute, good.startMs, good.startMs + kMsPerDay,
                                  &held, error)
        || held.size() != 1) {
        *error = QStringLiteral("%1: 重写一批后段数不对").arg(label);
        return false;
    }
    return true;
}

bool runSuite(HistoryBackend *backend, const QList<Truth> &truths, const QString &label,
              bool atomicBatch, QString *error) {
    if (!checkBatchWrite(backend, truths.at(0), atomicBatch, label, error)) {
        return false;
    }
    /* 分钟级逐段写，秒级成批写，两条路径都走到。 */
    for (int s = 0; s < truths.at(0).segments.size(); ++s) {
        if (!backend->writeSegment(truths.at(0).segments.at(s), error)) {
            *error = QStringLiteral("%1 写入失败: %2").arg(label, *error);
            return false;
        }
    }
    for (int t = 1; t < truths.size(); ++t) {
        if (!backend->writeSegments(truths.at(t).segments, error)) {
            *error = QStringLiteral("%1 成批写入失败: %2").arg(label, *error);
            return false;
        }
    }
    HistoryQuery query(backend);
    Rng rng(0x51c0ffee2026ULL);
    for (int t = 0; t < truths.size(); ++t) {
        const Truth &truth = truths.at(t);
        const qint64 spanStart = truth.points.first().timeMs - kMsPerHour;
        const qint64 spanEnd = truth.points.last().timeMs + kMsPerHour;
        for (int i = 0; i < 1500; ++i) {
            const qint64 at = spanStart + rng.below(spanEnd - spanStart);
            if (!checkValueAt(query, truth, at, error)) {
                *error = label + ": " + *error;
                return false;
            }
        }
        for (int i = 0; i < truth.points.size() && i < 200; ++i) {
            if (!checkValueAt(query, truth, truth.points.at(i).timeMs, error)
                || !checkValueAt(query, truth, truth.points.at(i).timeMs - 1, error)) {
                *error = label + ": " + *error;
                return false;
            }
        }
        for (int i = 0; i < 300; ++i) {
            qint64 t1 = 0;
            qint64 t2 = 0;
            pickWindow(rng, spanStart, spanEnd, &t1, &t2);
            if (!checkRawRange(query, truth, t1, t2, error)
                || !checkAggregate(query, truth, t1, t2, error)
                || !checkEnergy(query, truth, t1, t2, error)) {
                *error = label + ": " + *error;
                return false;
            }
        }
    }
    const qint64 overallStart = truths.at(0).points.first().timeMs - kMsPerHour;
    const qint64 overallEnd = truths.at(1).points.last().timeMs + kMsPerHour;
    for (int i = 0; i < 60; ++i) {
        qint64 t1 = 0;
        qint64 t2 = 0;
        pickWindow(rng, overallStart, overallEnd, &t1, &t2);
        if (!checkRawRanges(query, truths, t1, t2, error)) {
            *error = label + ": " + *error;
            return false;
        }
    }
    if (!checkRawRanges(query, truths, overallStart, overallEnd, error)) {
        *error = label + ": " + *error;
        return false;
    }
    /* 清理：只删秒级、且段结束不晚于截止时间的段；分钟级不受影响。 */
    const Truth &second = truths.at(1);
    const qint64 cutoff = second.segments.first().startMs + 30 * kMsPerHour;
    qint64 expected = 0;
    for (int s = 0; s < second.segments.size(); ++s) {
        if (second.segments.at(s).startMs + kMsPerHour <= cutoff) {
            ++expected;
        }
    }
    qint64 deleted = 0;
    if (!backend->purgeBefore(kStoreSecond, cutoff, &deleted, error)) {
        *error = label + ": 清理失败: " + *error;
        return false;
    }
    if (deleted != expected) {
        *error = QStringLiteral("%1: 清理删了 %2 段，期望 %3").arg(label).arg(deleted).arg(expected);
        return false;
    }
    QList<Segment> rest;
    if (!backend->readSegments(second.linkId, kStoreSecond, second.segments.first().startMs,
                               cutoff, &rest, error) || !rest.isEmpty()) {
        *error = QStringLiteral("%1: 过期的秒级段还在").arg(label);
        return false;
    }
    QList<Segment> minute;
    const Truth &first = truths.at(0);
    if (!backend->readSegments(first.linkId, kStoreMinute, first.segments.first().startMs,
                               first.segments.last().startMs + kMsPerDay, &minute, error)
        || minute.size() != first.segments.size()) {
        *error = QStringLiteral("%1: 清理误删了分钟级段").arg(label);
        return false;
    }
    return true;
}

bool openDatabase(arp::db::Database &db, const QString &driverPath, const QString &schemaPath,
                  const QString &dir, QString *error) {
    const QString iniPath = QDir(dir).filePath(QStringLiteral("query.ini"));
    const QString dbPath = QDir(dir).filePath(QStringLiteral("query.sqlite"));
    QFile file(iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driverPath, dbPath).toUtf8());
    file.close();
    int statements = 0;
    if (!db.loadFromIni(iniPath, error) || !db.open(error)
        || !db.execScript(schemaPath, &statements, error)) {
        return false;
    }
    QList<DbParam> minute;
    minute << DbParam::integerParam(10) << DbParam::integerParam(1) << DbParam::integerParam(5);
    QList<DbParam> second;
    second << DbParam::integerParam(11) << DbParam::integerParam(2) << DbParam::integerParam(7);
    const QString insert = QStringLiteral(
        "INSERT INTO \"HTDAYSTORE\" (\"ID\", \"SIGTYPE\", \"SIGID\", \"STOREMODE\", \"STOREPERIOD\") "
        "VALUES (?, 1, ?, ?, ?)");
    QList<DbParam> minuteRow;
    minuteRow << minute.at(0) << minute.at(0) << minute.at(1) << minute.at(2);
    QList<DbParam> secondRow;
    secondRow << second.at(0) << second.at(0) << second.at(1) << second.at(2);
    QList<DbParam> thirdRow;
    thirdRow << DbParam::integerParam(12) << DbParam::integerParam(12) << minute.at(1) << minute.at(2);
    QList<DbParam> meterRow;
    meterRow << DbParam::integerParam(13) << DbParam::integerParam(13) << minute.at(1) << minute.at(2);
    return db.execParams(insert, minuteRow, error) && db.execParams(insert, secondRow, error)
           && db.execParams(insert, thirdRow, error) && db.execParams(insert, meterRow, error);
}

int runQueryCheck(const QStringList &args) {
    if (args.size() != 3) {
        return fail(QStringLiteral("参数个数不对，用 --help 查看用法"));
    }
    const QString driverPath = args.at(1);
    const QString schemaPath = args.at(2);
    const QDate firstDay(2026, 11, 8);
    const qint64 start = QDateTime(QDate(2026, 11, 8), QTime(22, 0, 0)).toMSecsSinceEpoch();

    Rng rng(0x2026110822ULL);
    QList<Truth> truths;
    truths.append(makeMinuteTruth(rng, 10, firstDay, 3));
    truths.append(makeSecondTruth(rng, 11, start, 50));
    truths.append(makeMinuteTruth(rng, 12, firstDay.addDays(1), 2));
    truths.append(makeMeterTruth(rng, 13, firstDay, 3));

    QString error;
    {
        QTemporaryDir dir;
        if (!dir.isValid()) {
            return fail(QStringLiteral("无法创建临时目录"));
        }
        arp::db::Database db;
        if (!openDatabase(db, driverPath, schemaPath, dir.path(), &error)) {
            return fail(QStringLiteral("建库失败: %1").arg(error));
        }
        RelationalBackend relational(&db);
        /* 旧驱动（ABI 版本 2）没有事务接口，关系库后端逐段自动提交，一批不是原子的。 */
        if (!runSuite(&relational, truths, QStringLiteral("关系库后端"), db.supportsTransactions(),
                      &error)) {
            return fail(error);
        }
        db.close();
    }
    {
        MemoryBackend memory;
        if (!runSuite(&memory, truths, QStringLiteral("内存后端"), false, &error)) {
            return fail(error);
        }
    }
    std::printf("arp_hisstore_query_check ok\n");
    return 0;
}

} // namespace

/* 命令行入口的逻辑。--help、--version 输出到 stdout 并返回 0。 */
int runQueryCheckMain(const QStringList &args) {
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            printUsage();
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            std::printf("%s\n", kVersionText);
            return 0;
        }
    }
    return runQueryCheck(args);
}

} // namespace hisstore
} // namespace arp

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    return arp::hisstore::runQueryCheckMain(QCoreApplication::arguments());
}
