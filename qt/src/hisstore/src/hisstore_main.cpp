// arp_hisstore：历史存储进程，对应 NS3000 的 hisdatatodbserver。
// 从实时库附着，按 HTDAYSTORE 的登记采样遥测：STOREMODE=1 分钟级，STOREMODE=2 秒级。
// 结果经关系库后端写入 HTDAYSTORE_DATA。每天清理一次过期段。
// 采样按固定周期（--tick-ms）进行，写库分摊到两次采样之间的空闲时间（FlushPacer），一轮写库再大也不停采样。
// 收到 SIGINT、SIGTERM（Windows 上还有 CTRL_BREAK 转成的 SIGBREAK），或 --run-for-ms 到时，
// 先写完内存里的数据再退出。
// --clock-start-ms 和 --clock-scale 只给自检用，产品运行时不要给。

#include "arp/config/config_loader.h"
#include "arp/hisstore/clock.h"
#include "arp/hisstore/flush_pacer.h"
#include "arp/hisstore/recorder.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/history_store_config.h"
#include "arp/hisstore/second_recorder.h"
#include "arp/hisstore/store_units.h"
#include "arp/operate/config_watch.h"
#include "arp/rtdb/rtdb_mng.h"

#include "arp/db/database.h"

#include "arp/core/build_info.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QStringList>
#include <QThread>

#include <csignal>
#include <memory>
#include <cstdio>
#include <string>

namespace arp {
namespace hisstore {

namespace {

const char kProgramName[] = "arp_hisstore";

const int kExitOk = 0;
const int kExitUsage = 1;
const int kExitAttach = 2;
const int kExitDatabase = 3;
const int kExitConfig = 4;
const int kExitFlush = 5;

const qint64 kMsPerDay = 86400000;

volatile std::sig_atomic_t g_stopRequested = 0;

// 退出请求（arp/core/stop_signal.h）：SIGINT、SIGTERM，Windows 上 arp_launcher 停进程发的
// CTRL_BREAK_EVENT 等控制台事件。
void requestStop() {
    g_stopRequested = 1;
}

struct Options {
    std::string instance;
    QString dbConfig;
    /* 历史数据存放位置的配置（history.ini）；空时取 --db-config 同一目录的 history.ini，没有就是关系库。 */
    QString historyConfig;
    int tickMs;
    int flushMs;
    int secondFlushMs;
    double secondDeadband;
    int secondRetentionDays;
    int minuteRetentionDays;
    qlonglong runForMs;
    bool accelerated;
    qint64 clockStartMs;
    double clockScale;
    int attachTimeoutMs;
    bool redundant;

