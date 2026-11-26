// arp_scada_perf_check：scada 性能基准。自带数据，不依赖外部库和网络。返回 0 表示核对通过。
//
// 一、运行库（进程内，ScadaRuntime，系统时钟，与 arp_scada 一样）：
//     装载 N 个遥测、M 个遥信（十分之一的遥信配了长期不变告警，运行库要为它们排定时）的耗时；
//     R 轮里每个遥测各变一次值、每个遥信各变一次位，每次 applyAnalog / applyDigital 的耗时分位数
//     与吞吐；poll 一次的耗时。核对：最后的值、变位事件条数。
// 二、整个进程（--host、--scada、--driver、--schema 都给出时）：在临时目录建 SQLite 库，写入 N 个
//     遥测、M 个遥信和 10 个带上限的探针遥测（合成数据），起 arp_rtdbmng 与 arp_scada 两个子进程。
//     本进程扮演前置：S 秒内每秒把 N 个遥测各写一次（均匀铺开），每秒变位 1% 的遥信；每 100 毫秒
//     把一个探针写过上限或写回来，读断面等 scada 回写的越限状态 BREAKLIMIT，得到端到端时延。
//     报告 scada 启动（装载配置）耗时、前置写入被拒的条数、队列最大深度、写完后排空的时间、
//     探针时延分位数、scada 进程的 CPU 占用（Linux）。核对：没有被拒时每个遥测的断面值是最后写的值；
//     探针每次都被处理；scada 收到 SIGTERM 后正常退出，HTBREAKLIMITLOG 的行数等于探针翻转次数。
//
// 缺省是短模式（N=2000，S=2，ctest 用）；--points 100000 跑完整规模（厂站 10 万测点、秒级变化）。
// 实例名带进程号和随机后缀，库在 QTemporaryDir 里；结束时先停 scada，再让宿主正常退出释放段。

#include "arp/core/process_stop.h"
#include "arp/core/service_launch.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(Q_OS_LINUX)
#include <unistd.h>
#endif

