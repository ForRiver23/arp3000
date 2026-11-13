// arp_standby_sync_check：双机实时断面同步（变化量增量 + 分片周期全量校核）的自检与测量。
// 返回 0 表示全部通过。
//
// 本进程起两个节点子进程（--node，与 arp_standby_pair_check 同一个节点实现），双网 A、B 都在回环上，
// 端口与实例名每次运行随机选取。再起一个负载子进程（--load）附着主机的实时库：
//   每秒改写 N 个遥测断面（每个点每秒变一次，与 scada 回写断面的方式相同，updateYcImages 成批写），
//   每 50 毫秒改一次探针（1 号遥信，值是序号，时标是写入时刻的单调时钟纳秒）。
// 本进程附着备机的实时库，读探针得到同步滞后（主机写入到备机断面可见）；从两个节点的只读状态文件
// 读同步计数，算出带宽。负载进行到一半时让备机丢掉 5 个数据帧，量缺号请求与重发。
// 负载结束后两边整表比较，遥测、遥信、遥脉必须完全一致。
// 核对：探针大多到达、滞后中位数不超过上限；两边断面一致；双网的两份由 netbus 去重；
// 丢帧后有缺号请求与重发、不需要全量；负载期间只有一个主机纪元，校核的校正数为 0（没有分叉）。
//
// 缺省是短模式（N=5000，6 秒，ctest 用）；--points 100000 跑完整规模（10 万点、每秒 10 万条变化）。

#include "arp/rtdb/rtdb_mng.h"

#include "standby_pair_node.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>
#include <QUdpSocket>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

using arp::rtdb::RtdbMng;
using arp::standby::PairCommandDropSyncFrames;
using arp::standby::PairCommandStop;
using arp::standby::StandbyPairNode;

const char kProgramName[] = "arp_standby_sync_check";
const int kStartWaitMs = 20000;
// 探针周期长于主机扫描周期（100 毫秒），每次改动都能被扫到，滞后按每个探针算。
const qint64 kProbePeriodMs = 200;
// 探针滞后上限：扫描周期 100 毫秒、节点主循环 20 毫秒、回环传输，再留出机器负载的余量。
const qint64 kMaxProbeLagMs = 1500;

int g_failed = 0;

void expect(bool condition, const std::string &what)
{
    if (!condition) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, what.c_str());
        g_failed += 1;
    }
}

std::int64_t steadyNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string formatMs(std::int64_t ns)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.1fms", static_cast<double>(ns) / 1e6);
    return text;
}

std::string percentiles(std::vector<std::int64_t> *samples)
{
    if (samples->empty()) {
        return "n=0";
    }
    std::sort(samples->begin(), samples->end());
    const std::size_t n = samples->size();
    const auto at = [&](double q) {
        std::size_t index = static_cast<std::size_t>(q * static_cast<double>(n));
        return formatMs((*samples)[std::min(index, n - 1)]);
    };
    return "n=" + std::to_string(n) + " p50=" + at(0.50) + " p90=" + at(0.90) + " p99=" + at(0.99)
        + " max=" + formatMs(samples->back());
}

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!predicate()) {
        if (clock.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
    return true;
}

struct NodeStatus {
    int role = -1;
    QJsonObject sync;
};

NodeStatus readStatus(const QString &path)
{
    NodeStatus status;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return status;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        return status;
    }
    status.role = document.object().value(QStringLiteral("role")).toInt(-1);
    status.sync = document.object().value(QStringLiteral("sync")).toObject();
    return status;
}

qint64 counter(const NodeStatus &status, const char *name)
{
    return status.sync.value(QString::fromLatin1(name)).toString().toLongLong();
}

int allocatePortBlock(int count)
{
    const QHostAddress host(QHostAddress::LocalHost);
    for (int attempt = 0; attempt < 64; ++attempt) {
        const int base = QRandomGenerator::global()->bounded(20000, 60000 - count);
        bool allFree = true;
        for (int offset = 0; offset < count && allFree; ++offset) {
            QTcpServer tcp;
            QUdpSocket udp;
            const quint16 port = static_cast<quint16>(base + offset);
            allFree = tcp.listen(host, port) && udp.bind(host, port);
        }
        if (allFree) {
            return base;
        }
    }
    return -1;
}

