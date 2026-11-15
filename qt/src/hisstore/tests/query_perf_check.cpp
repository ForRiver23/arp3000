/*
 * arp_hisstore_query_perf_check：历史查询的性能实测，同时核对快路径与逐个查询的结果一致。返回 0 表示核对通过。
 *
 * 用法：arp_hisstore_query_perf_check --driver <arp_db_sqlite> --schema <01_schema.sql> [选项]
 *       arp_hisstore_query_perf_check --help | --version
 *
 * 在 QTemporaryDir 里的 SQLite 文件库（经 arp_db，与产品同一路径）写合成数据：
 *  - 分钟级登记 1..N（周期 1 分钟，一天一行），D 天；登记 1 是遥脉表底，中间有一次回零；
 *    每个登记有零星缺数时段。
 *  - 秒级登记 101..100+M（一小时一行），S 天，每隔 C 秒一个变化点。
 * 然后计时并核对：
 *  - 多登记一次读：逐个 rawRange 与一次 rawRanges，点逐个按位相同。
 *  - 按桶聚合：改前的做法（rawRanges 读全，每个桶再从头扫一遍 aggregatePoints）与 HistoryQuery::buckets
 *    逐段读、一遍累计，桶的时间加权部分按位相同；整点、零点、分钟桶各测一次；改前的做法只测
 *    一个登记的前 --old-days 天（缺省 31，全量要几分钟）。内存里的点按 1000 列分桶（曲线包络）也比一次。
 *  - 共用的历史登记清单：R 条登记（每个设备 8 个点，每个间隔 4 个设备，每个厂站 50 个间隔）读进来
 *    并建树的耗时，树上的点数等于登记数。
 *  - 工作线程：全部分钟级登记整个区间的整点桶，在界面线程里直接算（事件循环停顿 = 查询耗时）与交给
 *    QueryWorker（工作线程自己开连接）算，后者期间 10 毫秒的定时器的最长间隔就是界面最长停顿；
 *    两边结果按位相同。
 *  - 表底增量：先 rawRange 读全再在内存里算，与 HistoryQuery::energyDelta 逐段累计，增量与回零段相同，
 *    回零正好一次（登记 1 中间换表）。
 * 缺省是短模式（N=8、D=31、M=4、S=2、C=10，ctest 用）；完整规模如 --days 366 --second-days 31。
 */

#include "arp/hisstore/bucket_aggregate.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/energy_delta.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/query_worker.h"
#include "arp/hisstore/registration_list.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/scada/quality.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QList>
#include <QString>
#include <QTemporaryDir>
#include <QTime>
#include <QTimer>
#include <QVector>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace arp {
namespace hisstore {
namespace {

const char kProgramName[] = "arp_hisstore_query_perf_check";
const qint64 kMsPerMinute = 60000;
const qint64 kMsPerHour = 3600000;
const qint64 kSecondLinkBase = 100;
const qint64 kEnergyLink = 1;

int failures = 0;

struct Options {
    int links = 8;
    int days = 31;
    int secondLinks = 4;
    int secondDays = 2;
    int changeSeconds = 10;
    int oldDays = 31;
    int registrations = 2000;
    QString driver;
    QString schema;
};

void expect(bool condition, const QString &what) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "%s: %s\n", kProgramName, what.toUtf8().constData());
    }
}

void report(const QString &line) {
    std::printf("%s\n", line.toUtf8().constData());
    std::fflush(stdout);
}

qint64 dayStart(const QDate &first, int day) {
    return QDateTime(first.addDays(day), QTime(0, 0)).toMSecsSinceEpoch();
}

/* 合成数据的值：日周期的正弦加登记号，再加每分钟都变的抖动（最坏情况：每个时段都是变化点），k/8 精确表示。 */
double analogValue(qint64 linkId, qint64 timeMs) {
    const double phase = static_cast<double>(timeMs % 86400000) / 86400000.0;
    const quint64 jitter =
        (static_cast<quint64>(timeMs / kMsPerMinute + linkId) * 2654435761ULL) >> 7;
    return std::floor((100.0 + 10.0 * std::sin(6.283185307179586 * phase) + linkId) * 8.0) / 8.0
           + static_cast<double>(jitter % 16) / 8.0;
}

