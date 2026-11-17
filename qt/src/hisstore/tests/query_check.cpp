/*
 * arp_hisstore_query_check：历史查询的准确性自检，与存储后端无关。
 *
 * 用法：arp_hisstore_query_check <arp_db_sqlite 驱动路径> <01_schema.sql>
 *       arp_hisstore_query_check --help | --version
 *
 * 用确定的伪随机序列生成标准答案：分钟级 3 天和另一个分钟级 2 天（含缺数时段），秒级 50 小时（含跨小时、
 * 长空档、重复值、品质无效段），遥脉表底 3 天（含回零、换表和缺数）。标准答案写入后端，再用
 * HistoryQuery 查询 valueAt、rawRange、aggregate、invalidIntervals、表底增量 energyDelta、
 * 多登记一次读的 rawRanges、按桶聚合 buckets（分钟、整点、零点和随机切点，逐桶和整个区间），
 * 与独立实现的参考答案逐点、逐聚合比对，必须完全一致；分桶起点与逐个换算本机时间的结果一致；
 * 共用的历史登记清单（条数、遥信过滤、名称去空白、树、按信号找）。
 * 值是二的幂分数（k/1024），时长是整数毫秒，所以加权和与平均都是精确的，比较用按位相等。
 * 同一套测试跑这些后端：关系库（经 arp_db）、内存、ClickHouse。ClickHouse 本机用替身
 * （tests/fake_clickhouse.h，核对 HTTP、RowBinary、分块读取）；环境变量 ARP_CLICKHOUSE_URL 给出真实
 * 服务端（CI 的 Linux 作业起一个 ClickHouse 容器）时，再在一个临时库上跑一遍，用第三个参数的建表脚本建表，
 * 跑完删库。用户取 ARP_CLICKHOUSE_USER（可空），这个服务端不用口令。
 */

#include "fake_clickhouse.h"

#include "arp/hisstore/bucket_aggregate.h"
#include "arp/hisstore/clickhouse_backend.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/energy_delta.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/history_store_config.h"
#include "arp/hisstore/memory_backend.h"
#include "arp/hisstore/registration_list.h"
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
#include <QRandomGenerator>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTime>
#include <QVector>
#include <QtGlobal>

#include <algorithm>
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
    std::printf("用法: arp_hisstore_query_check <arp_db_sqlite 驱动路径> <01_schema.sql> "
                "[<ClickHouse 建表脚本>]\n"
                "      arp_hisstore_query_check --help | --version\n"
                "用标准答案核对历史查询（关系库、内存、ClickHouse 后端）。\n"
                "设了 ARP_CLICKHOUSE_URL 时另连真实的 ClickHouse，在临时库上用建表脚本建表再核对。\n");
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
    double weighted;
    QList<TimeInterval> invalid;
};