    Options()
        : tickMs(1000)
        , flushMs(60000)
        , secondFlushMs(5000)
        , secondDeadband(0.0)
        , secondRetentionDays(1095)
        , minuteRetentionDays(0)
        , runForMs(0)
        , accelerated(false)
        , clockStartMs(0)
        , clockScale(1.0)
        , attachTimeoutMs(10000)
        , redundant(false)
    {
    }
};

void printLine(FILE *stream, const QString &text) {
    std::fprintf(stream, "%s\n", text.toUtf8().constData());
}

void logWarning(const QString &text) {
    printLine(stderr, QStringLiteral("%1: %2").arg(QString::fromLatin1(kProgramName), text));
}

void printUsage() {
    printLine(
        stdout,
        QStringLiteral("用法: arp_hisstore --instance <实例名> --db-config <ini> [选项]\n"
                       "选项:\n"
                       "  --history-config <ini>      历史数据存放位置（关系库或 ClickHouse），缺省取\n"
                       "                              --db-config 同一目录的 history.ini，没有就存关系库\n"
                       "  --tick-ms <n>               采样间隔，真实毫秒，缺省 1000\n"
                       "  --flush-ms <n>              分钟级写库间隔，真实毫秒，缺省 60000\n"
                       "  --second-flush-ms <n>       秒级写库间隔，真实毫秒，缺省 5000\n"
                       "  --second-deadband <x>       秒级死区，缺省 0（无损）\n"
                       "  --second-retention-days <n> 秒级保留天数，缺省 1095，0 表示不清理\n"
                       "  --minute-retention-days <n> 分钟级保留天数，缺省 0（不清理）\n"
                       "  --run-for-ms <n>            运行 n 毫秒后退出，0 表示直到收到退出信号\n"
                       "  --attach-timeout-ms <n>     等实时库宿主的时间，缺省 10000\n"
                       "  --redundant                 双机冗余模式：备机暂停写库与清理，升主后恢复当天数据并接管写入\n"
                       "  --clock-start-ms <n>        仅自检：虚拟时间起点（Unix 毫秒）\n"
                       "  --clock-scale <x>           仅自检：虚拟时间倍率，缺省 1\n"
                       "  --help                      显示本帮助\n"
                       "  -v, --version               显示版本、提交号和编译时间\n"));
}

bool parseLong(const QString &text, qlonglong min, qlonglong *out) {
    bool ok = false;
    const qlonglong value = text.toLongLong(&ok);
    if (!ok || value < min) {
        return false;
    }
    *out = value;
    return true;
}

/* 返回 kExitOk 表示解析成功；--help、--version 也返回 kExitOk，并把 *exitNow 置真。 */
int parseOptions(const QStringList &args, Options *options, bool *exitNow) {
    *exitNow = false;
    for (int i = 1; i < args.size(); ++i) {
        const QString token = args.at(i);
        if (token == QLatin1String("--help")) {
            printUsage();
            *exitNow = true;
            return kExitOk;
        }
        if (token == QLatin1String("--version") || token == QLatin1String("-v")) {
            printLine(stdout,
                      QString::fromStdString(arp::core::versionText("arp_hisstore")).trimmed());
            *exitNow = true;
            return kExitOk;
        }
        if (token == QLatin1String("--redundant")) {
            options->redundant = true;
            continue;
        }
        QString name = token;
        QString value;
        const int eq = token.indexOf(QLatin1Char('='));
        if (eq >= 0) {
            name = token.left(eq);
            value = token.mid(eq + 1);
        } else if (i + 1 < args.size()) {
            value = args.at(++i);
        } else {
            logWarning(QStringLiteral("选项 %1 缺少参数，用 --help 查看用法").arg(name));
            return kExitUsage;
        }
        qlonglong number = 0;
        if (name == QLatin1String("--instance")) {
            options->instance = value.toStdString();
        } else if (name == QLatin1String("--db-config")) {
            options->dbConfig = value;
        } else if (name == QLatin1String("--history-config")) {
            options->historyConfig = value;
        } else if (name == QLatin1String("--tick-ms")) {
            if (!parseLong(value, 1, &number)) return kExitUsage;
            options->tickMs = static_cast<int>(number);
        } else if (name == QLatin1String("--flush-ms")) {
            if (!parseLong(value, 1, &number)) return kExitUsage;
            options->flushMs = static_cast<int>(number);
        } else if (name == QLatin1String("--second-flush-ms")) {
            if (!parseLong(value, 1, &number)) return kExitUsage;
            options->secondFlushMs = static_cast<int>(number);
        } else if (name == QLatin1String("--second-deadband")) {
            bool ok = false;
            const double deadband = value.toDouble(&ok);
            if (!ok || deadband < 0.0) return kExitUsage;
            options->secondDeadband = deadband;
        } else if (name == QLatin1String("--second-retention-days")) {
            if (!parseLong(value, 0, &number)) return kExitUsage;
            options->secondRetentionDays = static_cast<int>(number);
        } else if (name == QLatin1String("--minute-retention-days")) {
            if (!parseLong(value, 0, &number)) return kExitUsage;
            options->minuteRetentionDays = static_cast<int>(number);
        } else if (name == QLatin1String("--run-for-ms")) {
            if (!parseLong(value, 0, &number)) return kExitUsage;
            options->runForMs = number;
        } else if (name == QLatin1String("--attach-timeout-ms")) {
            if (!parseLong(value, 0, &number)) return kExitUsage;
            options->attachTimeoutMs = static_cast<int>(number);
        } else if (name == QLatin1String("--clock-start-ms")) {
            if (!parseLong(value, 1, &number)) return kExitUsage;
            options->clockStartMs = number;
            options->accelerated = true;
        } else if (name == QLatin1String("--clock-scale")) {
            bool ok = false;
            const double scale = value.toDouble(&ok);
            if (!ok || scale <= 0.0) return kExitUsage;
            options->clockScale = scale;
        } else {
            logWarning(QStringLiteral("无法识别的选项 %1，用 --help 查看用法").arg(name));
            return kExitUsage;
        }
    }
    return kExitOk;
}

/* 等实时库宿主建好段。只有段不存在时才重试，其他错误直接失败。 */
arp::rtdb::WriteStatus attachWithRetry(const Options &options) {
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    QElapsedTimer waited;
    waited.start();
    arp::rtdb::WriteStatus status = rtdb.attachShared(options.instance);
    while (status == arp::rtdb::kNoSegment && waited.elapsed() < options.attachTimeoutMs
           && !g_stopRequested) {
        QThread::msleep(100);
        status = rtdb.attachShared(options.instance);
    }
    return status;
}

/* 按 STOREMODE 分派登记：周期经 storePeriodMs 换算。SIGTYPE 3（遥脉）还没有进实时库。 */
void addPoints(const QList<config::ConfigRow<arp::acquire::HTDAYSTORE>> &rows, Recorder *minute,
               SecondRecorder *second) {
    for (int i = 0; i < rows.size(); ++i) {
        const arp::acquire::HTDAYSTORE &row = rows.at(i).row;
        if (row.SIGTYPE != 1 && row.SIGTYPE != 3) {
            logWarning(QStringLiteral("跳过 HTDAYSTORE.ID=%1：SIGTYPE=%2 不是遥测或遥脉")
                           .arg(row.ID)
                           .arg(row.SIGTYPE));
            continue;
        }
        const qint64 periodMs = storePeriodMs(static_cast<int>(row.STOREMODE), row.STOREPERIOD);
        if (periodMs == 0) {
            logWarning(QStringLiteral("跳过 HTDAYSTORE.ID=%1：STOREMODE=%2 的周期 %3 不合法")
                           .arg(row.ID)
                           .arg(row.STOREMODE)
                           .arg(row.STOREPERIOD));
            continue;
        }
        StorePoint point;
        point.linkId = row.ID;
        point.sigType = row.SIGTYPE;
        point.sigId = row.SIGID;
        point.periodMs = periodMs;
        QString error;
        bool added = false;
        if (row.STOREMODE == kStoreMinute) {
            added = minute->addPoint(point, &error);
        } else if (row.STOREMODE == kStoreSecond) {
            added = second->addPoint(point, &error);
        } else {
            logWarning(QStringLiteral("跳过 HTDAYSTORE.ID=%1：STOREMODE=%2 不存储")
                           .arg(row.ID)
                           .arg(row.STOREMODE));
            continue;
        }
        if (!added) {
            logWarning(QStringLiteral("跳过 HTDAYSTORE.ID=%1：%2").arg(row.ID).arg(error));
        }
    }
}

/* 清理过期段：秒级按 --second-retention-days，分钟级按 --minute-retention-days，0 表示不清理。 */
void purgeExpired(HistoryBackend *backend, qint64 nowMs, const Options &options) {
    if (options.secondRetentionDays > 0) {
        qint64 deleted = 0;
        QString error;
        const qint64 cutoff = nowMs - static_cast<qint64>(options.secondRetentionDays) * kMsPerDay;
        if (!backend->purgeBefore(kStoreSecond, cutoff, &deleted, &error)) {
            logWarning(QStringLiteral("清理秒级段失败: %1").arg(error));
        } else if (deleted > 0) {
            printLine(stdout, QStringLiteral("purged second rows=%1").arg(deleted));
        }
    }
    if (options.minuteRetentionDays > 0) {
        qint64 deleted = 0;
        QString error;
        const qint64 cutoff = nowMs - static_cast<qint64>(options.minuteRetentionDays) * kMsPerDay;
        if (!backend->purgeBefore(kStoreMinute, cutoff, &deleted, &error)) {
            logWarning(QStringLiteral("清理分钟级段失败: %1").arg(error));
        } else if (deleted > 0) {
            printLine(stdout, QStringLiteral("purged minute rows=%1").arg(deleted));
        }
    }
}

bool isStandbyRole(const Options &options, const arp::rtdb::RtdbMng &rtdb) {
    if (!options.redundant && !rtdb.redundantMode()) {
        return false;
    }
    return rtdb.effectiveNodeRole(arp::rtdb::RtdbMng::monotonicNowMs())
        != arp::rtdb::NodeRoleMaster;
}

// 历史存储进程关心的配置表：日存储登记、系统参数与相关点表。在线修改这些表时动态热重载登记。
QStringList hisstoreConfigTables() {
    QStringList tables;
    tables << QStringLiteral("HTDAYSTORE")
           << QStringLiteral("SYSINFOTABLE")
           << QStringLiteral("RTANALOG")
           << QStringLiteral("RTDIGITAL")
           << QStringLiteral("RTPOWER");
    return tables;
}

int runHisstore(const Options &options) {
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    const arp::rtdb::WriteStatus attached = attachWithRetry(options);
    if (attached != arp::rtdb::kOk) {
        logWarning(QStringLiteral("附着实时库失败 instance=%1 status=%2")
                       .arg(QString::fromStdString(options.instance))
                       .arg(static_cast<int>(attached)));
        return kExitAttach;
    }

    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(options.dbConfig, &error) || !db.open(&error)) {
        logWarning(QStringLiteral("数据库不可用: %1").arg(error));
        rtdb.close();
        return kExitDatabase;
    }