namespace {

using arp::rtdb::AnalogValue;
using arp::rtdb::DigitalValue;
using arp::rtdb::RtdbMng;
using arp::rtdb::WriteStatus;
using arp::rtdb::kOk;
using arp::rtdb::kQueueFull;
using arp::rtdb::kQueueYc;
using arp::rtdb::kQueueYx;
using arp::scada::AnalogSample;
using arp::scada::AnalogUpdateResult;
using arp::scada::DigitalSample;
using arp::scada::DigitalUpdateResult;
using arp::scada::RtAnalog;
using arp::scada::RtDigital;
using arp::scada::ScadaRuntime;

const char kProgramName[] = "arp_scada_perf_check";
const int kProbeCount = 10;
const double kProbeLimit = 100.0;
const qint64 kProbeIntervalMs = 100;
const qint64 kProbeTimeoutMs = 10000;
// 一个装载规模下 scada 启动最多等这么久；超过就报失败（完整规模下可以用 --start-timeout-s 放宽）。
const int kDefaultStartTimeoutS = 600;

std::int64_t steadyNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string formatNs(std::int64_t ns)
{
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

std::string formatRate(double perSecond)
{
    char text[32];
    if (perSecond >= 1e6) {
        std::snprintf(text, sizeof(text), "%.2fM/s", perSecond / 1e6);
    } else if (perSecond >= 1e3) {
        std::snprintf(text, sizeof(text), "%.1fk/s", perSecond / 1e3);
    } else {
        std::snprintf(text, sizeof(text), "%.1f/s", perSecond);
    }
    return text;
}

// 样本（纳秒）的分位数：n、p50、p90、p99、p99.9、最大。会把样本排序。
std::string percentiles(std::vector<std::int64_t> *samples)
{
    if (samples->empty()) {
        return "n=0";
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
        + " p999=" + at(0.999) + " max=" + formatNs(samples->back());
}

int failures = 0;

void expect(bool condition, const std::string &what)
{
    if (!condition) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, what.c_str());
        failures += 1;
    }
}

struct Options {
    int points = 2000;
    int digitals = 0;
    int seconds = 2;
    int rounds = 3;
    int startTimeoutS = kDefaultStartTimeoutS;
    int maxApplyS = 120;
    bool runtimeOnly = false;
    QString host;
    QString scada;
    QString driver;
    QString schema;
};

// 遥信的配置：每十个里有一个配长期不变告警（ALWAYSONOFF），运行库要为它排定时。
RtDigital digitalRow(qint64 id)
{
    RtDigital row;
    row.YXSIGNALID = id;
    row.YXSIGNALNAME = QStringLiteral("基准遥信%1").arg(id);
    if (id % 10 == 0) {
        row.ALWAYSONOFF = 1;
        row.OPENALWAYSONOFF = 3600;
        row.CLOSEALWAYSONOFF = 3600;
    }
    return row;
}

// 一、运行库。
void runRuntime(const Options &options)
{
    const int n = options.points;
    const int m = options.digitals;
    std::printf("== runtime analogs=%d digitals=%d rounds=%d (system clock)\n", n, m,
                options.rounds);
    std::fflush(stdout);
    ScadaRuntime runtime;
    std::int64_t start = steadyNs();
    for (int i = 1; i <= n; ++i) {
        RtAnalog row;
        row.YCSIGNALID = i;
        row.YCSIGNALNAME = QStringLiteral("基准遥测%1").arg(i);
        runtime.setAnalog(row);
    }
    const std::int64_t analogLoadNs = steadyNs() - start;
    start = steadyNs();
    for (int j = 1; j <= m; ++j) {
        runtime.setDigital(digitalRow(j));
    }
    const std::int64_t digitalLoadNs = steadyNs() - start;
    std::printf("%-26s analogs=%s (%s/point) digitals=%s (%s/point)\n", "runtime.load",
                formatNs(analogLoadNs).c_str(), formatNs(analogLoadNs / std::max(1, n)).c_str(),
                formatNs(digitalLoadNs).c_str(), formatNs(digitalLoadNs / std::max(1, m)).c_str());
    std::fflush(stdout);

    std::vector<std::int64_t> analogNs;
    analogNs.reserve(static_cast<std::size_t>(n) * options.rounds);
    std::int64_t analogTotal = 0;
    const qint64 baseMs = runtime.nowMs();
    // 每一节判断最多跑 --max-apply-s 秒，超过就停下，按已做的次数报告（改进前完整规模要跑很久）。
    const std::int64_t budgetNs = static_cast<std::int64_t>(options.maxApplyS) * 1000000000LL;
    bool truncated = false;
    for (int round = 0; round < options.rounds && !truncated; ++round) {
        start = steadyNs();
        for (int i = 1; i <= n; ++i) {
            if (analogTotal + steadyNs() - start > budgetNs) {
                truncated = true;
                break;
            }
            AnalogSample sample;
            sample.hasValue = true;
            sample.REALVALUE = round * 0.5 + i;
            sample.hasStatus = true;
            sample.timeMs = baseMs + round * 1000;
            const std::int64_t t0 = steadyNs();
            runtime.applyAnalog(i, sample);
            analogNs.push_back(steadyNs() - t0);
        }
        analogTotal += steadyNs() - start;
    }
    std::printf("%-26s rate=%-9s %s\n", "runtime.applyAnalog",
                formatRate(static_cast<double>(analogNs.size()) * 1e9 / analogTotal).c_str(),
                percentiles(&analogNs).c_str());

    std::vector<std::int64_t> digitalNs;
    std::int64_t digitalTotal = 0;
    int cosCount = 0;
    for (int round = 0; round < options.rounds && !truncated; ++round) {
        start = steadyNs();
        for (int j = 1; j <= m; ++j) {
            if (digitalTotal + steadyNs() - start > budgetNs) {
                truncated = true;
                break;
            }
            DigitalSample sample;
            sample.hasValue = true;
            sample.REALVALUE = round % 2 == 0 ? arp::scada::yx_value::Close
                                              : arp::scada::yx_value::Open;
            sample.hasStatus = true;
            sample.timeMs = baseMs + round * 1000;
            const std::int64_t t0 = steadyNs();
            const DigitalUpdateResult result = runtime.applyDigital(j, sample);
            digitalNs.push_back(steadyNs() - t0);
            cosCount += result.cos.size();
        }
        digitalTotal += steadyNs() - start;
    }
    std::printf("%-26s rate=%-9s %s\n", "runtime.applyDigital",
                formatRate(digitalTotal > 0
                               ? static_cast<double>(digitalNs.size()) * 1e9 / digitalTotal
                               : 0.0)
                    .c_str(),
                percentiles(&digitalNs).c_str());

    std::vector<std::int64_t> pollNs;
    for (int k = 0; k < 50; ++k) {
        const std::int64_t t0 = steadyNs();
        runtime.poll();
        pollNs.push_back(steadyNs() - t0);
    }
    std::printf("%-26s %s\n", "runtime.poll", percentiles(&pollNs).c_str());
    std::fflush(stdout);

    if (truncated) {
        std::printf("%-26s stopped after --max-apply-s=%d s, values not checked\n",
                    "runtime.truncated", options.maxApplyS);
        return;
    }
    bool lastOk = true;
    for (int i = 1; i <= n; ++i) {
        lastOk = lastOk && runtime.analog(i).REALVALUE == (options.rounds - 1) * 0.5 + i;
    }
    expect(lastOk, "runtime last analog values");
    // 装载的行没有时间戳，第一轮只定初值，之后每轮每个遥信变位一次。
    expect(cosCount == m * (options.rounds - 1),
           "runtime cos count " + std::to_string(cosCount));
}

// ---- 二、整个进程 ----

std::string utf8(const QString &text)
{
    return std::string(text.toUtf8().constData());
}

void writeIni(const QString &path, const QString &driverPath, const QString &dbPath)
{
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QByteArray text;
        text += "driver=sqlite\n";
        text += "library=" + driverPath.toUtf8() + "\n";
        text += "host=\nport=0\n";
        text += "database=" + dbPath.toUtf8() + "\n";
        text += "user=\n";
        file.write(text);
    }
}