/* 表底：每分钟加 0.5，第 days/2 天 12 时换表回零。 */
double meterValue(qint64 startMs, qint64 resetMs, qint64 timeMs) {
    if (timeMs < resetMs) {
        return 5000.0 + static_cast<double>((timeMs - startMs) / kMsPerMinute) * 0.5;
    }
    return static_cast<double>((timeMs - resetMs) / kMsPerMinute) * 0.5;
}

Segment minuteSegment(qint64 linkId, qint64 startMs, qint64 firstMs, qint64 resetMs) {
    Segment segment;
    segment.linkId = linkId;
    segment.storeMode = kStoreMinute;
    segment.startMs = startMs;
    segment.periodMs = kMsPerMinute;
    segment.energy = linkId == kEnergyLink;
    for (int slot = 0; slot < 1440; ++slot) {
        const qint64 at = startMs + slot * kMsPerMinute;
        if ((slot + linkId * 7) % 997 < 3) {
            segment.points << HistoryPoint(at, CurveCodec::missingValue(),
                                           scada::quality::Invalid);
        } else if (segment.energy) {
            segment.points << HistoryPoint(at, meterValue(firstMs, resetMs, at), 0);
        } else {
            segment.points << HistoryPoint(at, analogValue(linkId, at), 0);
        }
    }
    return segment;
}

Segment secondSegment(qint64 linkId, qint64 startMs, int changeSeconds) {
    Segment segment;
    segment.linkId = linkId;
    segment.storeMode = kStoreSecond;
    segment.startMs = startMs;
    for (qint64 at = startMs; at < startMs + kMsPerHour; at += changeSeconds * 1000LL) {
        const qint64 quality = (at / 1000) % 3607 < 20 ? scada::quality::Invalid : 0;
        segment.points << HistoryPoint(at, analogValue(linkId, at) + (at / 1000 % 7) / 8.0,
                                       quality);
    }
    return segment;
}

bool writeData(const Options &options, HistoryBackend *backend, const QDate &first,
               QString *error) {
    const qint64 firstMs = dayStart(first, 0);
    const qint64 resetMs = dayStart(first, options.days / 2) + 12 * kMsPerHour;
    for (int day = 0; day < options.days; ++day) {
        QList<Segment> batch;
        for (int link = 1; link <= options.links; ++link) {
            batch << minuteSegment(link, dayStart(first, day), firstMs, resetMs);
        }
        if (!backend->writeSegments(batch, error)) {
            return false;
        }
    }
    for (int day = 0; day < options.secondDays; ++day) {
        QList<Segment> batch;
        for (int hour = 0; hour < 24; ++hour) {
            const qint64 start = dayStart(first, day) + hour * kMsPerHour;
            for (int link = 1; link <= options.secondLinks; ++link) {
                batch << secondSegment(kSecondLinkBase + link, start, options.changeSeconds);
            }
        }
        if (!backend->writeSegments(batch, error)) {
            return false;
        }
    }
    return true;
}

bool samePoints(const QList<HistoryPoint> &a, const QList<HistoryPoint> &b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (int i = 0; i < a.size(); ++i) {
        if (a.at(i).timeMs != b.at(i).timeMs || a.at(i).quality != b.at(i).quality
            || std::memcmp(&a.at(i).value, &b.at(i).value, sizeof(double)) != 0) {
            return false;
        }
    }
    return true;
}

