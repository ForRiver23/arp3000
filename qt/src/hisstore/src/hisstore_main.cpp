// arp_hisstore：历史存储进程，对应 NS3000 的 hisdatatodbserver。
// 从实时库附着，按 HTDAYSTORE 的登记采样遥测，统计写进 HTDAYSTORE_DATA。
// 收到 SIGINT、SIGTERM，或 --run-for-ms 到时，先写完内存里的当天数据再退出。
// --clock-start-ms 和 --clock-scale 只给自检用，产品运行时不要给。

#include "arp/config/config_loader.h"
#include "arp/hisstore/clock.h"
#include "arp/hisstore/history_writer.h"
#include "arp/hisstore/recorder.h"
#include "arp/rtdb/rtdb_mng.h"

#include "arp_db.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QStringList>
#include <QThread>

#include <csignal>
#include <cstdio>
#include <string>

namespace arp {
namespace hisstore {

namespace {

const char kProgramName[] = "arp_hisstore";
const char kVersionText[] = "arp_hisstore 1.0";

const int kExitOk = 0;
const int kExitUsage = 1;
const int kExitAttach = 2;
const int kExitDatabase = 3;
const int kExitConfig = 4;
const int kExitFlush = 5;

volatile std::sig_atomic_t g_stopRequested = 0;

void onSignal(int) {
    g_stopRequested = 1;
}

struct Options {
    std::string instance;
    QString dbConfig;
    int tickMs;
    int flushMs;
    qlonglong runForMs;
    bool accelerated;
    qint64 clockStartMs;
    double clockScale;
    int attachTimeoutMs;

    Options()
        : tickMs(1000)
        , flushMs(60000)
        , runForMs(0)
        , accelerated(false)
        , clockStartMs(0)
        , clockScale(1.0)
        , attachTimeoutMs(10000)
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
    printLine(stdout,
              QStringLiteral("用法: arp_hisstore --instance <实例名> --db-config <ini> [选项]\n"
                             "选项:\n"
                             "  --tick-ms <n>            采样间隔，真实毫秒，缺省 1000\n"
                             "  --flush-ms <n>           写库间隔，真实毫秒，缺省 60000\n"
                             "  --run-for-ms <n>         运行 n 毫秒后退出，0 表示直到收到退出信号\n"
                             "  --attach-timeout-ms <n>  等待实时库宿主的时间，缺省 10000\n"
                             "  --clock-start-ms <n>     仅自检：虚拟时间起点（Unix 毫秒）\n"
                             "  --clock-scale <x>        仅自检：虚拟时间倍率，缺省 1\n"
                             "  --help                   显示本帮助\n"
                             "  --version                显示版本\n"));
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
        if (token == QLatin1String("--version")) {
            printLine(stdout, QString::fromLatin1(kVersionText));
            *exitNow = true;
            return kExitOk;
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
        } else if (name == QLatin1String("--tick-ms")) {
            if (!parseLong(value, 1, &number)) return kExitUsage;
            options->tickMs = static_cast<int>(number);
        } else if (name == QLatin1String("--flush-ms")) {
            if (!parseLong(value, 1, &number)) return kExitUsage;
            options->flushMs = static_cast<int>(number);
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

void addPoints(const QList<config::ConfigRow<arp::acquire::HTDAYSTORE>> &rows, Recorder *recorder) {
    for (int i = 0; i < rows.size(); ++i) {
        const arp::acquire::HTDAYSTORE &row = rows.at(i).row;
        if (row.SIGTYPE != 1) {
            logWarning(QStringLiteral("跳过 HTDAYSTORE.ID=%1：SIGTYPE=%2 的断面还没有进实时库")
                           .arg(row.ID)
                           .arg(row.SIGTYPE));
            continue;
        }
        StorePoint point;
        point.linkId = row.ID;
        point.sigId = row.SIGID;
        point.periodMinutes = static_cast<int>(row.STOREPERIOD);
        QString error;
        if (!recorder->addPoint(point, &error)) {
            logWarning(QStringLiteral("跳过 HTDAYSTORE.ID=%1：%2").arg(row.ID).arg(error));
        }
    }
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

    ArpDb db;
    QString error;
    if (!db.loadFromIni(options.dbConfig, &error) || !db.open(&error)) {
        logWarning(QStringLiteral("数据库不可用: %1").arg(error));
        rtdb.close();
        return kExitDatabase;
    }

    config::ConfigLoader loader;
    QList<config::ConfigRow<arp::acquire::HTDAYSTORE>> rows;
    if (!loader.loadDayStores(db, &rows, &error)) {
        logWarning(QStringLiteral("读取历史存储登记失败: %1").arg(error));
        db.close();
        rtdb.close();
        return kExitConfig;
    }

    const Clock clock = options.accelerated
        ? Clock::accelerated(options.clockStartMs, options.clockScale)
        : Clock::wall();
    HistoryWriter writer(&db);
    Recorder recorder(clock, &rtdb, &writer);
    addPoints(rows, &recorder);
    if (recorder.pointCount() == 0) {
        logWarning(QStringLiteral("没有可存储的点，仍按时运行，直到退出"));
    }
    if (!recorder.restoreToday(&error)) {
        logWarning(QStringLiteral("读回当天曲线失败，当天曲线从空开始: %1").arg(error));
    }

    QElapsedTimer runTimer;
    runTimer.start();
    QElapsedTimer flushTimer;
    flushTimer.start();
    while (!g_stopRequested) {
        if (options.runForMs > 0 && runTimer.elapsed() >= options.runForMs) {
            break;
        }
        recorder.tick();
        if (flushTimer.elapsed() >= options.flushMs) {
            QString flushError;
            if (!recorder.flush(&flushError)) {
                logWarning(QStringLiteral("写库失败，内存里的数据保留，下次再写: %1").arg(flushError));
            }
            flushTimer.restart();
        }
        QThread::msleep(static_cast<unsigned long>(options.tickMs));
    }

    QString finalError;
    const bool flushed = recorder.flush(&finalError);
    db.close();
    rtdb.close();
    if (!flushed) {
        logWarning(QStringLiteral("退出时写库失败，未写入的数据丢失: %1").arg(finalError));
        return kExitFlush;
    }
    printLine(stdout, QStringLiteral("arp_hisstore stopped points=%1").arg(recorder.pointCount()));
    return kExitOk;
}

} // namespace

} // namespace hisstore
} // namespace arp

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    std::signal(SIGINT, arp::hisstore::onSignal);
    std::signal(SIGTERM, arp::hisstore::onSignal);

    arp::hisstore::Options options;
    bool exitNow = false;
    const int parsed = arp::hisstore::parseOptions(QCoreApplication::arguments(), &options,
                                                   &exitNow);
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