// 合成配置：遥测 1..N 不设限值；N+1..N+10 是探针，上限 100；遥信 1..M。
bool buildDatabase(const Options &options, const QString &iniPath, QString *error)
{
    arp::db::Database db;
    if (!db.loadFromIni(iniPath, error) || !db.open(error)) {
        return false;
    }
    int statements = 0;
    if (!db.execScript(options.schema, &statements, error)
        || !db.exec(QStringLiteral("BEGIN"), error)) {
        return false;
    }
    const QString analogSql = QStringLiteral(
        "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, SIGNALGRADE, "
        "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, ALARMAVAILBLE, ALARMTOP, ALARMTOPDEATH, "
        "ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, ALARMHITOPDEATH, ALARMLOWBOTTOM, "
        "ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, "
        "CALCID, STOREMODE, LINKCTRLID, SCALE, SCOPE, YCMAXVALUE) VALUES (?, ?, 1, 1, 0, 0, 0, 1, "
        "1, 1, ?, ?, ?, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0)");
    for (int i = 1; i <= options.points + kProbeCount; ++i) {
        const bool probe = i > options.points;
        QList<arp::DbParam> params;
        params << arp::DbParam::integerParam(i)
               << arp::DbParam::text(QStringLiteral("基准遥测%1").arg(i))
               << arp::DbParam::integerParam(i) << arp::DbParam::integerParam(probe ? 1 : 0)
               << arp::DbParam::realParam(probe ? kProbeLimit : 0.0);
        if (!db.execParams(analogSql, params, error)) {
            return false;
        }
    }
    const QString digitalSql = QStringLiteral(
        "INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, PROPERTY, TYPE, "
        "NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, "
        "ALWAYSONOFF, OPENALWAYSONOFF, CLOSEALWAYSONOFF) VALUES (?, ?, 1, 1, 1, 0, 0, 1, 1, 1, 0, ?, "
        "0, 0, 0, ?, ?, ?)");
    for (int j = 1; j <= options.digitals; ++j) {
        const RtDigital row = digitalRow(j);
        QList<arp::DbParam> params;
        params << arp::DbParam::integerParam(j) << arp::DbParam::text(row.YXSIGNALNAME)
               << arp::DbParam::integerParam(j) << arp::DbParam::integerParam(row.ALWAYSONOFF)
               << arp::DbParam::integerParam(row.OPENALWAYSONOFF)
               << arp::DbParam::integerParam(row.CLOSEALWAYSONOFF);
        if (!db.execParams(digitalSql, params, error)) {
            return false;
        }
    }
    return db.exec(QStringLiteral("COMMIT"), error);
}