/* 多登记一次读：逐个 rawRange 与一次 rawRanges 的耗时，结果逐点相同。 */
void benchMulti(HistoryQuery *query, const QList<SeriesKey> &keys, qint64 fromMs, qint64 toMs,
                const QString &label) {
    QString error;
    QElapsedTimer timer;
    timer.start();
    QList<QList<HistoryPoint> > single;
    qint64 points = 0;
    for (int i = 0; i < keys.size(); ++i) {
        QList<HistoryPoint> one;
        expect(query->rawRange(keys.at(i).linkId, keys.at(i).storeMode, fromMs, toMs, &one,
                               &error),
               QStringLiteral("rawRange 失败：%1").arg(error));
        points += one.size();
        single << one;
    }
    const qint64 singleMs = timer.elapsed();
    timer.restart();
    QList<QList<HistoryPoint> > multi;
    expect(query->rawRanges(keys, fromMs, toMs, &multi, &error),
           QStringLiteral("rawRanges 失败：%1").arg(error));
    const qint64 multiMs = timer.elapsed();
    bool same = multi.size() == single.size();
    for (int i = 0; same && i < single.size(); ++i) {
        same = samePoints(single.at(i), multi.at(i));
    }
    expect(same, QStringLiteral("%1：rawRanges 与逐个 rawRange 不一致").arg(label));
    report(QStringLiteral(
               "多登记读 %1：%2 个登记，%3 个点；逐个 rawRange %4 ms，一次 rawRanges %5 ms%6")
               .arg(label)
               .arg(keys.size())
               .arg(points)
               .arg(singleMs)
               .arg(multiMs)
               .arg(same ? QStringLiteral("，结果一致") : QStringLiteral("，结果不一致")));
}

/* 逐桶收下（按登记分开）。 */
class CollectBuckets : public BucketSink {
public:
    explicit CollectBuckets(int keys)
        : m_buckets(keys)
        , m_count(0)
    {
    }

    bool onBucket(int keyIndex, int, const BucketStats &bucket) override {
        m_buckets[keyIndex].append(bucket);
        ++m_count;
        return true;
    }

    QVector<QList<BucketStats> > m_buckets;
    qint64 m_count;
};

bool sameTimePart(const HistoryAggregate &a, const HistoryAggregate &b) {
    return a.hasValue == b.hasValue && a.validMs == b.validMs && a.invalidMs == b.invalidMs
           && (!a.hasValue
               || (std::memcmp(&a.avgValue, &b.avgValue, sizeof(double)) == 0
                   && a.maxValue == b.maxValue && a.minValue == b.minValue
                   && a.maxTimeMs == b.maxTimeMs && a.minTimeMs == b.minTimeMs));
}

/* 改前的做法：读全再逐桶从头扫，返回各桶的时间加权部分。 */
QList<HistoryAggregate> oldBuckets(HistoryQuery *query, const SeriesKey &key,
                                   const QList<qint64> &starts, qint64 toMs) {
    QList<QList<HistoryPoint> > raw;
    QString error;
    expect(query->rawRanges(QList<SeriesKey>() << key, starts.first(), toMs, &raw, &error),
           QStringLiteral("rawRanges 失败：%1").arg(error));
    QList<HistoryAggregate> out;
    for (int b = 0; b < starts.size() && !raw.isEmpty(); ++b) {
        const qint64 end = b + 1 < starts.size() ? starts.at(b + 1) : toMs;
        out << aggregatePoints(raw.first(), starts.at(b), end, nullptr);
    }
    return out;
}

