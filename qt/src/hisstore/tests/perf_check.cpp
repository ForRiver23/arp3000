/*
 * arp_hisstore_perf_check：历史存储性能基准。自带数据，不依赖外部库和网络。返回 0 表示核对通过。
 *
 * 用法：arp_hisstore_perf_check --driver <arp_db_sqlite> --schema <01_schema.sql> [选项]
 *       arp_hisstore_perf_check --memory [选项]
 *       arp_hisstore_perf_check --help | --version
 *
 * 进程内实时库放 N 个遥测点，N 个分钟级登记（周期 P 分钟）、M 个秒级登记（周期 1 秒，取前 M 个点）。
 * 时钟是外部时钟，由本程序一秒一秒推进，结果与机器快慢无关：从某日 23:57 起跑 D 分钟（跨过午夜）。
 * 每个模拟秒：前置把 N 个点的断面各改一次（值每秒都变，部分点有一段品质无效），
 * 然后与 arp_hisstore 主循环一样调用分钟级与秒级的 tick；每 60 秒开一轮分钟级写库，每 5 秒开一轮秒级
 * （产品缺省 --flush-ms 60000、--second-flush-ms 5000），写库用产品的 FlushPacer 分摊到这个周期剩下的
 * 时间里（周期按 --tick-ms，缺省 1000 毫秒的真实时间算；本程序不真的睡，剩下的时间直接进下一个模拟秒），
 * 最后再全部写一次。--whole-flush 按改前的做法：到了间隔一次写完，写完才采下一次样。
 * 报告每次 tick、每批写库的耗时分位数和写的行数，每个周期花掉的时间（采样加写库），超过周期的就是
 * 下一次采样被推迟的；后端是 SQLite 文件库（经 arp_db，与产品同一路径）。
 *
 * 准确性核对（ROADMAP「查询必须准确」）：写完后用 HistoryQuery 从后端读回，与独立算出的参考答案比较：
 *  - 分钟级：每个时段起点的 valueAt（值与品质），以及整段的 aggregate（最大、最小、时间加权平均、
 *    首、末、可用与不可用时长），按位相等；
 *  - 秒级：rawRange 的每一个变化点（毫秒时标、值、品质）按位相等；
 *  - HTDAYSTORE_DATA 的行数等于登记数乘以跨过的日数或小时数。
 * 值是 k/8，时长是整数毫秒，加权和是精确的，所以能按位比较。点多时按等间隔抽 1000 个点核对。
 *
 * 缺省是短模式（N=2000、M=50、D=10，ctest 用）；--points 100000 跑完整规模。库在 QTemporaryDir 里。
 */

#include "arp/hisstore/clock.h"
#include "arp/hisstore/flush_pacer.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/memory_backend.h"
#include "arp/hisstore/recorder.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/second_recorder.h"
#include "arp/hisstore/store_units.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QString>
#include <QTemporaryDir>
#include <QTime>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace arp {
namespace hisstore {
namespace {

const char kProgramName[] = "arp_hisstore_perf_check";
const qint64 kMsPerSecond = 1000;
const qint64 kMsPerMinute = 60000;
const qint64 kSecondLinkBase = 10000000;
const int kMinuteFlushSeconds = 60;
const int kSecondFlushSeconds = 5;
const int kMaxChecked = 1000;

std::int64_t steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string formatNs(std::int64_t ns) {
    char text[32];
    if (ns < 10000) {
        std::snprintf(text, sizeof(text), "%lldns", static_cast<long long>(ns));
    } else if (ns < 10000000) {
        std::snprintf(text, sizeof(text), "%.1fus", static_cast<double>(ns) / 1e3);
    } else {
        std::snprintf(text, sizeof(text), "%.1fms", static_cast<double>(ns) / 1e6);
    }
    return text;
}

/* 样本（纳秒）的分位数：n、p50、p90、p99、最大，以及总和。会把样本排序。 */
std::string percentiles(std::vector<std::int64_t> *samples) {
    if (samples->empty()) {
        return "n=0";
    }
    std::int64_t total = 0;
    for (std::size_t i = 0; i < samples->size(); ++i) {
        total += (*samples)[i];
    }
    std::sort(samples->begin(), samples->end());
    const std::size_t n = samples->size();
    const auto at = [&](double q) {
        std::size_t index = static_cast<std::size_t>(q * static_cast<double>(n));
        if (index >= n) {
            index = n - 1;
        }
        return formatNs((*samples)[index]);
    };
    return "n=" + std::to_string(n) + " p50=" + at(0.50) + " p90=" + at(0.90) + " p99=" + at(0.99)
        + " max=" + formatNs(samples->back()) + " total=" + formatNs(total);
}

int failures = 0;

void expect(bool condition, const std::string &what) {
    if (!condition) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, what.c_str());
        failures += 1;
    }
}