bool waitForToken(QProcess *child, const QByteArray &token, QByteArray *output, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!output->contains(token)) {
        if (clock.elapsed() > timeoutMs) {
            return false;
        }
        child->waitForReadyRead(50);
        *output += child->readAllStandardOutput();
        if (child->state() == QProcess::NotRunning) {
            *output += child->readAllStandardOutput();
            return output->contains(token);
        }
    }
    return true;
}

// 进程累计 CPU 时间（毫秒）。只在 Linux 上读 /proc；其他平台返回 -1。
qint64 cpuMsOf(qint64 pid)
{
#if defined(Q_OS_LINUX)
    QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!file.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QByteArray text = file.readAll();
    // 第 2 列是带括号的程序名，从右括号之后数：第 14、15 列是用户态和内核态时钟滴答。
    const int close = text.lastIndexOf(')');
    const QList<QByteArray> fields = text.mid(close + 2).split(' ');
    if (fields.size() < 13) {
        return -1;
    }
    const qint64 ticks = fields.at(11).toLongLong() + fields.at(12).toLongLong();
    return ticks * 1000 / sysconf(_SC_CLK_TCK);
#else
    Q_UNUSED(pid);
    return -1;
#endif
}

// 收尾停子进程：先请它正常退出（SIGTERM；Windows 上发 CTRL_BREAK，见 arp/core/process_stop.h），
// 让宿主释放段、scada 写完缓冲；发不出去或等不到再强制结束。
int stopChild(QProcess *child)
{
    if (child->state() == QProcess::NotRunning) {
        return child->exitCode();
    }
    if (arp::core::requestGracefulStop(child) && child->waitForFinished(30000)) {
        return child->exitStatus() == QProcess::NormalExit ? child->exitCode() : -1;
    }
    child->kill();
    child->waitForFinished(5000);
    return -1;
}

struct FrontStats {
    std::int64_t sent = 0;
    std::int64_t rejected = 0;
    std::int64_t digitalSent = 0;
    std::int64_t digitalRejected = 0;
    int probes = 0;
    int probeTimeouts = 0;
    int maxYcDepth = 0;
    int maxYxDepth = 0;
    std::vector<std::int64_t> writeNs;
    std::vector<std::int64_t> probeNs;
};

// 一个探针：翻转后等断面上的 BREAKLIMIT 变成期望值。
struct Probe {
    bool pending = false;
    qint64 id = 0;
    std::int64_t expected = 0;
    std::int64_t writtenNs = 0;
};

void checkProbe(RtdbMng &db, Probe *probe, FrontStats *stats)
{
    if (!probe->pending) {
        return;
    }
    AnalogValue image;
    if (db.readYc(probe->id, &image) && image.BREAKLIMIT == probe->expected) {
        stats->probeNs.push_back(steadyNs() - probe->writtenNs);
        probe->pending = false;
    } else if (steadyNs() - probe->writtenNs > kProbeTimeoutMs * 1000000LL) {
        stats->probeTimeouts += 1;
        probe->pending = false;
    }
}