/* 按桶聚合：改前（一个登记、最多 31 天）与逐段累计的耗时，再测全部登记、整个区间。 */
void benchBuckets(HistoryQuery *query, const QList<SeriesKey> &keys, qint64 fromMs, qint64 toMs,
                  BucketWidth width, int oldDays, const QString &label) {
    const qint64 oldTo = qMin(toMs, fromMs + oldDays * 86400000LL);
    const QList<qint64> oldStarts = bucketStarts(fromMs, oldTo, width);
    QElapsedTimer timer;
    timer.start();
    const QList<HistoryAggregate> old = oldBuckets(query, keys.first(), oldStarts, oldTo);
    const qint64 oldMs = timer.elapsed();
    QString error;
    timer.restart();
    QList<BucketStats> one;
    expect(query->buckets(keys.first().linkId, keys.first().storeMode, oldStarts, oldTo, &one,
                          nullptr, &error),
           QStringLiteral("buckets 失败：%1").arg(error));
    const qint64 oneMs = timer.elapsed();
    bool same = one.size() == old.size();
    for (int b = 0; same && b < one.size(); ++b) {
        same = sameTimePart(one.at(b).aggregate, old.at(b));
    }
    expect(same, QStringLiteral("%1：逐段累计的桶与改前的做法不一致").arg(label));
    timer.restart();
    const QList<qint64> starts = bucketStarts(fromMs, toMs, width);
    const qint64 startsMs = timer.elapsed();
    timer.restart();
    CollectBuckets sink(keys.size());
    QList<BucketStats> totals;
    expect(query->buckets(keys, starts, toMs, &sink, &totals, &error),
           QStringLiteral("buckets 失败：%1").arg(error));
    const qint64 allMs = timer.elapsed();
    report(QStringLiteral("按桶聚合 %1：一个登记 %2 天 %3 个桶，改前 %4 ms，逐段累计 %5 ms%6；"
                          "%7 个登记 %8 个桶（分桶起点 %9 ms）一次算 %10 ms")
               .arg(label)
               .arg((oldTo - fromMs) / 86400000)
               .arg(oldStarts.size())
               .arg(oldMs)
               .arg(oneMs)
               .arg(same ? QStringLiteral("，结果一致") : QStringLiteral("，结果不一致"))
               .arg(keys.size())
               .arg(sink.m_count)
               .arg(startsMs)
               .arg(allMs));
}

/* 内存里的点分 1000 列（曲线的包络）：改前每列从头扫，现在一遍。 */
void benchEnvelope(HistoryQuery *query, const SeriesKey &key, qint64 fromMs, qint64 toMs,
                   const QString &label) {
    QList<QList<HistoryPoint> > raw;
    QString error;
    expect(query->rawRanges(QList<SeriesKey>() << key, fromMs, toMs, &raw, &error),
           QStringLiteral("rawRanges 失败：%1").arg(error));
    const int columns = 1000;
    QList<qint64> starts;
    for (int c = 0; c < columns; ++c) {
        starts << fromMs + (toMs - fromMs) * c / columns;
    }
    QElapsedTimer timer;
    timer.start();
    QList<HistoryAggregate> old;
    for (int c = 0; c < columns; ++c) {
        old << aggregatePoints(raw.first(), starts.at(c), c + 1 < columns ? starts.at(c + 1) : toMs,
                               nullptr);
    }
    const qint64 oldMs = timer.elapsed();
    timer.restart();
    const QVector<BucketStats> now = aggregateBuckets(raw.first(), starts, toMs, nullptr);
    const qint64 nowMs = timer.elapsed();
    bool same = now.size() == old.size();
    for (int c = 0; same && c < now.size(); ++c) {
        same = sameTimePart(now.at(c).aggregate, old.at(c));
    }
    expect(same, QStringLiteral("%1：一遍分列与逐列扫不一致").arg(label));
    report(QStringLiteral("包络 %1：%2 个点分 %3 列，逐列从头扫 %4 ms，一遍 %5 ms%6")
               .arg(label)
               .arg(raw.first().size())
               .arg(columns)
               .arg(oldMs)
               .arg(nowMs)
               .arg(same ? QStringLiteral("，结果一致") : QStringLiteral("，结果不一致")));
}