void startNode(QProcess *node, const QString &instance, const QString &name, int hostProp,
               int peerProp, int base, bool isFirst, int points, const QString &statusPath)
{
    const int localA = isFirst ? base : base + 2;
    const int peerA = isFirst ? base + 2 : base;
    const int localB = isFirst ? base + 1 : base + 3;
    const int peerB = isFirst ? base + 3 : base + 1;
    node->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    node->start(QCoreApplication::applicationFilePath(),
                QStringList() << QStringLiteral("--node") << QStringLiteral("--instance")
                              << instance << QStringLiteral("--name") << name
                              << QStringLiteral("--master-name") << QStringLiteral("node_a")
                              << QStringLiteral("--host-prop") << QString::number(hostProp)
                              << QStringLiteral("--peer-prop") << QString::number(peerProp)
                              << QStringLiteral("--port-local-a") << QString::number(localA)
                              << QStringLiteral("--port-peer-a") << QString::number(peerA)
                              << QStringLiteral("--port-local-b") << QString::number(localB)
                              << QStringLiteral("--port-peer-b") << QString::number(peerB)
                              << QStringLiteral("--points") << QString::number(points)
                              << QStringLiteral("--status-file") << statusPath);
}

bool sendNodeCommand(const QString &instance, qint64 code)
{
    RtdbMng &realtime = RtdbMng::instance();
    if (realtime.attachShared(instance.toStdString()) != arp::rtdb::kOk) {
        return false;
    }
    arp::rtdb::CommandValue command;
    command.CTRLSIGNALID = code;
    command.CONTROLTYPE = 0;
    command.OPERTYPE = 0;
    command.SETTINGVALUE = 0;
    command.controlStep = 0;
    const bool ok = realtime.writeCommand(command) == arp::rtdb::kOk;
    realtime.close();
    return ok;
}

void stopNode(QProcess *node, const QString &instance)
{
    if (node->state() == QProcess::NotRunning) {
        return;
    }
    if (!sendNodeCommand(instance, PairCommandStop) || !node->waitForFinished(10000)) {
        node->kill();
        node->waitForFinished(5000);
    }
}

// 负载子进程：附着主机实时库，按速率改写遥测断面，并每 50 毫秒改一次探针。
int runLoad(const QString &instance, int points, int seconds)
{
    RtdbMng &db = RtdbMng::instance();
    if (db.attachShared(instance.toStdString()) != arp::rtdb::kOk) {
        std::fprintf(stderr, "%s: load cannot attach the master segment\n", kProgramName);
        return 1;
    }
    std::printf("READY\n");
    std::fflush(stdout);
    char line[16];
    if (std::fgets(line, sizeof(line), stdin) == nullptr) {
        db.close();
        return 1;
    }
    const std::int64_t total = static_cast<std::int64_t>(points) * seconds;
    std::int64_t index = 0;
    std::int64_t probe = 0;
    std::int64_t nextProbeNs = 0;
    std::vector<arp::rtdb::AnalogValue> batch;
    const std::int64_t start = steadyNs();
    while (index < total) {
        const std::int64_t elapsed = steadyNs() - start;
        const std::int64_t due = std::min<std::int64_t>(total, elapsed * points / 1000000000LL);
        batch.clear();
        while (index < due) {
            arp::rtdb::AnalogValue value;
            value.YCSIGNALID = index % points + 1;
            value.REALVALUE = static_cast<double>(index / points) + 0.25;
            value.STATUS = 0;
            value.CURRENTTIMETAG = 1700000000000LL + index / points * 1000;
            value.BREAKLIMIT = 0;
            batch.push_back(value);
            index += 1;
            if (batch.size() >= 1024) {
                db.updateYcImages(batch);
                batch.clear();
            }
        }
        db.updateYcImages(batch);
        if (elapsed >= nextProbeNs) {
            probe += 1;
            arp::rtdb::DigitalValue value;
            value.YXSIGNALID = 1;
            value.REALVALUE = static_cast<double>(probe);
            value.STATUS = 0;
            value.CURRENTTIMETAG = steadyNs();
            value.unacked = 0;
            db.updateYxImage(value);
            nextProbeNs = elapsed + kProbePeriodMs * 1000000LL;
        }
        QThread::msleep(2);
    }
    // 另外两个表各改一遍，核对遥信、遥脉的同步。
    for (int i = 2; i <= points; ++i) {
        arp::rtdb::DigitalValue digital;
        digital.YXSIGNALID = i;
        digital.REALVALUE = static_cast<double>(i % 2);
        digital.STATUS = i % 3 == 0 ? 0x80 : 0;
        digital.CURRENTTIMETAG = 1700000000000LL + i;
        digital.unacked = i % 5 == 0 ? 1 : 0;
        db.updateYxImage(digital);
        arp::rtdb::PowerValue power;
        power.YMSIGNALID = i;
        power.REALVALUE = 1000.5 + i;
        power.STATUS = 0;
        power.CURRENTTIMETAG = 1700000000000LL + i;
        db.writePower(power);
    }
    std::printf("load written=%lld probes=%lld\n", static_cast<long long>(total),
                static_cast<long long>(probe));
    std::fflush(stdout);
    db.close();
    return 0;
}