// 前置：S 秒内每秒写 N 个遥测、1% 的遥信，每 100 毫秒翻转一个探针。
void runFront(const Options &options, RtdbMng &db, FrontStats *stats)
{
    const std::int64_t n = options.points;
    const std::int64_t total = n * options.seconds;
    const std::int64_t digitalPerSecond = std::max(1, options.digitals / 100);
    const std::int64_t digitalTotal = digitalPerSecond * options.seconds;
    stats->writeNs.reserve(static_cast<std::size_t>(total));
    std::int64_t index = 0;
    std::int64_t digitalIndex = 0;
    int probeTurn = 0;
    Probe probe;
    std::int64_t nextProbeNs = 0;
    const qint64 epochMs = QDateTime::currentMSecsSinceEpoch();
    const std::int64_t start = steadyNs();
    while (index < total || digitalIndex < digitalTotal || probe.pending) {
        const std::int64_t elapsed = steadyNs() - start;
        const std::int64_t due = std::min<std::int64_t>(total, elapsed * n / 1000000000LL);
        const std::int64_t digitalDue
            = std::min<std::int64_t>(digitalTotal, elapsed * digitalPerSecond / 1000000000LL);
        while (index < due) {
            AnalogValue value;
            value.YCSIGNALID = index % n + 1;
            value.REALVALUE = static_cast<double>(index / n);
            value.STATUS = 0;
            value.CURRENTTIMETAG = epochMs + elapsed / 1000000;
            value.BREAKLIMIT = 0;
            const std::int64_t t0 = steadyNs();
            const WriteStatus status = db.writeYc(value);
            stats->writeNs.push_back(steadyNs() - t0);
            if (status == kOk) {
                stats->sent += 1;
            } else {
                stats->rejected += 1;
            }
            index += 1;
        }
        while (digitalIndex < digitalDue) {
            DigitalValue value;
            value.YXSIGNALID = digitalIndex % options.digitals + 1;
            value.REALVALUE = (digitalIndex / options.digitals) % 2 == 0 ? 1.0 : 0.0;
            value.STATUS = 0;
            value.CURRENTTIMETAG = epochMs + elapsed / 1000000;
            value.unacked = 0;
            if (db.writeYx(value) == kOk) {
                stats->digitalSent += 1;
            } else {
                stats->digitalRejected += 1;
            }
            digitalIndex += 1;
        }
        checkProbe(db, &probe, stats);
        if (!probe.pending && index < total && elapsed >= nextProbeNs) {
            // 探针轮流翻转：奇数次写过上限，偶数次写回来。
            const int slot = probeTurn % kProbeCount;
            const bool above = (probeTurn / kProbeCount) % 2 == 0;
            AnalogValue value;
            value.YCSIGNALID = options.points + 1 + slot;
            value.REALVALUE = above ? kProbeLimit + 50.0 : kProbeLimit - 50.0;
            value.STATUS = 0;
            value.CURRENTTIMETAG = epochMs + elapsed / 1000000;
            value.BREAKLIMIT = 0;
            if (db.writeYc(value) == kOk) {
                probe.pending = true;
                probe.id = value.YCSIGNALID;
                probe.expected = above ? arp::scada::break_limit::Top
                                       : arp::scada::break_limit::Normal;
                probe.writtenNs = steadyNs();
                stats->probes += 1;
                probeTurn += 1;
                nextProbeNs = elapsed + kProbeIntervalMs * 1000000LL;
            }
        }
        stats->maxYcDepth = std::max(stats->maxYcDepth, db.queueCount(kQueueYc));
        stats->maxYxDepth = std::max(stats->maxYxDepth, db.queueCount(kQueueYx));
        QThread::usleep(500);
    }
}

qint64 countRows(arp::db::Database *db, const QString &table)
{
    QList<arp::DbRow> rows;
    QString error;
    if (!db->queryRows(QStringLiteral("SELECT COUNT(*) FROM %1").arg(table), QList<arp::DbParam>(),
                       &rows, &error)
        || rows.isEmpty()) {
        return -1;
    }
    return rows.first().first().text().toLongLong();
}