std::string utf8(const QString &text) {
    return std::string(text.toUtf8().constData());
}

struct Options {
    int points = 2000;
    int secondPoints = 50;
    int minutes = 10;
    int periodMinutes = 5;
    int tickMs = 1000;
    bool memory = false;
    bool wholeFlush = false;
    QString driver;
    QString schema;
};

/* 包一层后端：数每批写了多少段、花了多久。读、清理、重连原样转给里面的后端。 */
class CountingBackend : public HistoryBackend {
public:
    explicit CountingBackend(HistoryBackend *inner)
        : m_inner(inner)
        , m_minuteRows(0)
        , m_secondRows(0)
    {
    }

    bool writeSegment(const Segment &segment, QString *error) override {
        return writeSegments(QList<Segment>() << segment, error);
    }

    bool writeSegments(const QList<Segment> &segments, QString *error) override {
        const std::int64_t t0 = steadyNs();
        const bool ok = m_inner->writeSegments(segments, error);
        m_batchNs.push_back(steadyNs() - t0);
        if (ok) {
            for (int i = 0; i < segments.size(); ++i) {
                if (segments.at(i).storeMode == kStoreMinute) {
                    ++m_minuteRows;
                } else {
                    ++m_secondRows;
                }
            }
        }
        return ok;
    }

    bool readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                      QList<Segment> *out, QString *error) override {
        return m_inner->readSegments(linkId, storeMode, fromMs, toMs, out, error);
    }

    bool purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) override {
        return m_inner->purgeBefore(storeMode, cutoffMs, deleted, error);
    }

    bool reconnect(QString *error) override {
        return m_inner->reconnect(error);
    }

    QString backendName() const override {
        return m_inner->backendName();
    }

    qint64 minuteRows() const {
        return m_minuteRows;
    }

    qint64 secondRows() const {
        return m_secondRows;
    }

    std::vector<std::int64_t> *batchNs() {
        return &m_batchNs;
    }

private:
    HistoryBackend *m_inner;
    qint64 m_minuteRows;
    qint64 m_secondRows;
    std::vector<std::int64_t> m_batchNs;
};

/* 第 t 秒（从 0 计）第 id 个点的断面值：k/8，每秒都变。 */
double valueAt(qint64 id, qint64 t) {
    return static_cast<double>((id * 31 + t) % 997) / 8.0;
}

/* 每 97 个点里有一个，在第 3、4 分钟品质无效。 */
qint64 statusAt(qint64 id, qint64 t) {
    const qint64 minute = t / 60;
    return (id % 97 == 0 && (minute == 3 || minute == 4)) ? scada::quality::Invalid : 0;
}