// 读一个实例的全部断面（ID 1..points），拼成可比较的字节串。
QByteArray dumpImage(const QString &instance, int points)
{
    RtdbMng &db = RtdbMng::instance();
    if (db.attachShared(instance.toStdString()) != arp::rtdb::kOk) {
        return QByteArray();
    }
    std::vector<std::int64_t> ids;
    for (int i = 1; i <= points; ++i) {
        ids.push_back(i);
    }
    std::vector<arp::rtdb::AnalogValue> analog;
    std::vector<arp::rtdb::DigitalValue> digital;
    std::vector<arp::rtdb::PowerValue> power;
    std::vector<bool> found;
    QByteArray out;
    db.readYcBatch(ids, &analog, &found);
    for (std::size_t i = 0; i < analog.size(); ++i) {
        out.append(found[i] ? 'Y' : 'N');
        out.append(reinterpret_cast<const char *>(&analog[i]), sizeof(analog[i]));
    }
    db.readYxBatch(ids, &digital, &found);
    for (std::size_t i = 0; i < digital.size(); ++i) {
        out.append(found[i] ? 'Y' : 'N');
        out.append(reinterpret_cast<const char *>(&digital[i]), sizeof(digital[i]));
    }
    db.readPowerBatch(ids, &power, &found);
    for (std::size_t i = 0; i < power.size(); ++i) {
        out.append(found[i] ? 'Y' : 'N');
        out.append(reinterpret_cast<const char *>(&power[i]), sizeof(power[i]));
    }
    db.close();
    return out;
}