    operate::ConfigWatch configWatch(hisstoreConfigTables());
    const arp::rtdb::ConfigStamp initialStamp = rtdb.configStamp();
    qint64 initialVersion = 0;
    QString versionErr;
    if (!operate::readConfigVersion(&db, &initialVersion, &versionErr)) {
        initialVersion = initialStamp.generation != 0 ? initialStamp.version : -1;
    }

    config::ConfigLoader loader;
    QList<config::ConfigRow<arp::acquire::HTDAYSTORE>> rows;
    if (!loader.loadDayStores(db, &rows, &error)) {
        logWarning(QStringLiteral("读取历史存储登记失败: %1").arg(error));
        db.close();
        rtdb.close();
        return kExitConfig;
    }
    configWatch.markLoaded(initialStamp.generation, initialVersion);

    /* 历史数据存在哪里：关系库（与配置库同一个库）或 ClickHouse，见 history_store_config.h。 */
    HistoryStoreConfig store;
    const bool storeLoaded = options.historyConfig.isEmpty()
        ? loadHistoryStoreBeside(options.dbConfig, &store, &error)
        : loadHistoryStoreConfig(options.historyConfig, &store, &error);
    std::unique_ptr<HistoryBackend> backendHolder =
        storeLoaded ? createHistoryBackend(store, &db, &error) : std::unique_ptr<HistoryBackend>();
    if (!backendHolder) {
        logWarning(QStringLiteral("历史数据的存放位置不可用: %1").arg(error));
        db.close();
        rtdb.close();
        return kExitConfig;
    }
    HistoryBackend &backend = *backendHolder;
    if (store.kind == HistoryStoreConfig::Kind::ClickHouse && !backend.reconnect(&error)) {
        /* 连不上不退出：写库失败时按原来的办法留在内存里重试。 */
        logWarning(QStringLiteral("ClickHouse 暂时连不上，写库会重试: %1").arg(error));
    }
    const Clock clock = options.accelerated
        ? Clock::accelerated(options.clockStartMs, options.clockScale)
        : Clock::wall();
    std::unique_ptr<Recorder> minute(new Recorder(clock, &rtdb, &backend));
    std::unique_ptr<SecondRecorder> second(
        new SecondRecorder(clock, &rtdb, &backend, options.secondDeadband));
    addPoints(rows, minute.get(), second.get());
    /* 就绪约定：附着、连库、登记都完成后，打印一行 ARP_READY 并刷新（见 qt/src/launcher/README.md）。 */
    printLine(stdout, QStringLiteral("ARP_READY"));
    std::fflush(stdout);
    if (minute->pointCount() + second->pointCount() == 0) {
        logWarning(QStringLiteral("没有可存储的点，仍按时运行，直到退出"));
    }
    bool standby = isStandbyRole(options, rtdb);
    if (!standby) {
        if (!minute->restoreToday(&error)) {
            logWarning(QStringLiteral("读回分钟级当天数据失败，当天从空开始: %1").arg(error));
        }
        if (!second->restoreCurrentHour(&error)) {
            logWarning(QStringLiteral("读回秒级当前小时失败，当前小时从空开始: %1").arg(error));
        }
    }