bool bitsEqual(double a, double b) {
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

bool sameValue(double a, double b) {
    return (std::isnan(a) && std::isnan(b)) || bitsEqual(a, b);
}

/* 抽查的点：点少时全部，点多时等间隔取 kMaxChecked 个，含首尾。 */
std::vector<qint64> sampleIds(int count) {
    std::vector<qint64> ids;
    if (count <= kMaxChecked) {
        for (int i = 1; i <= count; ++i) {
            ids.push_back(i);
        }
        return ids;
    }
    for (int k = 0; k < kMaxChecked; ++k) {
        ids.push_back(1 + static_cast<qint64>(k) * (count - 1) / (kMaxChecked - 1));
    }
    return ids;
}

/* 分钟级参考答案：时段值是时段内第一次品质可用的采样值（DayRecord 的规则），按定义独立算。 */
struct Slot {
    qint64 startMs;
    bool good;
    double value;
};

std::vector<Slot> referenceSlots(qint64 id, qint64 startMs, int seconds, qint64 periodMs) {
    std::vector<Slot> slotList;
    for (int t = 0; t < seconds; ++t) {
        const qint64 now = startMs + t * kMsPerSecond;
        const qint64 dayStart = segmentStartOf(kStoreMinute, now);
        const qint64 slotStart = dayStart + (now - dayStart) / periodMs * periodMs;
        if (slotList.empty() || slotList.back().startMs != slotStart) {
            Slot slot;
            slot.startMs = slotStart;
            slot.good = false;
            slot.value = 0.0;
            slotList.push_back(slot);
        }
        if (!slotList.back().good && !scada::quality::blocksValue(statusAt(id, t))) {
            slotList.back().good = true;
            slotList.back().value = valueAt(id, t);
        }
    }
    return slotList;
}

void checkMinute(HistoryQuery *query, qint64 id, qint64 startMs, qint64 endMs, int seconds,
                 qint64 periodMs) {
    const std::vector<Slot> slotList = referenceSlots(id, startMs, seconds, periodMs);
    QString error;
    for (std::size_t k = 0; k < slotList.size(); ++k) {
        const qint64 at = std::max(slotList[k].startMs, startMs);
        HistoryPoint point;
        bool found = false;
        if (!query->valueAt(id, kStoreMinute, at, &point, &found, &error)) {
            expect(false, "minute valueAt: " + utf8(error));
            return;
        }
        const bool good = found && isGoodPoint(point);
        if (good != slotList[k].good || (good && !bitsEqual(point.value, slotList[k].value))) {
            expect(false, "minute point " + std::to_string(id) + " slot "
                              + std::to_string(slotList[k].startMs));
            return;
        }
    }
    /* 参考聚合：阶梯保持，时段 k 的值保持到下一个时段起点，区间截到 [startMs, endMs)。 */
    bool hasValue = false;
    double maxValue = 0.0, minValue = 0.0, weighted = 0.0;
    qint64 maxTime = 0, minTime = 0, validMs = 0, invalidMs = 0;
    for (std::size_t k = 0; k < slotList.size(); ++k) {
        const qint64 a = std::max(slotList[k].startMs, startMs);
        const qint64 b = std::min(slotList[k].startMs + periodMs, endMs);
        if (b <= a) {
            continue;
        }
        if (!slotList[k].good) {
            invalidMs += b - a;
            continue;
        }
        const double v = slotList[k].value;
        if (!hasValue || v > maxValue) {
            maxValue = v;
            maxTime = a;
        }
        if (!hasValue || v < minValue) {
            minValue = v;
            minTime = a;
        }
        hasValue = true;
        weighted += v * static_cast<double>(b - a);
        validMs += b - a;
    }
    HistoryAggregate aggregate;
    QList<TimeInterval> invalid;
    if (!query->aggregate(id, kStoreMinute, startMs, endMs, &aggregate, &invalid, &error)) {
        expect(false, "minute aggregate: " + utf8(error));
        return;
    }
    const double avg = validMs > 0 ? weighted / static_cast<double>(validMs) : 0.0;
    const bool same = aggregate.hasValue == hasValue && aggregate.validMs == validMs
        && aggregate.invalidMs == invalidMs
        && (!hasValue
            || (bitsEqual(aggregate.maxValue, maxValue) && bitsEqual(aggregate.minValue, minValue)
                && aggregate.maxTimeMs == maxTime && aggregate.minTimeMs == minTime
                && bitsEqual(aggregate.avgValue, avg)))
        && aggregate.hasFirst == slotList.front().good
        && (!slotList.front().good || bitsEqual(aggregate.firstValue, slotList.front().value))
        && aggregate.hasLast == slotList.back().good
        && (!slotList.back().good || bitsEqual(aggregate.lastValue, slotList.back().value));
    expect(same, "minute aggregate of point " + std::to_string(id));
}

void checkSecond(HistoryQuery *query, qint64 id, qint64 startMs, qint64 endMs, int seconds) {
    QList<HistoryPoint> expected;
    for (int t = 0; t < seconds; ++t) {
        const HistoryPoint point(startMs + t * kMsPerSecond, valueAt(id, t), statusAt(id, t));
        if (expected.isEmpty() || expected.last().quality != point.quality
            || !sameValue(expected.last().value, point.value)) {
            expected.append(point);
        }
    }
    QList<HistoryPoint> actual;
    QString error;
    if (!query->rawRange(kSecondLinkBase + id, kStoreSecond, startMs, endMs, &actual, &error)) {
        expect(false, "second rawRange: " + utf8(error));
        return;
    }
    bool same = actual.size() == expected.size();
    for (int i = 0; same && i < actual.size(); ++i) {
        same = actual.at(i).timeMs == expected.at(i).timeMs
            && actual.at(i).quality == expected.at(i).quality
            && sameValue(actual.at(i).value, expected.at(i).value);
    }
    expect(same, "second rawRange of point " + std::to_string(id) + " ("
                     + std::to_string(actual.size()) + " of " + std::to_string(expected.size())
                     + " points)");
}

qint64 countRows(db::Database *db) {
    QList<DbRow> rows;
    QString error;
    if (!db->queryRows(QStringLiteral("SELECT COUNT(*) FROM \"HTDAYSTORE_DATA\""),
                       QList<DbParam>(), &rows, &error)
        || rows.isEmpty()) {
        return -1;
    }
    return rows.first().first().text().toLongLong();
}

bool openDatabase(const Options &options, const QString &dir, db::Database *db, QString *error) {
    const QString iniPath = QDir(dir).filePath(QStringLiteral("db.ini"));
    QFile file(iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        *error = QStringLiteral("cannot write %1").arg(iniPath);
        return false;
    }
    QByteArray text;
    text += "driver=sqlite\n";
    text += "library=" + options.driver.toUtf8() + "\n";
    text += "host=\nport=0\n";
    text += "database=" + QDir(dir).filePath(QStringLiteral("his.db")).toUtf8() + "\n";
    text += "user=\n";
    file.write(text);
    file.close();
    int statements = 0;
    return db->loadFromIni(iniPath, error) && db->open(error)
        && db->execScript(options.schema, &statements, error);
}

int run(const Options &options) {
    const int n = options.points;
    const int m = std::min(options.secondPoints, n);
    const qint64 periodMs = options.periodMinutes * kMsPerMinute;
    const int seconds = options.minutes * 60;

    QTemporaryDir tempDir;
    db::Database database;
    std::unique_ptr<HistoryBackend> backend;
    QString error;
    if (options.memory) {
        backend.reset(new MemoryBackend());
    } else {
        if (!tempDir.isValid() || !openDatabase(options, tempDir.path(), &database, &error)) {
            expect(false, "database: " + utf8(error));
            return 1;
        }
        backend.reset(new RelationalBackend(&database));
    }

    rtdb::RtdbMng &rtdb = rtdb::RtdbMng::instance();
    rtdb::Capacity capacity;
    capacity.analogPoints = n;
    if (rtdb.open(capacity) != rtdb::kOk) {
        expect(false, "rtdb open");
        return 1;
    }
    /* 某日 23:57 起跑，跨过午夜。 */
    const qint64 startMs = QDateTime(QDate(2026, 11, 12), QTime(23, 57, 0)).toMSecsSinceEpoch();
    const qint64 endMs = startMs + seconds * kMsPerSecond;
    qint64 nowMs = startMs;
    const Clock clock = Clock::external(&nowMs);
    CountingBackend counting(backend.get());
    Recorder minute(clock, &rtdb, &counting);
    SecondRecorder second(clock, &rtdb, &counting, 0.0);
    for (int id = 1; id <= n; ++id) {
        StorePoint point;
        point.linkId = id;
        point.sigType = 1;
        point.sigId = id;
        point.periodMs = periodMs;
        expect(minute.addPoint(point, &error), "minute addPoint");
        if (id <= m) {
            point.linkId = kSecondLinkBase + id;
            point.periodMs = kMsPerSecond;
            expect(second.addPoint(point, &error), "second addPoint");
        }
    }
    std::printf("== hisstore backend=%s points=%d minutePeriod=%dmin secondPoints=%d "
                "simulated=%dmin flush=%s tick=%dms\n",
                utf8(backend->backendName()).c_str(), n, options.periodMinutes, m,
                options.minutes, options.wholeFlush ? "whole" : "paced", options.tickMs);
    std::fflush(stdout);

    std::vector<std::int64_t> frontNs, minuteTickNs, secondTickNs, cycleNs, writeNs;
    FlushPacer pacer(&minute, &second);
    QElapsedTimer realClock;
    realClock.start();
    const std::int64_t tickNs = static_cast<std::int64_t>(options.tickMs) * 1000000;
    int lateCycles = 0;
    std::int64_t maxLateNs = 0;
    int pendingCycles = 0;
    int maxPendingCycles = 0;
    const std::int64_t runStart = steadyNs();
    for (int t = 0; t < seconds; ++t) {
        nowMs = startMs + t * kMsPerSecond;
        std::int64_t t0 = steadyNs();
        for (int id = 1; id <= n; ++id) {
            rtdb::AnalogValue value;
            value.YCSIGNALID = id;
            value.REALVALUE = valueAt(id, t);
            value.STATUS = statusAt(id, t);
            value.CURRENTTIMETAG = nowMs;
            value.BREAKLIMIT = 0;
            rtdb.updateYcImage(value);
        }
        frontNs.push_back(steadyNs() - t0);
        /* 一个采样周期：采样，再写库。周期的起点是采样开始的时刻。 */
        const std::int64_t cycleStart = steadyNs();
        const qint64 cycleStartMs = realClock.elapsed();
        minute.tick();
        minuteTickNs.push_back(steadyNs() - cycleStart);
        t0 = steadyNs();
        second.tick();
        secondTickNs.push_back(steadyNs() - t0);
        const bool minuteDue = (t + 1) % kMinuteFlushSeconds == 0;
        const bool secondDue = (t + 1) % kSecondFlushSeconds == 0;
        t0 = steadyNs();
        if (options.wholeFlush) {
            if (minuteDue) {
                expect(minute.flush(&error), "minute flush: " + utf8(error));
            }
            if (secondDue) {
                expect(second.flush(&error), "second flush: " + utf8(error));
            }
        } else {
            if (minuteDue) {
                pacer.startMinuteRound();
            }
            if (secondDue) {
                pacer.startSecondRound();
            }
            pacer.writeUntil(realClock, cycleStartMs + options.tickMs);
            QString failure;
            expect(!pacer.takeFailure(&failure), "paced flush: " + utf8(failure));
        }
        const std::int64_t now = steadyNs();
        writeNs.push_back(now - t0);
        cycleNs.push_back(now - cycleStart);
        if (now - cycleStart > tickNs) {
            ++lateCycles;
            maxLateNs = std::max(maxLateNs, now - cycleStart - tickNs);
        }
        pendingCycles = minute.flushPending() ? pendingCycles + 1 : 0;
        maxPendingCycles = std::max(maxPendingCycles, pendingCycles);
    }
    const qint64 minuteRows = counting.minuteRows();
    const qint64 secondRows = counting.secondRows();
    std::vector<std::int64_t> batchNs = *counting.batchNs();
    nowMs = endMs;
    std::int64_t t0 = steadyNs();
    const bool flushed = minute.flush(&error) && second.flush(&error);
    const std::int64_t finalNs = steadyNs() - t0;
    expect(flushed, "final flush: " + utf8(error));
    const qint64 finalRows = counting.minuteRows() + counting.secondRows() - minuteRows - secondRows;
    const std::int64_t runNs = steadyNs() - runStart;

    std::printf("%-22s %s\n", "front.updateImage", percentiles(&frontNs).c_str());
    std::printf("%-22s %s\n", "minute.tick", percentiles(&minuteTickNs).c_str());
    std::printf("%-22s %s\n", "second.tick", percentiles(&secondTickNs).c_str());
    std::printf("%-22s minuteRows=%lld secondRows=%lld %s\n", "write.batch",
                static_cast<long long>(minuteRows), static_cast<long long>(secondRows),
                percentiles(&batchNs).c_str());
    std::printf("%-22s %s\n", "cycle.write", percentiles(&writeNs).c_str());
    std::printf("%-22s %s\n", "cycle.total", percentiles(&cycleNs).c_str());
    std::printf("%-22s late=%d of %d maxLate=%s minuteRoundMaxCycles=%d\n", "cycle.overrun",
                lateCycles, seconds, formatNs(maxLateNs).c_str(), maxPendingCycles);
    std::printf("%-22s rows=%lld %s\n", "final.flush", static_cast<long long>(finalRows),
                formatNs(finalNs).c_str());
    std::printf("%-22s %s for %d simulated seconds\n", "run.total", formatNs(runNs).c_str(),
                seconds);
    std::fflush(stdout);

    /* 准确性核对。 */
    t0 = steadyNs();
    HistoryQuery query(backend.get());
    const std::vector<qint64> minuteIds = sampleIds(n);
    for (std::size_t i = 0; i < minuteIds.size(); ++i) {
        checkMinute(&query, minuteIds[i], startMs, endMs, seconds, periodMs);
    }
    const std::vector<qint64> secondIds = sampleIds(m);
    for (std::size_t i = 0; i < secondIds.size(); ++i) {
        checkSecond(&query, secondIds[i], startMs, endMs, seconds);
    }
    if (!options.memory) {
        const qint64 days = segmentStartOf(kStoreMinute, endMs - 1) == segmentStartOf(kStoreMinute, startMs)
            ? 1
            : 2;
        const qint64 hours
            = (segmentStartOf(kStoreSecond, endMs - 1) - segmentStartOf(kStoreSecond, startMs))
                / 3600000
            + 1;
        const qint64 rows = countRows(&database);
        expect(rows == n * days + m * hours,
               "HTDAYSTORE_DATA rows " + std::to_string(rows) + ", expected "
                   + std::to_string(n * days + m * hours));
        std::printf("%-22s minutePoints=%zu secondPoints=%zu rows=%lld dbBytes=%lld %s\n",
                    "verify", minuteIds.size(), secondIds.size(), static_cast<long long>(rows),
                    static_cast<long long>(
                        QFileInfo(QDir(tempDir.path()).filePath(QStringLiteral("his.db"))).size()),
                    formatNs(steadyNs() - t0).c_str());
        database.close();
    } else {
        std::printf("%-22s minutePoints=%zu secondPoints=%zu %s\n", "verify", minuteIds.size(),
                    secondIds.size(), formatNs(steadyNs() - t0).c_str());
    }
    rtdb.close();
    return 0;
}

bool readInt(const core::Cli &cli, const char *name, int low, int *out) {
    if (!cli.has(name)) {
        return true;
    }
    char *end = nullptr;
    const std::string text = cli.value(name);
    const long value = std::strtol(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || value < low || value > 100000000L) {
        std::fprintf(stderr, "%s: --%s needs an integer >= %d\n", kProgramName, name, low);
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

} // namespace
} // namespace hisstore
} // namespace arp