/* 界面线程直接算与交给工作线程算：界面线程的最长停顿。 */
void benchWorker(db::Database *db, HistoryQuery *query, const QList<SeriesKey> &keys,
                 qint64 fromMs, qint64 toMs, const QString &label) {
    const QList<qint64> starts = bucketStarts(fromMs, toMs, BucketWidth::Hour);
    QString error;
    QElapsedTimer timer;
    timer.start();
    QList<BucketStats> direct;
    expect(query->buckets(keys, starts, toMs, nullptr, &direct, &error),
           QStringLiteral("界面线程里算失败：%1").arg(error));
    const qint64 directMs = timer.elapsed();

    QueryWorker worker;
    worker.useDatabase(db);
    std::shared_ptr<QList<BucketStats> > totals(new QList<BucketStats>);
    QEventLoop loop;
    QTimer tick;
    tick.setInterval(10);
    QElapsedTimer sinceTick;
    qint64 longest = 0;
    int ticks = 0;
    QObject::connect(&tick, &QTimer::timeout, &tick, [&]() {
        longest = qMax(longest, sinceTick.restart());
        ++ticks;
    });
    bool ok = false;
    QObject::connect(&worker, &QueryWorker::finished, &loop,
                     [&](quint64, bool done, const QString &reason) {
                         ok = done;
                         error = reason;
                         loop.quit();
                     });
    timer.restart();
    sinceTick.start();
    tick.start();
    worker.submit([totals, keys, starts, toMs](const QueryContext &context, QString *reason) {
        HistoryQuery background(context.backend());
        return background.buckets(keys, starts, toMs, nullptr, totals.get(), reason);
    });
    loop.exec();
    tick.stop();
    const qint64 workerMs = timer.elapsed();
    longest = qMax(longest, sinceTick.elapsed());
    bool same = ok && totals->size() == direct.size();
    for (int i = 0; same && i < direct.size(); ++i) {
        same = std::memcmp(&direct.at(i).aggregate.avgValue, &totals->at(i).aggregate.avgValue,
                           sizeof(double)) == 0
               && direct.at(i).aggregate.validMs == totals->at(i).aggregate.validMs;
    }
    expect(same, QStringLiteral("%1：工作线程算的与界面线程算的不一致：%2").arg(label, error));
    report(
        QStringLiteral("工作线程 %1：界面线程里直接算 %2 ms（界面停这么久）；交给工作线程 %3 ms，"
                       "期间界面定时器走了 %4 次，最长间隔 %5 ms%6")
            .arg(label)
            .arg(directMs)
            .arg(workerMs)
            .arg(ticks)
            .arg(longest)
            .arg(same ? QStringLiteral("，结果一致") : QStringLiteral("，结果不一致")));
}

/* 表底增量：读全再算与逐段累计的耗时，结果相同。 */
void benchEnergy(HistoryQuery *query, qint64 fromMs, qint64 toMs, const QString &label) {
    QString error;
    QElapsedTimer timer;
    timer.start();
    QList<HistoryPoint> points;
    expect(query->rawRange(kEnergyLink, kStoreMinute, fromMs, toMs + 1, &points, &error),
           QStringLiteral("rawRange 失败：%1").arg(error));
    const EnergyDelta inMemory = energyDelta(points, fromMs, toMs);
    const qint64 loadMs = timer.elapsed();
    timer.restart();
    EnergyDelta streamed;
    expect(query->energyDelta(kEnergyLink, kStoreMinute, fromMs, toMs, &streamed, &error),
           QStringLiteral("energyDelta 失败：%1").arg(error));
    const qint64 streamMs = timer.elapsed();
    const bool same = inMemory.hasBase == streamed.hasBase
                      && inMemory.resets.size() == streamed.resets.size()
                      && std::memcmp(&inMemory.delta, &streamed.delta, sizeof(double)) == 0;
    expect(same, QStringLiteral("%1：逐段累计与读全再算的表底增量不一致").arg(label));
    expect(streamed.resets.size() == 1, QStringLiteral("%1：回零应当正好一次，实际 %2 次")
                                            .arg(label)
                                            .arg(streamed.resets.size()));
    report(
        QStringLiteral(
            "表底增量 %1：读全再算 %2 ms（内存里 %3 个点），逐段累计 %4 ms；增量 %5，回零 %6 次%7")
            .arg(label)
            .arg(loadMs)
            .arg(points.size())
            .arg(streamMs)
            .arg(streamed.delta, 0, 'f', 1)
            .arg(streamed.resets.size())
            .arg(same ? QStringLiteral("，结果一致") : QStringLiteral("，结果不一致")));
}

