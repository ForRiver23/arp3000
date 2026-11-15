/*
 * arp_hisstore_worker_check：历史查询放到工作线程的自检。返回 0 表示通过。
 *
 * 用法：arp_hisstore_worker_check <arp_db_sqlite 驱动路径> <01_schema.sql>
 *       arp_hisstore_worker_check --help | --version
 *
 * 临时目录里的 SQLite 文件库，主线程经 arp_db 写 6 个分钟级登记 40 天的数据，然后核对：
 *  - 自己的连接：4 个 QueryWorker 同时在各自的线程里按主线程连接的配置开连接、跑按桶聚合和多登记读，
 *    主线程同时用自己的连接查；结果都与主线程算的按位相同（连接名按线程也不重名，否则会互相顶掉）。
 *    工作线程的连接不是主线程那条；工作线程退出、关掉连接后主线程的连接照常能用。
 *  - 界面不卡：查询在工作线程跑时，主线程的事件循环照常转（5 毫秒的定时器在查询期间走了多次），
 *    结果经 finished 信号回到主线程。
 *  - 只留最新的：正在跑的查询被新查询取代后 cancelled() 变真、分桶查询提前停下；还没开始的旧查询
 *    作废（不跑、不发 finished），wait 照样返回。
 *  - 没有接入数据库时报原因，不跑查询。
 */

#include "arp/hisstore/bucket_aggregate.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/query_worker.h"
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
#include <QThread>
#include <QTime>
#include <QTimer>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace arp {
namespace hisstore {
namespace {

const char kProgramName[] = "arp_hisstore_worker_check";
const qint64 kMsPerMinute = 60000;
const int kLinks = 6;
const int kDays = 40;

int failures = 0;
int checks = 0;

void expect(bool condition, const QString &what) {
    ++checks;
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "%s: %s\n", kProgramName, what.toUtf8().constData());
    }
}

qint64 dayStart(int day) {
    return QDateTime(QDate(2026, 3, 1).addDays(day), QTime(0, 0)).toMSecsSinceEpoch();
}

/* 每分钟都变的值（k/8，精确），零星缺数。 */
bool writeData(db::Database *db, QString *error) {
    RelationalBackend backend(db);
    for (int day = 0; day < kDays; ++day) {
        QList<Segment> batch;
        for (int link = 1; link <= kLinks; ++link) {
            Segment segment;
            segment.linkId = link;
            segment.storeMode = kStoreMinute;
            segment.startMs = dayStart(day);
            segment.periodMs = kMsPerMinute;
            for (int slot = 0; slot < 1440; ++slot) {
                const qint64 at = segment.startMs + slot * kMsPerMinute;
                if ((slot * 7 + link + day) % 409 == 0) {
                    segment.points << HistoryPoint(at, CurveCodec::missingValue(),
                                                   scada::quality::Invalid);
                } else {
                    const quint64 noise =
                        (static_cast<quint64>(at / kMsPerMinute) * 2654435761ULL) >> 9;
                    segment.points << HistoryPoint(
                        at, 100.0 + link + static_cast<double>(noise % 64) / 8.0, 0);
                }
            }
            batch << segment;
        }
        if (!backend.writeSegments(batch, error)) {
            return false;
        }
    }
    return true;
}

QList<SeriesKey> allKeys() {
    QList<SeriesKey> keys;
    for (int link = 1; link <= kLinks; ++link) {
        keys << SeriesKey(link, kStoreMinute);
    }
    return keys;
}

/* 一次查询的结果：各登记的整点桶和整个区间的统计，加两天的原始点。 */
struct Outcome {
    QList<QList<BucketStats> > buckets;
    QList<BucketStats> totals;
    QList<QList<HistoryPoint> > raw;
    bool ownConnection;
    int calls;

    Outcome() : ownConnection(false), calls(0) {}
};

class Collect : public BucketSink {
public:
    Collect(QList<QList<BucketStats> > *out, const QueryContext *context)
        : m_out(out), m_context(context), m_count(0) {}

    bool onBucket(int keyIndex, int, const BucketStats &bucket) override {
        while (m_out->size() <= keyIndex) {
            m_out->append(QList<BucketStats>());
        }
        (*m_out)[keyIndex].append(bucket);
        ++m_count;
        return m_context == nullptr || !m_context->cancelled();
    }