void runProcess(const Options &options)
{
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        expect(false, "temporary directory");
        return;
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("scada_perf.db"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("db.ini"));
    writeIni(iniPath, options.driver, dbPath);
    std::printf("== process analogs=%d probes=%d digitals=%d seconds=%d\n", options.points,
                kProbeCount, options.digitals, options.seconds);
    std::fflush(stdout);
    QString error;
    std::int64_t start = steadyNs();
    if (!buildDatabase(options, iniPath, &error)) {
        expect(false, "build database: " + utf8(error));
        return;
    }
    std::printf("%-26s %s\n", "process.buildDatabase", formatNs(steadyNs() - start).c_str());

    const int analogSlots = options.points + kProbeCount;
    const int ycQueue = std::max(1024, options.points / 2);
    const int yxQueue = std::max(1024, options.digitals / 10);
    const QString instance = QStringLiteral("scada_perf_%1_%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->generate(), 8, 16,
                                      QLatin1Char('0'));
    QProcess host;
    host.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&host);
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(
        options.host,
        QStringList() << QStringLiteral("--instance") << instance << QStringLiteral("--analog")
                      << QString::number(analogSlots) << QStringLiteral("--digital")
                      << QString::number(options.digitals) << QStringLiteral("--yc-queue")
                      << QString::number(ycQueue) << QStringLiteral("--yx-queue")
                      << QString::number(yxQueue) << QStringLiteral("--soe-queue")
                      << QStringLiteral("1024") << QStringLiteral("--command-queue")
                      << QStringLiteral("64") << QStringLiteral("--control-result-queue")
                      << QStringLiteral("64") << QStringLiteral("--control-down-queue")
                      << QStringLiteral("64") << QStringLiteral("--ack-queue")
                      << QStringLiteral("64") << QStringLiteral("--power") << QStringLiteral("16"),
        &hostProg, &hostArgs);
    host.start(hostProg, hostArgs);
    QByteArray hostOutput;
    if (!host.waitForStarted(20000) || !waitForToken(&host, "ARP_READY", &hostOutput, 20000)) {
        expect(false, "rtdb host ready");
        stopChild(&host);
        return;
    }
    std::printf("%-26s slots=%d ycQueue=%d yxQueue=%d\n", "process.rtdbHost", analogSlots, ycQueue,
                yxQueue);

    QProcess scada;
    scada.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&scada);
    start = steadyNs();
    QString scadaProg;
    QStringList scadaArgs;
    arp::core::resolveServiceLaunch(options.scada,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--db-config") << iniPath,
                                    &scadaProg, &scadaArgs);
    scada.start(scadaProg, scadaArgs);
    QByteArray scadaOutput;
    if (!scada.waitForStarted(20000)
        || !waitForToken(&scada, "ARP_READY", &scadaOutput, options.startTimeoutS * 1000)) {
        expect(false, "scada ready within " + std::to_string(options.startTimeoutS) + " s");
        std::fprintf(stderr, "%s", scadaOutput.constData());
        stopChild(&scada);
        stopChild(&host);
        return;
    }
    std::printf("%-26s %s\n", "process.scadaStartup", formatNs(steadyNs() - start).c_str());
    std::fflush(stdout);

    RtdbMng &db = RtdbMng::instance();
    if (db.attachShared(instance.toStdString()) != kOk) {
        expect(false, "front attaches the segment");
        stopChild(&scada);
        stopChild(&host);
        return;
    }
    FrontStats stats;
    const qint64 cpuBefore = cpuMsOf(scada.processId());
    start = steadyNs();
    runFront(options, db, &stats);
    const std::int64_t frontNs = steadyNs() - start;
    const std::int64_t drainStart = steadyNs();
    bool drained = false;
    while (steadyNs() - drainStart < 120 * 1000000000LL) {
        if (db.queueCount(kQueueYc) == 0 && db.queueCount(kQueueYx) == 0) {
            drained = true;
            break;
        }
        QThread::msleep(1);
    }
    const std::int64_t drainNs = steadyNs() - drainStart;
    // 留两轮 scada 循环，让最后取出的那批回写断面。
    QThread::msleep(100);
    const qint64 cpuAfter = cpuMsOf(scada.processId());
    expect(drained, "queues drained after the front stopped");

    std::printf("%-26s sent=%lld rejected=%lld digitalSent=%lld digitalRejected=%lld\n",
                "process.front", static_cast<long long>(stats.sent),
                static_cast<long long>(stats.rejected), static_cast<long long>(stats.digitalSent),
                static_cast<long long>(stats.digitalRejected));
    std::printf("%-26s %s\n", "process.front.writeYc", percentiles(&stats.writeNs).c_str());
    std::printf("%-26s maxYc=%d maxYx=%d drainAfterStop=%s\n", "process.queueDepth",
                stats.maxYcDepth, stats.maxYxDepth, formatNs(drainNs).c_str());
    std::printf("%-26s timeouts=%d %s\n", "process.probe(e2e)", stats.probeTimeouts,
                percentiles(&stats.probeNs).c_str());
    if (cpuBefore >= 0 && cpuAfter >= 0) {
        const double seconds = static_cast<double>(frontNs + drainNs) / 1e9 + 0.1;
        std::printf("%-26s %.0f%% of one core over %.1f s\n", "process.scadaCpu",
                    100.0 * static_cast<double>(cpuAfter - cpuBefore) / 1000.0 / seconds, seconds);
    } else {
        std::printf("%-26s n/a\n", "process.scadaCpu");
    }
    std::fflush(stdout);

    if (stats.rejected == 0) {
        bool lastOk = true;
        for (int i = 1; i <= options.points; ++i) {
            AnalogValue image;
            lastOk = lastOk && db.readYc(i, &image) && image.REALVALUE == options.seconds - 1;
        }
        expect(lastOk, "image holds the last written value of every analog");
    }
    expect(stats.probeTimeouts == 0, "every probe flip reached the image");
    db.close();

    const int scadaExit = stopChild(&scada);
    scadaOutput += scada.readAllStandardOutput();
    if (arp::core::gracefulStopAvailable()) {
        expect(scadaExit == 0, "scada exits normally on SIGTERM");
        expect(scadaOutput.contains("released pending=0"), "scada wrote all events before exit");
    } else {
        // Windows 上本进程没有控制台（CI 里）：发不出 CTRL_BREAK，只能强制结束，这两项不适用。
        std::printf("info: no console to send CTRL_BREAK, normal exit not checked\n");
    }
    stopChild(&host);

    arp::db::Database verifier;
    if (verifier.loadFromIni(iniPath, &error) && verifier.open(&error)) {
        const qint64 rows = countRows(&verifier, QStringLiteral("HTBREAKLIMITLOG"));
        std::printf("%-26s HTBREAKLIMITLOG=%lld probeFlips=%d\n", "process.events",
                    static_cast<long long>(rows), stats.probes);
        expect(rows == stats.probes, "one HTBREAKLIMITLOG row per probe flip");
        verifier.close();
    } else {
        expect(false, "verifier opens the database: " + utf8(error));
    }
}