/* 登记清单：成批写 R 条登记，再计时读进来、建树。 */
void benchRegistrations(db::Database *db, int count) {
    QString error;
    const bool transaction = db->supportsTransactions() && db->beginTransaction(&error);
    for (int i = 0; i < count; ++i) {
        QList<DbParam> params;
        params << DbParam::integerParam(100000 + i) << DbParam::integerParam(i % 2 == 0 ? 1 : 3)
               << DbParam::integerParam(i) << DbParam::text(QStringLiteral("点%1").arg(i))
               << DbParam::text(QStringLiteral("站%1").arg(i / 1600))
               << DbParam::text(QStringLiteral("间隔%1").arg(i / 32))
               << DbParam::text(QStringLiteral("设备%1").arg(i / 8));
        if (!db->execParams(QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, "
                                           "STOREMODE, STOREPERIOD, SITENAME, BAYNAME, EQUIPNAME) "
                                           "VALUES (?, ?, ?, ?, 1, 1, ?, ?, ?)"),
                            params, &error)) {
            expect(false, QStringLiteral("写登记失败：%1").arg(error));
            return;
        }
    }
    if (transaction) {
        expect(db->commitTransaction(&error), QStringLiteral("提交登记失败：%1").arg(error));
    }
    QElapsedTimer timer;
    timer.start();
    RegistrationList list;
    expect(list.load(db, &error), QStringLiteral("读登记失败：%1").arg(error));
    const qint64 loadMs = timer.elapsed();
    timer.restart();
    const QList<SiteGroup> tree = list.tree();
    const qint64 treeMs = timer.elapsed();
    int points = 0;
    for (int s = 0; s < tree.size(); ++s) {
        for (int b = 0; b < tree.at(s).bays.size(); ++b) {
            for (int e = 0; e < tree.at(s).bays.at(b).equipments.size(); ++e) {
                points += tree.at(s).bays.at(b).equipments.at(e).points.size();
            }
        }
    }
    expect(points == list.all().size() && list.all().size() == count,
           QStringLiteral("登记树上的点数 %1 不等于登记数 %2").arg(points).arg(count));
    report(QStringLiteral("登记清单：%1 条登记，读进来 %2 ms，建树 %3 ms（%4 个厂站）")
               .arg(list.all().size())
               .arg(loadMs)
               .arg(treeMs)
               .arg(tree.size()));
}

bool openDatabase(const Options &options, const QString &dir, db::Database *db, QString *error) {
    const QString iniPath = QDir(dir).filePath(QStringLiteral("db.ini"));
    QFile file(iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        *error = QStringLiteral("写不了 %1").arg(iniPath);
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
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::fprintf(stderr, "%s: 建不了临时目录\n", kProgramName);
        return 1;
    }
    db::Database db;
    QString error;
    if (!openDatabase(options, dir.path(), &db, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgramName, error.toUtf8().constData());
        return 1;
    }
    RelationalBackend backend(&db);
    const QDate first(2026, 1, 1);
    QElapsedTimer timer;
    timer.start();
    if (!writeData(options, &backend, first, &error)) {
        std::fprintf(stderr, "%s: 写数据失败：%s\n", kProgramName, error.toUtf8().constData());
        return 1;
    }
    report(QStringLiteral(
               "写数据：分钟级 %1 个登记 × %2 天，秒级 %3 个登记 × %4 天（每 %5 秒一个点），%6 ms")
               .arg(options.links)
               .arg(options.days)
               .arg(options.secondLinks)
               .arg(options.secondDays)
               .arg(options.changeSeconds)
               .arg(timer.elapsed()));

    benchRegistrations(&db, options.registrations);
    HistoryQuery query(&backend);
    const qint64 fromMs = dayStart(first, 0);
    QList<SeriesKey> minuteKeys;
    for (int link = 1; link <= options.links; ++link) {
        minuteKeys << SeriesKey(link, kStoreMinute);
    }
    QList<SeriesKey> secondKeys;
    for (int link = 1; link <= options.secondLinks; ++link) {
        secondKeys << SeriesKey(kSecondLinkBase + link, kStoreSecond);
    }
    benchMulti(&query, minuteKeys, fromMs, dayStart(first, options.days),
               QStringLiteral("分钟级 %1 天").arg(options.days));
    benchEnergy(&query, fromMs, dayStart(first, options.days),
                QStringLiteral("分钟级 %1 天").arg(options.days));
    const qint64 minuteTo = dayStart(first, options.days);
    benchBuckets(&query, minuteKeys, fromMs, minuteTo, BucketWidth::Hour, options.oldDays,
                 QStringLiteral("分钟级 %1 天整点桶").arg(options.days));
    benchBuckets(&query, minuteKeys, fromMs, minuteTo, BucketWidth::Day, options.oldDays,
                 QStringLiteral("分钟级 %1 天零点桶").arg(options.days));
    benchBuckets(&query, minuteKeys, fromMs, minuteTo, BucketWidth::Minute, options.oldDays,
                 QStringLiteral("分钟级 %1 天分钟桶").arg(options.days));
    benchEnvelope(&query, minuteKeys.at(1 % minuteKeys.size()), fromMs, minuteTo,
                  QStringLiteral("分钟级 %1 天").arg(options.days));
    benchWorker(&db, &query, minuteKeys, fromMs, minuteTo,
                QStringLiteral("分钟级 %1 天整点桶").arg(options.days));
    if (!secondKeys.isEmpty() && options.secondDays > 0) {
        benchMulti(&query, secondKeys, fromMs, dayStart(first, options.secondDays),
                   QStringLiteral("秒级 %1 天").arg(options.secondDays));
        benchBuckets(&query, secondKeys, fromMs, dayStart(first, options.secondDays),
                     BucketWidth::Hour, options.oldDays,
                     QStringLiteral("秒级 %1 天整点桶").arg(options.secondDays));
    }
    return failures == 0 ? 0 : 1;
}