    int count() const { return m_count; }

private:
    QList<QList<BucketStats> > *m_out;
    const QueryContext *m_context;
    int m_count;
};

bool runQueries(HistoryBackend *backend, const QueryContext *context, Outcome *out,
                QString *error) {
    HistoryQuery query(backend);
    const QList<qint64> starts = bucketStarts(dayStart(0), dayStart(kDays), BucketWidth::Hour);
    Collect sink(&out->buckets, context);
    return query.buckets(allKeys(), starts, dayStart(kDays), &sink, &out->totals, error)
           && query.rawRanges(allKeys(), dayStart(3), dayStart(5), &out->raw, error);
}

bool bits(double a, double b) {
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

bool sameBucket(const BucketStats &a, const BucketStats &b) {
    return a.startMs == b.startMs && a.endMs == b.endMs
           && a.aggregate.hasValue == b.aggregate.hasValue
           && a.aggregate.validMs == b.aggregate.validMs
           && bits(a.aggregate.avgValue, b.aggregate.avgValue)
           && bits(a.aggregate.maxValue, b.aggregate.maxValue)
           && bits(a.aggregate.minValue, b.aggregate.minValue) && a.sampleCount == b.sampleCount
           && bits(a.integral, b.integral);
}

bool sameOutcome(const Outcome &a, const Outcome &b) {
    if (a.buckets.size() != b.buckets.size() || a.totals.size() != b.totals.size()
        || a.raw.size() != b.raw.size()) {
        return false;
    }
    for (int k = 0; k < a.buckets.size(); ++k) {
        if (a.buckets.at(k).size() != b.buckets.at(k).size()
            || !sameBucket(a.totals.at(k), b.totals.at(k))) {
            return false;
        }
        for (int i = 0; i < a.buckets.at(k).size(); ++i) {
            if (!sameBucket(a.buckets.at(k).at(i), b.buckets.at(k).at(i))) {
                return false;
            }
        }
    }
    for (int k = 0; k < a.raw.size(); ++k) {
        if (a.raw.at(k).size() != b.raw.at(k).size()) {
            return false;
        }
        for (int i = 0; i < a.raw.at(k).size(); ++i) {
            if (a.raw.at(k).at(i).timeMs != b.raw.at(k).at(i).timeMs
                || !bits(a.raw.at(k).at(i).value, b.raw.at(k).at(i).value)) {
                return false;
            }
        }
    }
    return true;
}

/* 4 个工作线程同时各开连接、各跑一遍，主线程同时用自己的连接查。 */
void checkOwnConnections(db::Database *db, const Outcome &expected) {
    std::vector<std::unique_ptr<QueryWorker> > workers;
    std::vector<std::shared_ptr<Outcome> > outcomes;
    QList<quint64> tickets;
    for (int i = 0; i < 4; ++i) {
        workers.push_back(std::unique_ptr<QueryWorker>(new QueryWorker));
        workers.back()->useDatabase(db);
        std::shared_ptr<Outcome> outcome(new Outcome);
        outcomes.push_back(outcome);
        tickets << workers.back()->submit([outcome, db](const QueryContext &context,
                                                        QString *error) {
            outcome->ownConnection = context.database() != nullptr && context.database() != db
                                     && context.database()->isOpen();
            return runQueries(context.backend(), &context, outcome.get(), error);
        });
    }
    Outcome mainThread;
    QString error;
    RelationalBackend backend(db);
    expect(runQueries(&backend, nullptr, &mainThread, &error),
           QStringLiteral("工作线程跑的时候主线程的连接查不了：%1").arg(error));
    for (int i = 0; i < 4; ++i) {
        expect(workers.at(i)->wait(tickets.at(i), 60000),
               QStringLiteral("工作线程 %1 一分钟没跑完").arg(i));
        expect(outcomes.at(i)->ownConnection,
               QStringLiteral("工作线程 %1 用的不是自己开的连接").arg(i));
        expect(sameOutcome(*outcomes.at(i), expected),
               QStringLiteral("工作线程 %1 的结果与主线程算的不一样").arg(i));
    }
    expect(sameOutcome(mainThread, expected), QStringLiteral("主线程同时查的结果不对"));
    workers.clear();
    Outcome after;
    expect(runQueries(&backend, nullptr, &after, &error) && sameOutcome(after, expected),
           QStringLiteral("工作线程关掉连接后主线程的连接不能用了：%1").arg(error));
}

/* 查询在工作线程跑时主线程的事件循环照常转，结果经 finished 回到主线程。 */
void checkResponsive(db::Database *db, const Outcome &expected) {
    QueryWorker worker;
    worker.useDatabase(db);
    std::shared_ptr<Outcome> outcome(new Outcome);
    QEventLoop loop;
    int ticks = 0;
    qint64 longestGap = 0;
    QElapsedTimer sinceTick;
    QTimer timer;
    timer.setInterval(5);
    QObject::connect(&timer, &QTimer::timeout, &timer, [&]() {
        longestGap = qMax(longestGap, sinceTick.restart());
        ++ticks;
    });
    bool finished = false;
    bool finishedOk = false;
    QThread *finishedOn = nullptr;
    quint64 ticket = 0;
    QObject::connect(&worker, &QueryWorker::finished, &worker,
                     [&](quint64 done, bool ok, const QString &) {
                         if (done == ticket) {
                             finished = true;
                             finishedOk = ok;
                             finishedOn = QThread::currentThread();
                             loop.quit();
                         }
                     });
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    guard.start(120000);
    QElapsedTimer elapsed;
    elapsed.start();
    sinceTick.start();
    timer.start();
    ticket = worker.submit([outcome](const QueryContext &context, QString *error) {
        /* 跑三遍，让查询比定时器周期长得多。 */
        for (int i = 0; i < 3; ++i) {
            *outcome = Outcome();
            if (!runQueries(context.backend(), &context, outcome.get(), error)) {
                return false;
            }
        }
        return true;
    });
    loop.exec();
    timer.stop();
    const qint64 queryMs = elapsed.elapsed();
    expect(finished && finishedOk && finishedOn == QCoreApplication::instance()->thread(),
           QStringLiteral("finished 没有在主线程收到或查询失败"));
    expect(sameOutcome(*outcome, expected), QStringLiteral("后台查询的结果不对"));
    expect(ticks >= 3,
           QStringLiteral("查询 %1 毫秒期间主线程的定时器只走了 %2 次").arg(queryMs).arg(ticks));
    std::printf("%s: 后台查询 %lld 毫秒，期间主线程定时器走了 %d 次，最长间隔 %lld 毫秒\n",
                kProgramName, static_cast<long long>(queryMs), ticks,
                static_cast<long long>(longestGap));
}

/* 只留最新的：正在跑的被取代后停下，还没开始的作废。 */
void checkLatestWins(db::Database *db) {
    QueryWorker worker;
    worker.useDatabase(db);
    QList<quint64> finishedTickets;
    QObject::connect(&worker, &QueryWorker::finished, &worker,
                     [&](quint64 done, bool, const QString &) { finishedTickets << done; });
    std::atomic<bool> firstRunning(false);
    std::atomic<bool> release(false);
    std::atomic<int> secondRuns(0);
    std::shared_ptr<int> stoppedAfter(new int(-1));
    const quint64 first = worker.submit([&](const QueryContext &context, QString *error) {
        firstRunning = true;
        while (!release) {
            QThread::msleep(1);
        }
        /* 已经被取代：分桶查询交第一个桶后就停下。 */
        QList<QList<BucketStats> > buckets;
        Collect sink(&buckets, &context);
        HistoryQuery query(context.backend());
        const bool ok = query.buckets(allKeys(),
                                      bucketStarts(dayStart(0), dayStart(kDays), BucketWidth::Hour),
                                      dayStart(kDays), &sink, nullptr, error);
        *stoppedAfter = sink.count();
        return ok;
    });
    while (!firstRunning) {
        QThread::msleep(1);
    }
    const quint64 second = worker.submit([&](const QueryContext &, QString *) {
        ++secondRuns;
        return true;
    });
    const quint64 third = worker.submit([](const QueryContext &, QString *) { return true; });
    expect(worker.wait(second, 1000), QStringLiteral("作废的查询 wait 没有返回"));
    release = true;
    expect(worker.wait(first, 60000) && worker.wait(third, 60000),
           QStringLiteral("被取代的查询或最新的查询没有跑完"));
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    expect(secondRuns == 0, QStringLiteral("作废的查询还是跑了"));
    expect(*stoppedAfter >= 1 && *stoppedAfter <= kLinks,
           QStringLiteral("被取代的分桶查询没有马上停下（交了 %1 个桶）").arg(*stoppedAfter));
    expect(finishedTickets == (QList<quint64>() << first << third),
           QStringLiteral("finished 的次序不对（应当是被取代的和最新的，没有作废的）"));
    expect(!worker.isBusy(), QStringLiteral("都跑完了还说忙"));
}

void checkNoSource() {
    QueryWorker worker;
    worker.useDatabase(nullptr);
    expect(!worker.hasSource(), QStringLiteral("没有接入数据库时说有来源"));
    QString reason;
    bool ran = false;
    bool gotOk = true;
    QObject::connect(&worker, &QueryWorker::finished, &worker,
                     [&](quint64, bool ok, const QString &error) {
        gotOk = ok;
        reason = error;
    });
    const quint64 ticket = worker.submit([&](const QueryContext &, QString *) {
        ran = true;
        return true;
    });
    expect(worker.wait(ticket, 10000), QStringLiteral("没有来源的查询没有结束"));
    bool lastOk = true;
    QString lastError;
    expect(worker.lastResult(ticket, &lastOk, &lastError) && !lastOk
               && lastError.contains(QStringLiteral("没有接入数据库")),
           QStringLiteral("wait 之后同步取不到结果"));
    QCoreApplication::processEvents();
    expect(!ran && !gotOk && reason.contains(QStringLiteral("没有接入数据库")),
           QStringLiteral("没有接入数据库时没有报原因或还是跑了：%1").arg(reason));
}

bool openDatabase(const QString &driver, const QString &schema, const QString &dir,
                  db::Database *db, QString *error) {
    const QString iniPath = QDir(dir).filePath(QStringLiteral("db.ini"));
    QFile file(iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        *error = QStringLiteral("写不了 %1").arg(iniPath);
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, QDir(dir).filePath(QStringLiteral("worker.db")))
                   .toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(iniPath, error) && db->open(error)
           && db->execScript(schema, &statements, error);
}

int run(const QString &driver, const QString &schema) {
    QTemporaryDir dir;
    db::Database db;
    QString error;
    if (!dir.isValid() || !openDatabase(driver, schema, dir.path(), &db, &error)
        || !writeData(&db, &error)) {
        std::fprintf(stderr, "%s: 建临时库失败：%s\n", kProgramName, error.toUtf8().constData());
        return 1;
    }
    Outcome expected;
    RelationalBackend backend(&db);
    if (!runQueries(&backend, nullptr, &expected, &error)) {
        std::fprintf(stderr, "%s: 主线程查询失败：%s\n", kProgramName, error.toUtf8().constData());
        return 1;
    }
    checkOwnConnections(&db, expected);
    checkResponsive(&db, expected);
    checkLatestWins(&db);
    checkNoSource();
    db.close();
    if (failures > 0) {
        std::fprintf(stderr, "%s: %d 项没通过，共 %d 项\n", kProgramName, failures, checks);
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgramName, checks);
    return 0;
}

} // namespace
} // namespace hisstore
} // namespace arp

int main(int argc, char *argv[]) {
    using arp::hisstore::kProgramName;
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgramName,
                       "用法：arp_hisstore_worker_check <arp_db_sqlite 驱动路径> <01_schema.sql>\n"
                       "历史查询放到工作线程的自检：各线程自己的连接、界面不卡、只留最新的查询。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要两个参数：驱动路径和建库脚本，用 --help 查看用法\n",
                     kProgramName);
        return arp::core::kExitUsage;
    }
    const QStringList args = QCoreApplication::arguments();
    return arp::hisstore::run(args.at(args.size() - 2), args.at(args.size() - 1));
}