bool readInt(const arp::core::Cli &cli, const char *name, int low, int *out)
{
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

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgramName,
                       "用法：arp_scada_perf_check [选项] [--host <arp_rtdbmng> --scada <arp_scada> "
                       "--driver <arp_db_sqlite> --schema <01_schema.sql>]\n"
                       "scada 性能基准：运行库装载与判断的耗时；给出四个路径时再跑整个进程的端到端时延。");
    cli.addOption("points", true, "遥测点数，缺省 2000（短模式）；完整规模用 100000");
    cli.addOption("digitals", true, "遥信点数，缺省为遥测点数的十分之一");
    cli.addOption("seconds", true, "整个进程一节前置写入的秒数，缺省 2");
    cli.addOption("rounds", true, "运行库一节重复的轮数，缺省 3");
    cli.addOption("start-timeout-s", true, "等 scada 启动（装载配置）的秒数，缺省 600");
    cli.addOption("max-apply-s", true, "运行库每一节判断最多跑的秒数，超过就停下并报告，缺省 120");
    cli.addOption("runtime-only", false, "只跑运行库一节");
    cli.addOption("host", true, "arp_rtdbmng 路径");
    cli.addOption("scada", true, "arp_scada 路径");
    cli.addOption("driver", true, "arp_db_sqlite 驱动路径");
    cli.addOption("schema", true, "SQLite 结构脚本 01_schema.sql");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    Options options;
    if (!readInt(cli, "points", 1, &options.points)
        || !readInt(cli, "digitals", 1, &options.digitals)
        || !readInt(cli, "seconds", 1, &options.seconds)
        || !readInt(cli, "rounds", 2, &options.rounds)
        || !readInt(cli, "start-timeout-s", 1, &options.startTimeoutS)
        || !readInt(cli, "max-apply-s", 1, &options.maxApplyS)) {
        return arp::core::kExitUsage;
    }
    if (options.digitals == 0) {
        options.digitals = std::max(1, options.points / 10);
    }
    options.runtimeOnly = cli.has("runtime-only");
    options.host = QString::fromStdString(cli.value("host"));
    options.scada = QString::fromStdString(cli.value("scada"));
    options.driver = QString::fromStdString(cli.value("driver"));
    options.schema = QString::fromStdString(cli.value("schema"));
    const bool havePaths = !options.host.isEmpty() && !options.scada.isEmpty()
        && !options.driver.isEmpty() && !options.schema.isEmpty();

    runRuntime(options);
    if (!options.runtimeOnly) {
        if (havePaths) {
            runProcess(options);
        } else {
            std::printf("== process skipped: --host, --scada, --driver and --schema are needed\n");
        }
    }
    if (failures != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgramName, failures);
        return 1;
    }
    std::printf("%s: all checks passed\n", kProgramName);
    return 0;
}