int runCheck(int points, int seconds)
{
    const int base = allocatePortBlock(4);
    if (base < 0) {
        std::fprintf(stderr, "%s: no free loopback port block\n", kProgramName);
        return 1;
    }
    QTemporaryDir tempDir;
    const QString tag = QStringLiteral("%1_%2")
                            .arg(QCoreApplication::applicationPid())
                            .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
    const QString instanceA = QStringLiteral("sync_%1_a").arg(tag);
    const QString instanceB = QStringLiteral("sync_%1_b").arg(tag);
    const QString statusA = QDir(tempDir.path()).filePath(QStringLiteral("node_a.json"));
    const QString statusB = QDir(tempDir.path()).filePath(QStringLiteral("node_b.json"));
    std::printf("== sync points=%d (x3 tables) rate=%d/s seconds=%d\n", points, points, seconds);
    std::fflush(stdout);

    QProcess nodeA;
    QProcess nodeB;
    startNode(&nodeA, instanceA, QStringLiteral("node_a"), 1, 2, base, true, points, statusA);
    startNode(&nodeB, instanceB, QStringLiteral("node_b"), 2, 1, base, false, points, statusB);
    const bool roles = waitUntil([&]() {
        return readStatus(statusA).role == 1 && readStatus(statusB).role == 2;
    }, kStartWaitMs);
    expect(roles, "node_a is master and node_b standby");
    // 等启动时的全量同步结束：备机应用到的帧序号追上主机的确认。
    waitUntil([&]() {
        const NodeStatus a = readStatus(statusA);
        return counter(a, "framesSent") > 0 && counter(a, "ackedSeq") > 0
            && counter(readStatus(statusB), "appliedSeq") >= counter(a, "ackedSeq");
    }, kStartWaitMs);

    QProcess load;
    load.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    load.start(QCoreApplication::applicationFilePath(),
               QStringList() << QStringLiteral("--load") << QStringLiteral("--instance")
                             << instanceA << QStringLiteral("--points") << QString::number(points)
                             << QStringLiteral("--seconds") << QString::number(seconds));
    QByteArray loadOutput;
    const bool loadReady = load.waitForStarted(10000) && waitUntil([&]() {
        load.waitForReadyRead(10);
        loadOutput += load.readAllStandardOutput();
        return loadOutput.contains("READY\n");
    }, 10000);
    expect(loadReady, "load process attached the master segment");

    const NodeStatus before = readStatus(statusA);
    const NodeStatus standbyBefore = readStatus(statusB);
    RtdbMng &db = RtdbMng::instance();
    expect(db.attachShared(instanceB.toStdString()) == arp::rtdb::kOk,
           "controller attaches the standby segment");
    load.write("go\n");
    load.waitForBytesWritten(1000);
    const std::int64_t loadStart = steadyNs();
    std::vector<std::int64_t> lags;
    double lastProbe = 0.0;
    bool dropDone = false;
    while (load.state() != QProcess::NotRunning || steadyNs() - loadStart < 1000000000LL) {
        arp::rtdb::DigitalValue probe;
        if (db.readYx(1, &probe) && probe.REALVALUE != lastProbe && probe.CURRENTTIMETAG > 0) {
            lastProbe = probe.REALVALUE;
            lags.push_back(steadyNs() - probe.CURRENTTIMETAG);
        }
        const std::int64_t elapsed = steadyNs() - loadStart;
        // 负载进行到一半时让备机丢掉 5 个数据帧，备机发现缺号后请求重发。
        if (!dropDone && elapsed >= seconds * 500000000LL) {
            db.close();
            expect(sendNodeCommand(instanceB, PairCommandDropSyncFrames),
                   "drop command queued on the standby");
            db.attachShared(instanceB.toStdString());
            dropDone = true;
        }
        load.waitForReadyRead(0);
        loadOutput += load.readAllStandardOutput();
        QCoreApplication::processEvents();
        QThread::usleep(500);
    }
    const std::int64_t loadNs = steadyNs() - loadStart;
    db.close();
    loadOutput += load.readAllStandardOutput();
    const NodeStatus after = readStatus(statusA);
    const double loadSeconds = static_cast<double>(loadNs) / 1e9;
    const double bytesPerSecond
        = static_cast<double>(counter(after, "bytesSent") - counter(before, "bytesSent"))
        / loadSeconds;
    const double recordsPerSecond
        = static_cast<double>(counter(after, "deltaRecords") - counter(before, "deltaRecords"))
        / loadSeconds;
    const double framesPerSecond
        = static_cast<double>(counter(after, "framesSent") - counter(before, "framesSent"))
        / loadSeconds;

    // 负载停了以后等两边追平，再整表比较。
    QThread::msleep(500);
    bool same = false;
    QElapsedTimer settle;
    settle.start();
    while (!same && settle.elapsed() < 15000) {
        const QByteArray master = dumpImage(instanceA, points);
        const QByteArray standby = dumpImage(instanceB, points);
        same = !master.isEmpty() && master == standby;
        if (!same) {
            QThread::msleep(200);
        }
    }
    const qint64 settleMs = settle.elapsed();
    const NodeStatus masterEnd = readStatus(statusA);
    const NodeStatus standbyEnd = readStatus(statusB);

    std::printf("%s", loadOutput.constData());
    std::printf("%-22s %s (probe every %lld ms, bound %lld ms)\n", "sync.lag",
                percentiles(&lags).c_str(), static_cast<long long>(kProbePeriodMs),
                static_cast<long long>(kMaxProbeLagMs));
    std::printf("%-22s %.0f KB/s per plane, %.0f frames/s, %.0f delta records/s\n",
                "sync.bandwidth", bytesPerSecond / 1024.0, framesPerSecond, recordsPerSecond);
    std::printf("%-22s master: frames=%lld bytes=%lld deltaRecords=%lld checkFrames=%lld "
                "resent=%lld fullPasses=%lld ackedSeq=%lld\n",
                "sync.counters", counter(masterEnd, "framesSent"), counter(masterEnd, "bytesSent"),
                counter(masterEnd, "deltaRecords"), counter(masterEnd, "checkFrames"),
                counter(masterEnd, "resentFrames"), counter(masterEnd, "fullPasses"),
                counter(masterEnd, "ackedSeq"));
    std::printf("%-22s standby: applied=%lld records=%lld appliedSeq=%lld duplicates=%lld "
                "gapRequests=%lld jumps=%lld corrections=%lld busDupA=%lld busDupB=%lld\n",
                "sync.counters", counter(standbyEnd, "framesApplied"),
                counter(standbyEnd, "recordsApplied"), counter(standbyEnd, "appliedSeq"),
                counter(standbyEnd, "duplicateFrames"), counter(standbyEnd, "gapRequests"),
                counter(standbyEnd, "jumps"), counter(standbyEnd, "corrections"),
                counter(standbyEnd, "busDuplicatesA"), counter(standbyEnd, "busDuplicatesB"));
    std::printf("%-22s during load: corrections=%lld gapRequests=%lld jumps=%lld epochs=%lld\n",
                "sync.counters",
                counter(standbyEnd, "corrections") - counter(standbyBefore, "corrections"),
                counter(standbyEnd, "gapRequests") - counter(standbyBefore, "gapRequests"),
                counter(standbyEnd, "jumps") - counter(standbyBefore, "jumps"),
                counter(standbyEnd, "epochsSeen"));
    const qint64 scans = std::max<qint64>(1, counter(masterEnd, "scans"));
    std::printf("%-22s master scan of %d points: average %.1f ms, longest %.1f ms\n",
                "sync.scan", points * 3,
                static_cast<double>(counter(masterEnd, "scanTotalUs")) / scans / 1000.0,
                static_cast<double>(counter(masterEnd, "scanMaxUs")) / 1000.0);
    std::printf("%-22s images equal after %lld ms\n", "sync.converge",
                static_cast<long long>(settleMs));
    std::fflush(stdout);

    const long long expectedProbes = static_cast<long long>(seconds) * 1000 / kProbePeriodMs;
    expect(load.exitCode() == 0 && loadOutput.contains("load written="), "load finished");
    expect(static_cast<long long>(lags.size()) >= expectedProbes * 6 / 10,
           "most probes observed on the standby (" + std::to_string(lags.size()) + " of about "
               + std::to_string(expectedProbes) + ")");
    std::vector<std::int64_t> sorted = lags;
    std::sort(sorted.begin(), sorted.end());
    expect(!sorted.empty() && sorted[sorted.size() / 2] <= kMaxProbeLagMs * 1000000LL,
           "median probe lag within the bound");
    expect(same, "master and standby images are equal after the load");
    expect(counter(standbyEnd, "busDuplicatesA") + counter(standbyEnd, "busDuplicatesB") > 0,
           "the A/B copies were deduplicated by the bus");
    expect(counter(standbyEnd, "epochsSeen") == 1, "one master epoch seen by the standby");
    expect(counter(standbyEnd, "corrections") == counter(standbyBefore, "corrections"),
           "periodic check found no divergence during the load");
    expect(counter(standbyEnd, "gapRequests") > counter(standbyBefore, "gapRequests")
               && counter(masterEnd, "resentFrames") > counter(before, "resentFrames"),
           "dropped frames were requested and resent");
    expect(readStatus(statusA).role == 1 && readStatus(statusB).role == 2, "roles unchanged");

    stopNode(&nodeA, instanceA);
    stopNode(&nodeB, instanceB);
    if (g_failed == 0) {
        std::printf("%s: all checks passed\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s: %d check(s) failed\n", kProgramName, g_failed);
    return 1;
}

int readInt(const arp::core::Cli &cli, const char *name, int fallback)
{
    if (!cli.has(name)) {
        return fallback;
    }
    return std::atoi(cli.value(name).c_str());
}

}  // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgramName,
                       "用法：arp_standby_sync_check [--points N] [--seconds S]\n"
                       "双机实时断面同步（增量 + 分片校核）的自检：同步滞后、带宽、双网去重、丢帧补齐、"
                       "两边断面一致。");
    cli.addOption("points", true, "每个断面表的点数，缺省 5000；完整规模用 100000（每秒全变一次）");
    cli.addOption("seconds", true, "负载秒数，缺省 6");
    const char *internal[] = {"node",          "load",         "instance",     "name",
                              "master-name",   "host-prop",    "peer-prop",    "port-local-a",
                              "port-peer-a",   "port-local-b", "port-peer-b",  "status-file"};
    for (const char *name : internal) {
        const bool flag = std::strcmp(name, "node") == 0 || std::strcmp(name, "load") == 0;
        cli.addOption(name, !flag, "内部使用");
    }
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    const int points = std::max(10, readInt(cli, "points", 5000));
    const int seconds = std::max(2, readInt(cli, "seconds", 6));
    if (cli.has("node")) {
        StandbyPairNode node(StandbyPairNode::optionsFromArguments(QCoreApplication::arguments()));
        return node.run();
    }
    if (cli.has("load")) {
        return runLoad(QString::fromStdString(cli.value("instance")), points, seconds);
    }
    return runCheck(points, seconds);
}