bool readInt(const core::Cli &cli, const char *name, int low, int *out) {
    if (!cli.has(name)) {
        return true;
    }
    char *end = nullptr;
    const std::string text = cli.value(name);
    const long value = std::strtol(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || value < low || value > 100000L) {
        std::fprintf(stderr, "%s: --%s 要一个不小于 %d 的整数\n", kProgramName, name, low);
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
                       "用法：arp_hisstore_query_perf_check --driver <arp_db_sqlite> --schema "
                       "<01_schema.sql> [选项]\n"
                       "历史查询的性能实测：多登记一次读、表底增量、按桶聚合、登记清单，并核对与改"
                       "前做法的结果一致。");
    cli.addOption("links", true, "分钟级登记数，缺省 8");
    cli.addOption("days", true, "分钟级数据的天数，缺省 31");
    cli.addOption("second-links", true, "秒级登记数，缺省 4");
    cli.addOption("second-days", true, "秒级数据的天数，缺省 2");
    cli.addOption("change-s", true, "秒级数据几秒一个变化点，缺省 10");
    cli.addOption("old-days", true, "改前的做法测前几天，缺省 31");
    cli.addOption("registrations", true, "登记清单的条数，缺省 2000");
    cli.addOption("driver", true, "arp_db_sqlite 驱动路径");
    cli.addOption("schema", true, "SQLite 结构脚本 01_schema.sql");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    arp::hisstore::Options options;
    if (!arp::hisstore::readInt(cli, "links", 1, &options.links)
        || !arp::hisstore::readInt(cli, "days", 1, &options.days)
        || !arp::hisstore::readInt(cli, "second-links", 0, &options.secondLinks)
        || !arp::hisstore::readInt(cli, "second-days", 0, &options.secondDays)
        || !arp::hisstore::readInt(cli, "change-s", 1, &options.changeSeconds)
        || !arp::hisstore::readInt(cli, "old-days", 1, &options.oldDays)
        || !arp::hisstore::readInt(cli, "registrations", 0, &options.registrations)) {
        return arp::core::kExitUsage;
    }
    options.driver = QString::fromStdString(cli.value("driver"));
    options.schema = QString::fromStdString(cli.value("schema"));
    if (options.driver.isEmpty() || options.schema.isEmpty()) {
        std::fprintf(stderr, "%s: 要给 --driver 和 --schema\n", kProgramName);
        return arp::core::kExitUsage;
    }
    const int code = arp::hisstore::run(options);
    if (code != 0) {
        std::fprintf(stderr, "%s: %d 项核对没通过\n", kProgramName, arp::hisstore::failures);
        return code;
    }
    std::printf("%s: 全部核对通过\n", kProgramName);
    return 0;
}