RefAggregate refAggregate(const QList<HistoryPoint> &points, qint64 t1, qint64 t2) {
    RefAggregate out;
    out.weighted = 0.0;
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
    out.weighted = weighted;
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
EnergyDelta refEnergyFrom(const Truth &truth, qint64 lookFrom, qint64 t1, qint64 t2);

EnergyDelta refEnergy(const Truth &truth, qint64 t1, qint64 t2) {
    return refEnergyFrom(truth,
                         segmentStartOf(truth.storeMode, t1) - segmentLengthMs(truth.storeMode), t1,
                         t2);
}

/* 同上，起点读数从 lookFrom 起的段里找（按桶聚合时从整个区间起点的前一段读起）。 */
EnergyDelta refEnergyFrom(const Truth &truth, qint64 lookFrom, qint64 t1, qint64 t2) {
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
            if (stored.at(i).timeMs > t1 && stored.at(i).timeMs <= t2
                && refGood(true, stored.at(i))) {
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
 * 参考答案：分桶起点按定义逐个找——本机时间读数正好是分钟、整点、零点的时刻。各地时差都是
 * 15 分钟的整数倍，整点只会落在 UTC 的 15 分钟边界上，所以整点每 15 分钟看一次，分钟每分钟看一次；
 * 零点按日期取。
 */
QList<qint64> refBucketStarts(qint64 fromMs, qint64 toMs, BucketWidth width) {
    QList<qint64> out;
    out << fromMs;
    if (width == BucketWidth::Day) {
        for (QDate day = QDateTime::fromMSecsSinceEpoch(fromMs).date().addDays(1);;
             day = day.addDays(1)) {
            const qint64 at = QDateTime(day, QTime(0, 0)).toMSecsSinceEpoch();
            if (at >= toMs) {
                break;
            }
            out << at;
        }
        return out;
    }
    const qint64 step = width == BucketWidth::Minute ? 60000 : 15 * 60000;
    for (qint64 at = (fromMs / step + 1) * step; at < toMs; at += step) {
        if (width == BucketWidth::Minute
            || QDateTime::fromMSecsSinceEpoch(at).time().minute() == 0) {
            out << at;
        }
    }
    return out;
}

/* 分桶起点：快路径与逐个换算的结果相同（ctest 在 Linux 上用有半小时夏令时的时区跑，切换日走慢路径）。 */
bool checkBucketStarts(Rng &rng, QString *error) {
    const qint64 base = QDateTime(QDate(2026, 1, 1), QTime(0, 0)).toMSecsSinceEpoch();
    const BucketWidth widths[] = {BucketWidth::Minute, BucketWidth::Hour, BucketWidth::Day};
    const qint64 spans[] = {3 * kMsPerDay, 20 * kMsPerDay, 400 * kMsPerDay};
    for (int i = 0; i < 300; ++i) {
        const int w = static_cast<int>(rng.below(3));
        qint64 from = base + rng.below(330 * kMsPerDay);
        if (rng.below(3) == 0) {
            from = segmentStartOf(kStoreSecond, from);
        }
        const qint64 to = from + 1 + rng.below(spans[w]);
        if (bucketStarts(from, to, widths[w]) != refBucketStarts(from, to, widths[w])) {
            *error = QStringLiteral("bucketStarts 与逐个换算不一致 [%1,%2) 桶宽 %3").arg(from).arg(to).arg(w);
            return false;
        }
    }
    return true;
}

/* 一个桶与参考答案比：时间加权部分同 refAggregate，样本同 refRawRange 里品质可用的点，积分是加权和
 * 除以一小时，表底增量同 refEnergyFrom（读数时刻在 (起点, 终点]，起点读数从整个区间起点的前一段找）。 */
bool sameBucket(const BucketStats &got, const Truth &truth, qint64 lookFrom, qint64 s, qint64 e) {
    if (got.startMs != s || got.endMs != e) {
        return false;
    }
    const RefAggregate want = refAggregate(truth.points, s, e);
    const HistoryAggregate &a = got.aggregate;
    if (a.hasValue != want.hasValue || a.validMs != want.validMs || a.invalidMs != want.invalidMs
        || a.hasFirst != want.hasFirst || a.hasLast != want.hasLast) {
        return false;
    }
    if (a.hasValue
        && (!bitsEqual(a.maxValue, want.maxValue) || !bitsEqual(a.minValue, want.minValue)
            || a.maxTimeMs != want.maxTime || a.minTimeMs != want.minTime
            || !bitsEqual(a.avgValue, want.avgValue))) {
        return false;
    }
    if ((a.hasFirst && !bitsEqual(a.firstValue, want.firstValue))
        || (a.hasLast && !bitsEqual(a.lastValue, want.lastValue))
        || !bitsEqual(got.integral, want.weighted / static_cast<double>(kMsPerHour))) {
        return false;
    }
    const QList<HistoryPoint> raw = refRawRange(truth.points, s, e);
    int count = 0;
    double sum = 0.0;
    for (int i = 0; i < raw.size(); ++i) {
        if (refGood(true, raw.at(i))) {
            ++count;
            sum += raw.at(i).value;
        }
    }
    return got.sampleCount == count && bitsEqual(got.sampleSum, sum)
           && sameEnergy(got.energy, refEnergyFrom(truth, lookFrom, s, e));
}

/* 逐桶收下，并记下同一登记的桶是否按顺序到来。 */
class CollectSink : public BucketSink {
public:
    explicit CollectSink(int keys, int stopAfter = -1)
        : m_buckets(keys)
        , m_stopAfter(stopAfter)
        , m_calls(0)
        , m_outOfOrder(false)
    {
    }

    bool onBucket(int keyIndex, int bucketIndex, const BucketStats &bucket) override {
        ++m_calls;
        if (bucketIndex != m_buckets[keyIndex].size()) {
            m_outOfOrder = true;
        }
        m_buckets[keyIndex].append(bucket);
        return m_stopAfter < 0 || m_calls < m_stopAfter;
    }

    QVector<QList<BucketStats> > m_buckets;
    int m_stopAfter;
    int m_calls;
    bool m_outOfOrder;
};

/* 桶的分法：分钟、整点、零点，或者随机切点（有的正好落在点的时刻上）。 */
QList<qint64> pickStarts(Rng &rng, const Truth &truth, qint64 t1, qint64 t2) {
    switch (rng.below(4)) {
    case 0:
        if (t2 - t1 <= 12 * kMsPerHour) {
            return bucketStarts(t1, t2, BucketWidth::Minute);
        }
        return bucketStarts(t1, t2, BucketWidth::Hour);
    case 1:
        return bucketStarts(t1, t2, BucketWidth::Hour);
    case 2:
        return bucketStarts(t1, t2, BucketWidth::Day);
    default:
        break;
    }
    QList<qint64> cuts;
    for (int i = 0; i < 20; ++i) {
        qint64 at = t1 + 1 + rng.below(qMax<qint64>(1, t2 - t1 - 1));
        if (rng.below(3) == 0 && !truth.points.isEmpty()) {
            at = truth.points.at(static_cast<int>(rng.below(truth.points.size()))).timeMs;
        }
        if (at > t1 && at < t2) {
            cuts << at;
        }
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    cuts.prepend(t1);
    return cuts;
}

/* 存下来的段从 lookFrom 起的点：查询逐段读到的就是这些。 */
QList<HistoryPoint> storedFrom(const Truth &truth, qint64 lookFrom) {
    QList<HistoryPoint> stored;
    for (int s = 0; s < truth.segments.size(); ++s) {
        if (truth.segments.at(s).startMs >= lookFrom) {
            stored += truth.segments.at(s).points;
        }
    }
    return stored;
}

/*
 * 按桶聚合：多个登记（含重复的和没有数据的）一次算，每个桶与整个区间都与参考答案逐项按位相同；
 * 内存里的 aggregateBuckets 与逐段读的结果按位相同；sink 要求停止时不再交桶，查询返回停止。
 */
bool checkBuckets(HistoryQuery &query, const QList<Truth> &truths, qint64 t1, qint64 t2,
                  const QList<qint64> &starts, QString *error) {
    QList<SeriesKey> keys;
    for (int t = 0; t < truths.size(); ++t) {
        keys << SeriesKey(truths.at(t).linkId, truths.at(t).storeMode);
    }
    keys << SeriesKey(truths.at(0).linkId, truths.at(0).storeMode) << SeriesKey(4242, kStoreMinute);
    CollectSink sink(keys.size());
    QList<BucketStats> totals;
    QString queryError;
    if (!query.buckets(keys, starts, t2, &sink, &totals, &queryError)) {
        *error = QStringLiteral("buckets 出错: %1").arg(queryError);
        return false;
    }
    const QString where = QStringLiteral("[%1,%2) %3 个桶").arg(t1).arg(t2).arg(starts.size());
    if (sink.m_outOfOrder || totals.size() != keys.size()) {
        *error = QStringLiteral("buckets 的桶没有按顺序到来或份数不对 %1").arg(where);
        return false;
    }
    for (int k = 0; k < keys.size(); ++k) {
        const QList<BucketStats> &got = sink.m_buckets.at(k);
        if (got.size() != starts.size()) {
            *error = QStringLiteral("buckets 第 %1 份桶数不对 %2").arg(k).arg(where);
            return false;
        }
        if (k == keys.size() - 1) {
            for (int b = 0; b < got.size(); ++b) {
                if (got.at(b).aggregate.hasValue || got.at(b).energy.hasBase) {
                    *error = QStringLiteral("没有数据的登记有了值 %1").arg(where);
                    return false;
                }
            }
            continue;
        }
        const Truth &truth = truths.at(k < truths.size() ? k : 0);
        const qint64 lookFrom =
            segmentStartOf(truth.storeMode, t1) - segmentLengthMs(truth.storeMode);
        for (int b = 0; b < got.size(); ++b) {
            const qint64 end = b + 1 < starts.size() ? starts.at(b + 1) : t2;
            if (!sameBucket(got.at(b), truth, lookFrom, starts.at(b), end)) {
                *error = QStringLiteral("link=%1 第 %2 个桶与参考不一致 %3").arg(truth.linkId).arg(b).arg(where);
                return false;
            }
        }
        if (!sameBucket(totals.at(k), truth, lookFrom, t1, t2)) {
            *error = QStringLiteral("link=%1 整个区间的统计与参考不一致 %2").arg(truth.linkId).arg(where);
            return false;
        }
        BucketStats memoryTotal;
        const QVector<BucketStats> memory =
            aggregateBuckets(storedFrom(truth, lookFrom), starts, t2, &memoryTotal);
        bool same = memory.size() == got.size()
                    && sameBucket(memoryTotal, truth, lookFrom, t1, t2);
        for (int b = 0; same && b < memory.size(); ++b) {
            same = bitsEqual(memory.at(b).integral, got.at(b).integral)
                   && memory.at(b).sampleCount == got.at(b).sampleCount
                   && sameEnergy(memory.at(b).energy, got.at(b).energy)
                   && bitsEqual(memory.at(b).aggregate.avgValue, got.at(b).aggregate.avgValue);
        }
        if (!same) {
            *error = QStringLiteral("link=%1 内存里分桶与逐段读不一致 %2").arg(truth.linkId).arg(where);
            return false;
        }
    }
    if (starts.size() >= 3) {
        CollectSink stopping(keys.size(), 2);
        if (query.buckets(keys, starts, t2, &stopping, nullptr, &queryError)
            || stopping.m_calls != 2) {
            *error = QStringLiteral("sink 要求停止后还在交桶（%1 次）%2").arg(stopping.m_calls).arg(where);
            return false;
        }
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
            same = got.at(k).at(i).timeMs == want.at(i).timeMs
                   && sameState(got.at(k).at(i), want.at(i));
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
    for (int i = 0; i < 80; ++i) {
        qint64 t1 = 0;
        qint64 t2 = 0;
        pickWindow(rng, overallStart, overallEnd, &t1, &t2);
        const QList<qint64> starts = pickStarts(rng, truths.at(i % truths.size()), t1, t2);
        if (!checkBuckets(query, truths, t1, t2, starts, error)) {
            *error = label + ": " + *error;
            return false;
        }
    }
    const QList<qint64> days = bucketStarts(overallStart, overallEnd, BucketWidth::Hour);
    if (!checkBuckets(query, truths, overallStart, overallEnd, days, error)) {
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

/*
 * 共用的历史登记清单：只要遥测、遥脉；名称去掉首尾空白，补了空格的厂站名与原名归一组；
 * 树的每个点只出现一次；按 ID 找、按信号找（分钟级和秒级都有时取分钟级）。
 */
bool checkRegistrationList(arp::db::Database &db, QString *error) {
    const char *rows[] = {
        "(20, 1, 501, '母线电压', 1, 5, '测试站', '10kV 母线', 'I 段')",
        "(21, 1, 501, '母线电压', 2, 1, '测试站', '10kV 母线', 'I 段')",
        "(22, 3, 601, '进线电量', 2, 1, '测试站  ', '进线', '电能表')",
        "(23, 2, 701, '开关位置', 1, 5, '测试站', '进线', '开关')",
        "(24, 1, 502, '主变温度', 1, 5, '乙站', '主变', '本体')",
        "(25, 3, 602, '出线电量', 2, 1, '测试站', '进线', '电能表')",
    };
    for (int i = 0; i < 6; ++i) {
        if (!db.exec(
                QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, "
                               "STOREPERIOD, SITENAME, BAYNAME, EQUIPNAME) VALUES ")
                    + QString::fromUtf8(rows[i]),
                error)) {
            return false;
        }
    }
    RegistrationList list;
    if (!list.load(&db, error)) {
        return false;
    }
    /* 前面登记的 10～13 没有名称，加上这里的 5 条遥测、遥脉；23 是遥信，不要。 */
    if (list.all().size() != 9 || list.find(23) != nullptr || list.find(22) == nullptr
        || list.find(22)->SITENAME != QStringLiteral("测试站")) {
        *error = QStringLiteral("登记清单的条数、遥信过滤或名称去空白不对（%1 条）").arg(list.all().size());
        return false;
    }
    const acquire::HTDAYSTORE *both = list.findSignal(1, 501);
    const acquire::HTDAYSTORE *secondOnly = list.findSignal(3, 602);
    if (both == nullptr || both->ID != 20 || secondOnly == nullptr || secondOnly->ID != 25
        || list.findSignal(2, 701) != nullptr) {
        *error = QStringLiteral("按信号找登记不对（分钟级优先）");
        return false;
    }
    const QList<SiteGroup> tree = list.tree();
    QList<int> seen;
    int testSite = 0;
    for (int s = 0; s < tree.size(); ++s) {
        testSite += tree.at(s).SITENAME == QStringLiteral("测试站") ? 1 : 0;
        for (int b = 0; b < tree.at(s).bays.size(); ++b) {
            const BayGroup &bay = tree.at(s).bays.at(b);
            for (int e = 0; e < bay.equipments.size(); ++e) {
                const EquipGroup &equip = bay.equipments.at(e);
                for (int p = 0; p < equip.points.size(); ++p) {
                    const acquire::HTDAYSTORE &item = list.all().at(equip.points.at(p));
                    if (item.SITENAME != tree.at(s).SITENAME || item.BAYNAME != bay.BAYNAME
                        || item.EQUIPNAME != equip.EQUIPNAME) {
                        *error = QStringLiteral("登记 %1 挂错了树枝").arg(item.ID);
                        return false;
                    }
                    seen << equip.points.at(p);
                }
            }
        }
    }
    std::sort(seen.begin(), seen.end());
    QList<int> every;
    for (int i = 0; i < list.all().size(); ++i) {
        every << i;
    }
    if (seen != every || testSite != 1 || tree.size() != 3) {
        *error = QStringLiteral("登记树不对：%1 个厂站，测试站 %2 个").arg(tree.size()).arg(testSite);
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
    thirdRow << DbParam::integerParam(12) << DbParam::integerParam(12) << minute.at(1)
             << minute.at(2);
    QList<DbParam> meterRow;
    meterRow << DbParam::integerParam(13) << DbParam::integerParam(13) << minute.at(1)
             << minute.at(2);
    return db.execParams(insert, minuteRow, error) && db.execParams(insert, secondRow, error)
           && db.execParams(insert, thirdRow, error) && db.execParams(insert, meterRow, error);
}

/* 写一个配置文件（UTF-8）。 */
bool writeText(const QString &path, const QString &text) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(text.toUtf8()) == text.toUtf8().size();
}

/*
 * 历史存放位置的配置：没有 history.ini 是关系库；ClickHouse 的写法读得出来；口令、不认识的键、
 * 重复的键、分段、错的 backend、https、超时越界都报错；口令环境变量写了名字却没设时建不出后端。
 */
bool checkStoreConfig(const QString &dir, QString *error) {
    const QString dbIni = QDir(dir).filePath(QStringLiteral("database.ini"));
    const QString path = historyStoreConfigBeside(dbIni);
    HistoryStoreConfig config;
    config.kind = HistoryStoreConfig::Kind::ClickHouse;
    if (!loadHistoryStoreBeside(dbIni, &config, error)
        || config.kind != HistoryStoreConfig::Kind::Relational) {
        *error = QStringLiteral("没有 history.ini 时应当是关系库");
        return false;
    }
    const char kGood[] =
        "; 注释\nbackend=clickhouse\nurl=http://127.0.0.1:18123\ndatabase=hist\nuser=arp\n"
        "password_env=ARP_CHECK_NO_SUCH_VARIABLE\ntimeout_ms=2000\n";
    if (!writeText(path, QString::fromUtf8(kGood)) || !loadHistoryStoreBeside(dbIni, &config, error)
        || config.kind != HistoryStoreConfig::Kind::ClickHouse || config.database != QLatin1String("hist")
        || config.user != QLatin1String("arp") || config.timeoutMs != 2000) {
        *error = QStringLiteral("ClickHouse 的配置没读对: %1").arg(*error);
        return false;
    }
    qunsetenv("ARP_CHECK_NO_SUCH_VARIABLE");
    if (createHistoryBackend(config, nullptr, error) || !error->contains(QLatin1String("ARP_CHECK"))) {
        *error = QStringLiteral("口令环境变量没设时应当建不出 ClickHouse 后端");
        return false;
    }
    const char *const bad[] = {
        "backend=clickhouse\nurl=http://127.0.0.1\npassword=secret\n",
        "backend=clickhouse\nurl=http://127.0.0.1\nhost=x\n",
        "backend=clickhouse\nbackend=relational\n",
        "[history]\nbackend=clickhouse\n",
        "backend=influx\n",
        "backend=clickhouse\nurl=https://127.0.0.1:8443\n",
        "backend=clickhouse\nurl=http://127.0.0.1\ntimeout_ms=5\n",
        "backend=clickhouse\nurl=http://127.0.0.1\npassword_env=1BAD\n",
    };
    for (const char *text : bad) {
        QString ignored;
        HistoryStoreConfig before;
        if (!writeText(path, QString::fromUtf8(text)) || loadHistoryStoreConfig(path, &before, &ignored)) {
            *error = QStringLiteral("应当报错的历史存放配置读通过了：%1").arg(QString::fromUtf8(text));
            return false;
        }
    }
    return true;
}

/* ClickHouse 里没有登记表：清理时哪些登记是哪种存储方式，按标准答案给（另加成批写核对用的 99，分钟级）。 */
ClickHouseBackend::LinkSource linksOf(const QList<Truth> &truths) {
    return [truths](int storeMode, QList<qint64> *ids, QString *) {
        ids->clear();
        for (int i = 0; i < truths.size(); ++i) {
            if (truths.at(i).storeMode == storeMode) {
                ids->append(truths.at(i).linkId);
            }
        }
        if (storeMode == kStoreMinute) {
            ids->append(99);
        }
        return true;
    };
}

/* 建表脚本里的语句：去掉 -- 注释，按分号切开。 */
QStringList statementsOf(const QString &path, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("读不了建表脚本 %1").arg(path);
        return QStringList();
    }
    QStringList kept;
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        if (!lines.at(i).trimmed().startsWith(QLatin1String("--"))) {
            kept << lines.at(i);
        }
    }
    QStringList statements;
    const QStringList parts = kept.join(QLatin1Char('\n')).split(QLatin1Char(';'));
    for (int i = 0; i < parts.size(); ++i) {
        if (!parts.at(i).trimmed().isEmpty()) {
            statements << parts.at(i).trimmed();
        }
    }
    return statements;
}

/* 真实的 ClickHouse：临时库（名字带进程号和随机数）里建表、跑同一套核对，最后删库。 */
bool runClickHouseServer(const QString &url, const QString &ddlPath, const QList<Truth> &truths,
                         QString *error) {
    const QString name = QStringLiteral("arp_check_%1_%2")
                             .arg(QCoreApplication::applicationPid())
                             .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
    HistoryStoreConfig config;
    config.kind = HistoryStoreConfig::Kind::ClickHouse;
    config.url = url;
    config.user = qEnvironmentVariable("ARP_CLICKHOUSE_USER");
    ClickHouseBackend server(config, QString(), linksOf(truths));
    if (!server.execute(QStringLiteral("CREATE DATABASE `%1`").arg(name), error)) {
        *error = QStringLiteral("ClickHouse 建临时库失败: %1").arg(*error);
        return false;
    }
    config.database = name;
    ClickHouseBackend backend(config, QString(), linksOf(truths));
    const QStringList statements = statementsOf(ddlPath, error);
    bool ok = !statements.isEmpty();
    for (int i = 0; ok && i < statements.size(); ++i) {
        ok = backend.execute(statements.at(i), error);
    }
    if (ok) {
        ok = runSuite(&backend, truths, QStringLiteral("ClickHouse 后端（服务端）"), true, error);
    }
    QString dropError;
    if (!server.execute(QStringLiteral("DROP DATABASE `%1`").arg(name), &dropError) && ok) {
        *error = QStringLiteral("ClickHouse 删临时库失败: %1").arg(dropError);
        ok = false;
    }
    return ok;
}

int runQueryCheck(const QStringList &args) {
    if (args.size() != 3 && args.size() != 4) {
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
    Rng startsRng(0x5eed2026ULL);
    if (!checkBucketStarts(startsRng, &error)) {
        return fail(error);
    }
    {
        QTemporaryDir dir;
        if (!dir.isValid()) {
            return fail(QStringLiteral("无法创建临时目录"));
        }
        arp::db::Database db;
        if (!openDatabase(db, driverPath, schemaPath, dir.path(), &error)) {
            return fail(QStringLiteral("建库失败: %1").arg(error));
        }
        if (!checkRegistrationList(db, &error)) {
            return fail(error);
        }
        if (!checkStoreConfig(dir.path(), &error)) {
            return fail(error);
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
    {
        /* ClickHouse 后端对替身：一批先整批换算再发，坏段整批不发，所以是原子的。 */
        FakeClickHouse fake;
        const quint16 port = fake.begin();
        if (port == 0) {
            return fail(QStringLiteral("ClickHouse 替身监听不了端口"));
        }
        HistoryStoreConfig config;
        config.kind = HistoryStoreConfig::Kind::ClickHouse;
        config.url = QStringLiteral("http://127.0.0.1:%1").arg(port);
        config.user = QStringLiteral("arp_check");
        ClickHouseBackend clickhouse(config, QString(), linksOf(truths));
        if (!clickhouse.reconnect(&error)) {
            return fail(QStringLiteral("ClickHouse 替身连不上: %1").arg(error));
        }
        if (!runSuite(&clickhouse, truths, QStringLiteral("ClickHouse 后端（替身）"), true, &error)) {
            return fail(error);
        }
        if (fake.withUser() != fake.requests() || fake.inserts() == 0) {
            return fail(QStringLiteral("ClickHouse 后端的请求没有都带用户（%1 / %2）")
                            .arg(fake.withUser())
                            .arg(fake.requests()));
        }
        /* 服务端回的错误文字要原样报出来。 */
        if (clickhouse.execute(QStringLiteral("SELECT nothing"), &error)
            || !error.contains(QLatin1String("Code: 62"))) {
            return fail(QStringLiteral("ClickHouse 的错误文字没有报出来: %1").arg(error));
        }
        fake.end();
    }
    const QString clickhouseUrl = qEnvironmentVariable("ARP_CLICKHOUSE_URL");
    if (clickhouseUrl.isEmpty()) {
        std::printf("arp_hisstore_query_check: 没设 ARP_CLICKHOUSE_URL，真实 ClickHouse 这一遍不跑\n");
    } else if (args.size() != 4) {
        return fail(QStringLiteral("设了 ARP_CLICKHOUSE_URL 时要给 ClickHouse 建表脚本"));
    } else if (!runClickHouseServer(clickhouseUrl, args.at(3), truths, &error)) {
        return fail(error);
    } else {
        std::printf("arp_hisstore_query_check: 真实 ClickHouse 一致\n");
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