    qint64 purgedDay = DayRecord::dayStartOf(clock.nowMs());
    if (!standby) {
        purgeExpired(&backend, clock.nowMs(), options);
    }

    QElapsedTimer runTimer;
    runTimer.start();
    QElapsedTimer flushTimer;
    flushTimer.start();
    QElapsedTimer secondFlushTimer;
    secondFlushTimer.start();
    std::unique_ptr<FlushPacer> pacer(new FlushPacer(minute.get(), second.get()));
    qint64 nextTickMs = runTimer.elapsed();
    while (!g_stopRequested) {
        if (options.runForMs > 0 && runTimer.elapsed() >= options.runForMs) {
            break;
        }
        const bool nowStandby = isStandbyRole(options, rtdb);
        if (nowStandby && !standby) {
            // 由主降备前先把本机当主期间内存里未落盘的分钟/秒级数据刷入库，
            // 避免再次升主调用 restoreToday/restoreCurrentHour 时被旧库数据覆盖而永久丢失。
            QString minErr;
            QString secErr;
            const bool minOk = minute->flush(&minErr);
            const bool secOk = second->flush(&secErr);
            if (!minOk) {
                logWarning(QStringLiteral("降备前分钟级落盘失败: %1").arg(minErr));
            }
            if (!secOk) {
                logWarning(QStringLiteral("降备前秒级落盘失败: %1").arg(secErr));
            }
            minute->clearCache();
            second->clearCache();
            pacer.reset(new FlushPacer(minute.get(), second.get()));
            printLine(stdout, QStringLiteral("arp_hisstore role=standby"));
            std::fflush(stdout);
            standby = true;
        }

        const arp::rtdb::ConfigStamp stamp = rtdb.configStamp();
        if (configWatch.changed(stamp.generation)) {
            QString why;
            QString watchErr;
            if (configWatch.needsReload(stamp.generation, stamp.version, &db, &why, &watchErr)) {
                QList<config::ConfigRow<arp::acquire::HTDAYSTORE>> newRows;
                QString loadErr;
                if (!loader.loadDayStores(db, &newRows, &loadErr)) {
                    logWarning(
                        QStringLiteral("重读历史存储登记失败，保留现行配置稍后重试: %1").arg(loadErr));
                } else {
                    bool flushOk = true;
                    if (!nowStandby && !standby) {
                        QString minErr;
                        QString secErr;
                        const bool minFlushed = minute->flush(&minErr);
                        const bool secFlushed = second->flush(&secErr);
                        if (!minFlushed) {
                            logWarning(
                                QStringLiteral("重载前分钟级落盘失败，暂缓切换配置: %1").arg(minErr));
                            flushOk = false;
                        }
                        if (!secFlushed) {
                            logWarning(
                                QStringLiteral("重载前秒级落盘失败，暂缓切换配置: %1").arg(secErr));
                            flushOk = false;
                        }
                    }
                    if (flushOk) {
                        std::unique_ptr<Recorder> nextMinute(new Recorder(clock, &rtdb, &backend));
                        std::unique_ptr<SecondRecorder> nextSecond(
                            new SecondRecorder(clock, &rtdb, &backend, options.secondDeadband));
                        addPoints(newRows, nextMinute.get(), nextSecond.get());
                        if (!nowStandby && !standby) {
                            QString restoreErr;
                            if (!nextMinute->restoreToday(&restoreErr)) {
                                logWarning(QStringLiteral("重载后读回分钟级当天数据失败: %1")
                                               .arg(restoreErr));
                            }
                            if (!nextSecond->restoreCurrentHour(&restoreErr)) {
                                logWarning(QStringLiteral("重载后读回秒级当前小时失败: %1")
                                               .arg(restoreErr));
                            }
                        }
                        minute = std::move(nextMinute);
                        second = std::move(nextSecond);
                        pacer.reset(new FlushPacer(minute.get(), second.get()));
                        configWatch.reloaded(stamp.generation, stamp.version);
                        printLine(stdout,
                                  QStringLiteral("arp_hisstore reloaded points=%1 (%2)")
                                      .arg(minute->pointCount() + second->pointCount())
                                      .arg(why));
                        std::fflush(stdout);
                    }
                }
            } else if (!watchErr.isEmpty()) {
                logWarning(QStringLiteral("读取配置变更明细失败: %1").arg(watchErr));
            }
        }

        if (nowStandby) {
            const int sleepMs = options.tickMs < 200 ? options.tickMs : 200;
            QThread::msleep(static_cast<unsigned long>(sleepMs));
            nextTickMs = runTimer.elapsed();
            continue;
        }
        if (standby) {
            printLine(stdout, QStringLiteral("arp_hisstore role=master"));
            std::fflush(stdout);
            standby = false;
            QString restoreErr;
            if (!minute->restoreToday(&restoreErr)) {
                logWarning(QStringLiteral("升主后读回分钟级当天数据失败: %1").arg(restoreErr));
            }
            if (!second->restoreCurrentHour(&restoreErr)) {
                logWarning(QStringLiteral("升主后读回秒级当前小时失败: %1").arg(restoreErr));
            }
            flushTimer.restart();
            secondFlushTimer.restart();
            purgedDay = DayRecord::dayStartOf(clock.nowMs());
        }
        minute->tick();
        second->tick();
        const qint64 today = DayRecord::dayStartOf(clock.nowMs());
        // 生产时钟下将每日过期清理错峰至 00:15 且避开正在进行的刷盘轮次，避免与零点昨日终写及内存翻倍叠加。
        const qint64 kMidnightPurgeDelayMs = 15 * 60 * 1000;
        const bool purgeReady = options.accelerated
            ? (today != purgedDay)
            : (today != purgedDay && clock.nowMs() >= today + kMidnightPurgeDelayMs
               && !minute->flushPending() && !second->flushPending());
        if (purgeReady) {
            purgedDay = today;
            purgeExpired(&backend, clock.nowMs(), options);
        }
        if (flushTimer.elapsed() >= options.flushMs) {
            pacer->startMinuteRound();
            flushTimer.restart();
        }
        if (secondFlushTimer.elapsed() >= options.secondFlushMs) {
            pacer->startSecondRound();
            secondFlushTimer.restart();
        }
        /* 固定周期采样。落后（采样或写库超时）时不补采，从现在起重新按周期走。 */
        nextTickMs += options.tickMs;
        if (nextTickMs < runTimer.elapsed()) {
            nextTickMs = runTimer.elapsed();
        }
        pacer->writeUntil(runTimer, nextTickMs);
        QString flushError;
        if (pacer->takeFailure(&flushError)) {
            logWarning(
                QStringLiteral("写库失败，内存里的数据保留，下一轮再写: %1").arg(flushError));
        }
        const qint64 restMs = nextTickMs - runTimer.elapsed();
        if (restMs > 0) {
            QThread::msleep(static_cast<unsigned long>(restMs));
        }
    }