int main(int argc, char *argv[]) {
    using arp::hisstore::kProgramName;
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgramName,
                       "用法：arp_hisstore_perf_check --driver <arp_db_sqlite> --schema "
                       "<01_schema.sql> [选项]\n"
                       "      arp_hisstore_perf_check --memory [选项]\n"
                       "历史存储性能基准：分钟级与秒级采样、写库的耗时，写完后核对查询结果。");
    cli.addOption("points", true, "遥测点数，每个点一个分钟级登记，缺省 2000；完整规模用 100000");
    cli.addOption("second-points", true, "秒级登记数（取前若干个点），缺省 50");
    cli.addOption("minutes", true, "模拟的分钟数，从 23:57 起，缺省 10");
    cli.addOption("period-min", true, "分钟级存储周期（分钟），须整除 1440，缺省 5");
    cli.addOption("tick-ms", true, "采样周期（真实毫秒），写库只用周期里剩下的时间，缺省 1000");
    cli.addOption("whole-flush", false, "按改前的做法：到了写库间隔一次写完");
    cli.addOption("memory", false, "用内存后端，不用 SQLite");
    cli.addOption("driver", true, "arp_db_sqlite 驱动路径");
    cli.addOption("schema", true, "SQLite 结构脚本 01_schema.sql");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    arp::hisstore::Options options;
    if (!arp::hisstore::readInt(cli, "points", 1, &options.points)
        || !arp::hisstore::readInt(cli, "second-points", 0, &options.secondPoints)
        || !arp::hisstore::readInt(cli, "minutes", 1, &options.minutes)
        || !arp::hisstore::readInt(cli, "period-min", 1, &options.periodMinutes)
        || !arp::hisstore::readInt(cli, "tick-ms", 1, &options.tickMs)) {
        return arp::core::kExitUsage;
    }
    options.memory = cli.has("memory");
    options.wholeFlush = cli.has("whole-flush");
    options.driver = QString::fromStdString(cli.value("driver"));
    options.schema = QString::fromStdString(cli.value("schema"));
    if (1440 % options.periodMinutes != 0) {
        std::fprintf(stderr, "%s: --period-min must divide 1440\n", kProgramName);
        return arp::core::kExitUsage;
    }
    if (!options.memory && (options.driver.isEmpty() || options.schema.isEmpty())) {
        std::fprintf(stderr, "%s: --driver and --schema are required unless --memory is given\n",
                     kProgramName);
        return arp::core::kExitUsage;
    }
    arp::hisstore::run(options);
    if (arp::hisstore::failures != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgramName, arp::hisstore::failures);
        return 1;
    }
    std::printf("%s: all checks passed\n", kProgramName);
    return 0;
}