    QString finalError;
    bool minuteFlushed = true;
    bool secondFlushed = true;
    if (!standby && !isStandbyRole(options, rtdb)) {
        minuteFlushed = minute->flush(&finalError);
        secondFlushed = second->flush(&finalError);
    }
    db.close();
    rtdb.close();
    if (!minuteFlushed || !secondFlushed) {
        logWarning(QStringLiteral("退出时写库失败，未写入的数据丢失: %1").arg(finalError));
        return kExitFlush;
    }
    printLine(stdout,
              QStringLiteral("arp_hisstore stopped points=%1")
                  .arg(minute->pointCount() + second->pointCount()));
    return kExitOk;
}

} // namespace

} // namespace hisstore
} // namespace arp

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i) {
        rawArgs.append(QString::fromUtf8(argv[i] != nullptr ? argv[i] : ""));
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
    // 不接退出请求的话进程被直接结束，内存里的数据来不及写。
    arp::core::installStopHandler(&arp::hisstore::requestStop);

    arp::hisstore::Options options;
    bool exitNow = false;
    const int parsed = arp::hisstore::parseOptions(rawArgs, &options, &exitNow);
    if (parsed != arp::hisstore::kExitOk) {
        return parsed;
    }
    if (exitNow) {
        return arp::hisstore::kExitOk;
    }
    if (options.instance.empty() || options.dbConfig.isEmpty()) {
        arp::hisstore::logWarning(QStringLiteral("需要 --instance 和 --db-config，用 --help 查看用法"));
        return arp::hisstore::kExitUsage;
    }
    if (!arp::rtdb::RtdbMng::validInstanceName(options.instance)) {
        arp::hisstore::logWarning(QStringLiteral("实例名只允许 1 到 64 个字母、数字、下划线、连字符"));
        return arp::hisstore::kExitUsage;
    }
    return arp::hisstore::runHisstore(options);
}
