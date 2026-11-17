// arp_rtdb_perf_check：实时库性能基准。自带数据，不依赖外部库和网络。返回 0 表示核对通过。
//
// 一、进程内后端，单线程：N 个遥测点各调用一次 writeYc、popYc、updateYcImage、readYc，
//     再按每批 1024 个调用 readYcBatch，重复 R 轮。报告每次调用耗时的分位数和吞吐。
//     核对：出队顺序、值与写入一致，回写的品质读得回来。
// 二、共享段，三个进程同时跑 S 秒：
//     本进程建段，扮演 scada：每 20 毫秒把遥测队列取空，每条都回写断面。缺省与 arp_scada 的
//     pumpAnalog 一样每批 256 条（popYcBatch、updateYcImages），--consumer-batch 1 改为逐条
//     popYc、updateYcImage；
//     子进程 --role writer 扮演前置：每秒把 N 个点各写一次 writeYc，均匀铺开；队列满被拒的那条
//     记为拒绝，不重试（前置的 RtdbSink 也是丢弃）；
//     子进程 --role reader 扮演历史存储：每秒逐点 readYc 读一遍断面。
//     报告前置每次写入的耗时与拒绝数、端到端时延（前置写入到 scada 取出）、scada 每次出队与回写的
//     耗时、历史存储读一遍断面的耗时。核对：scada 取到的条数等于前置写成功的条数；没有拒绝时
//     每个点断面上的最后值正确。
//
// 缺省是短模式（N=5000，S=2，ctest 用）；--points 100000 跑完整规模（厂站 10 万测点、秒级变化）。
// 实例名带进程号和随机后缀，多个 worktree 同时跑不会撞名；结束时子进程先退出，本进程最后释放段。
// 时间用 std::chrono::steady_clock（Linux 是 CLOCK_MONOTONIC，Windows 是 QPC，跨进程同一时基）。
// 每次计时本身有几十纳秒开销，已包含在数字里。

#include "arp/rtdb/rtdb_mng.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QThread>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

using arp::rtdb::AnalogValue;
using arp::rtdb::Capacity;
using arp::rtdb::RtdbMng;
using arp::rtdb::WriteStatus;
using arp::rtdb::kOk;
using arp::rtdb::kQueueFull;
using arp::rtdb::kQueueYc;

const char kProgramName[] = "arp_rtdb_perf_check";
const int kBatchSize = 1024;
// scada 主循环每轮之间睡 20 毫秒（scada_process.cpp 的 run）。
const int kConsumerSleepMs = 20;
const int kChildStartMs = 10000;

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

void report(const char *name, std::vector<std::int64_t> *samples, std::int64_t totalNs,
            std::int64_t ops)
{
    const double rate = totalNs > 0 ? static_cast<double>(ops) * 1e9 / static_cast<double>(totalNs)
                                     : 0.0;
    std::printf("%-28s rate=%-9s %s\n", name, formatRate(rate).c_str(),
                percentiles(samples).c_str());
    std::fflush(stdout);
}

int failures = 0;

void expect(bool condition, const std::string &what)
{
    if (!condition) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, what.c_str());
        failures += 1;
    }
}

AnalogValue analogOf(std::int64_t id, double value, std::int64_t status, std::int64_t time)
{
    AnalogValue v;
    v.YCSIGNALID = id;
    v.REALVALUE = value;
    v.STATUS = status;
    v.CURRENTTIMETAG = time;
    v.BREAKLIMIT = 0;
    return v;
}

struct Options {
    int points = 5000;
    int seconds = 2;
    int rounds = 3;
    int queue = 0;
    int slotCount = 0;
    int consumerBatch = 256;
    bool inprocOnly = false;
    std::string role;
    std::string instance;
};

// 一、进程内后端，单线程。
void runInproc(const Options &options)
{
    const int n = options.points;
    Capacity capacity;
    capacity.analogPoints = options.slotCount;
    capacity.ycQueue = n;
    RtdbMng &db = RtdbMng::instance();
    if (db.open(capacity) != kOk) {
        expect(false, "inproc open");
        return;
    }
    std::printf("== inproc points=%d slots=%d rounds=%d\n", n, options.slotCount, options.rounds);
    std::vector<std::int64_t> writeNs, popNs, updateNs, readNs, batchNs;
    std::int64_t writeTotal = 0, popTotal = 0, updateTotal = 0, readTotal = 0, batchTotal = 0;
    std::vector<std::int64_t> ids;
    for (int i = 0; i < n; ++i) {
        ids.push_back(i + 1);
    }
    std::vector<AnalogValue> batchOut;
    std::vector<bool> batchFound;
    for (int round = 0; round < options.rounds; ++round) {
        const double base = static_cast<double>(round) * n;
        std::int64_t start = steadyNs();
        for (int i = 0; i < n; ++i) {
            const std::int64_t t0 = steadyNs();
            const WriteStatus status = db.writeYc(analogOf(i + 1, base + i, 0, i));
            writeNs.push_back(steadyNs() - t0);
            if (status != kOk) {
                expect(false, "inproc writeYc status " + std::to_string(status));
                db.close();
                return;
            }
        }
        writeTotal += steadyNs() - start;

        start = steadyNs();
        bool ordered = true;
        for (int i = 0; i < n; ++i) {
            AnalogValue out;
            const std::int64_t t0 = steadyNs();
            const bool popped = db.popYc(&out);
            popNs.push_back(steadyNs() - t0);
            ordered = ordered && popped && out.YCSIGNALID == i + 1 && out.REALVALUE == base + i;
        }
        popTotal += steadyNs() - start;
        expect(ordered, "inproc popYc order and values");

        start = steadyNs();
        for (int i = 0; i < n; ++i) {
            const std::int64_t t0 = steadyNs();
            db.updateYcImage(analogOf(i + 1, base + i, 1, i));
            updateNs.push_back(steadyNs() - t0);
        }
        updateTotal += steadyNs() - start;

        start = steadyNs();
        bool readBack = true;
        for (int i = 0; i < n; ++i) {
            AnalogValue out;
            const std::int64_t t0 = steadyNs();
            const bool found = db.readYc(i + 1, &out);
            readNs.push_back(steadyNs() - t0);
            readBack = readBack && found && out.STATUS == 1 && out.REALVALUE == base + i;
        }
        readTotal += steadyNs() - start;
        expect(readBack, "inproc readYc after updateYcImage");

        start = steadyNs();
        for (int from = 0; from < n; from += kBatchSize) {
            const int count = std::min(kBatchSize, n - from);
            const std::vector<std::int64_t> chunk(ids.begin() + from, ids.begin() + from + count);
            const std::int64_t t0 = steadyNs();
            const int hits = db.readYcBatch(chunk, &batchOut, &batchFound);
            batchNs.push_back(steadyNs() - t0);
            expect(hits == count, "inproc readYcBatch hits");
        }
        batchTotal += steadyNs() - start;
    }
    const std::int64_t ops = static_cast<std::int64_t>(n) * options.rounds;
    report("inproc.writeYc", &writeNs, writeTotal, ops);
    report("inproc.popYc", &popNs, popTotal, ops);
    report("inproc.updateYcImage", &updateNs, updateTotal, ops);
    report("inproc.readYc", &readNs, readTotal, ops);
    std::printf("%-28s rate=%-9s per-batch(%d) ", "inproc.readYcBatch",
                formatRate(batchTotal > 0 ? static_cast<double>(ops) * 1e9 / batchTotal : 0.0)
                    .c_str(),
                kBatchSize);
    std::printf("%s\n", percentiles(&batchNs).c_str());
    db.close();
}

// 子进程：附着后打印 READY，等父进程在标准输入给一行再开始。
bool attachAndWait(const Options &options)
{
    RtdbMng &db = RtdbMng::instance();
    const WriteStatus status = db.attachShared(options.instance);
    if (status != kOk) {
        std::fprintf(stderr, "%s: %s attach status=%d\n", kProgramName, options.role.c_str(),
                     static_cast<int>(status));
        return false;
    }
    std::printf("READY\n");
    std::fflush(stdout);
    char line[16];
    if (std::fgets(line, sizeof(line), stdin) == nullptr) {
        db.close();
        return false;
    }
    return true;
}

// 前置：每秒把 N 个点各写一次，均匀铺开。第 k 条写第 (k mod N)+1 号点，值为它所在的秒序号。
int runWriter(const Options &options)
{
    if (!attachAndWait(options)) {
        return 1;
    }
    RtdbMng &db = RtdbMng::instance();
    const std::int64_t n = options.points;
    const std::int64_t total = n * options.seconds;
    std::vector<std::int64_t> callNs;
    callNs.reserve(static_cast<std::size_t>(total));
    std::int64_t sent = 0, rejected = 0, other = 0, index = 0;
    const std::int64_t start = steadyNs();
    while (index < total) {
        std::int64_t due = (steadyNs() - start) * n / 1000000000LL;
        if (due > total) {
            due = total;
        }
        if (index >= due) {
            QThread::usleep(200);
            continue;
        }
        while (index < due) {
            const std::int64_t t0 = steadyNs();
            const WriteStatus status
                = db.writeYc(analogOf(index % n + 1, static_cast<double>(index / n), 0, t0));
            callNs.push_back(steadyNs() - t0);
            if (status == kOk) {
                sent += 1;
            } else if (status == kQueueFull) {
                rejected += 1;
            } else {
                other += 1;
            }
            index += 1;
        }
    }
    const std::int64_t elapsed = steadyNs() - start;
    std::printf("writer sent=%lld rejected=%lld other=%lld\n", static_cast<long long>(sent),
                static_cast<long long>(rejected), static_cast<long long>(other));
    std::printf("%-28s rate=%-9s %s\n", "shared.front.writeYc",
                formatRate(static_cast<double>(total) * 1e9 / static_cast<double>(elapsed)).c_str(),
                percentiles(&callNs).c_str());
    std::fflush(stdout);
    db.close();
    return 0;
}

// 历史存储：每秒逐点 readYc 读一遍断面。
int runReader(const Options &options)
{
    if (!attachAndWait(options)) {
        return 1;
    }
    RtdbMng &db = RtdbMng::instance();
    std::vector<std::int64_t> callNs, sweepNs;
    const std::int64_t start = steadyNs();
    for (int second = 0; second < options.seconds; ++second) {
        const std::int64_t sweepStart = steadyNs();
        for (int i = 0; i < options.points; ++i) {
            AnalogValue out;
            const std::int64_t t0 = steadyNs();
            db.readYc(i + 1, &out);
            callNs.push_back(steadyNs() - t0);
        }
        sweepNs.push_back(steadyNs() - sweepStart);
        const std::int64_t next = start + static_cast<std::int64_t>(second + 1) * 1000000000LL;
        while (steadyNs() < next) {
            QThread::msleep(1);
        }
    }
    std::printf("%-28s %s\n", "shared.hisstore.sweep", percentiles(&sweepNs).c_str());
    std::printf("%-28s %s\n", "shared.hisstore.readYc", percentiles(&callNs).c_str());
    std::fflush(stdout);
    db.close();
    return 0;
}

bool startChild(QProcess *child, const Options &options, const QString &role)
{
    QStringList arguments;
    arguments << QStringLiteral("--role") << role << QStringLiteral("--instance")
              << QString::fromStdString(options.instance) << QStringLiteral("--points")
              << QString::number(options.points) << QStringLiteral("--seconds")
              << QString::number(options.seconds);
    child->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    child->start(QCoreApplication::applicationFilePath(), arguments);
    if (!child->waitForStarted(kChildStartMs)) {
        return false;
    }
    QByteArray output;
    QElapsedTimer clock;
    clock.start();
    // Windows 上子进程的标准输出是文本模式，"READY\n" 写出来是 "READY\r\n"，两种行尾都认。
    while (!output.contains("READY\n") && !output.contains("READY\r\n")) {
        if (clock.elapsed() > kChildStartMs || child->state() == QProcess::NotRunning) {
            return false;
        }
        child->waitForReadyRead(50);
        output += child->readAllStandardOutput();
    }
    return true;
}

void stopChild(QProcess *child)
{
    if (child->state() != QProcess::NotRunning) {
        child->kill();
        child->waitForFinished(5000);
    }
}

long long fieldOf(const QByteArray &text, const char *key)
{
    const QByteArray token = QByteArray(key) + '=';
    const int at = text.indexOf(token);
    if (at < 0) {
        return -1;
    }
    int end = at + token.size();
    while (end < text.size() && text.at(end) >= '0' && text.at(end) <= '9') {
        end += 1;
    }
    return text.mid(at + token.size(), end - at - token.size()).toLongLong();
}

// 二、共享段，三个进程。
void runShared(Options options)
{
    const int n = options.points;
    options.instance = "perf" + std::to_string(QCoreApplication::applicationPid()) + "x"
        + QString::number(QRandomGenerator::global()->generate(), 16).toStdString();
    Capacity capacity;
    capacity.analogPoints = options.slotCount;
    capacity.ycQueue = options.queue;
    RtdbMng &db = RtdbMng::instance();
    const WriteStatus created = db.createShared(options.instance, capacity);
    if (created != kOk) {
        expect(false, "createShared status " + std::to_string(created));
        return;
    }
    std::printf("== shared points=%d slots=%d queue=%d seconds=%d consumerBatch=%d\n", n,
                options.slotCount, options.queue, options.seconds, options.consumerBatch);
    std::fflush(stdout);

    QProcess writer;
    QProcess reader;
    if (!startChild(&writer, options, QStringLiteral("writer"))
        || !startChild(&reader, options, QStringLiteral("reader"))) {
        expect(false, "children start");
        stopChild(&writer);
        stopChild(&reader);
        db.close();
        return;
    }
    writer.write("go\n");
    reader.write("go\n");
    writer.waitForBytesWritten(1000);
    reader.waitForBytesWritten(1000);

    std::vector<std::int64_t> e2eNs, popNs, updateNs, tickNs;
    e2eNs.reserve(static_cast<std::size_t>(n) * options.seconds);
    std::vector<double> lastValue(static_cast<std::size_t>(n) + 1, -1.0);
    std::vector<AnalogValue> batch;
    std::vector<AnalogValue> images;
    std::int64_t popped = 0;
    int maxDepth = 0;
    QByteArray writerOutput;
    const std::int64_t deadline = steadyNs() + (options.seconds + 60) * 1000000000LL;
    for (;;) {
        const int depth = db.queueCount(kQueueYc);
        maxDepth = std::max(maxDepth, depth);
        const std::int64_t tickStart = steadyNs();
        if (options.consumerBatch <= 1) {
            for (;;) {
                AnalogValue value;
                std::int64_t t0 = steadyNs();
                if (!db.popYc(&value)) {
                    break;
                }
                const std::int64_t t1 = steadyNs();
                popNs.push_back(t1 - t0);
                e2eNs.push_back(t1 - value.CURRENTTIMETAG);
                AnalogValue image = value;
                image.STATUS = 0;
                t0 = steadyNs();
                db.updateYcImage(image);
                updateNs.push_back(steadyNs() - t0);
                if (value.YCSIGNALID >= 1 && value.YCSIGNALID <= n) {
                    lastValue[static_cast<std::size_t>(value.YCSIGNALID)] = value.REALVALUE;
                }
                popped += 1;
            }
        } else {
            for (;;) {
                batch.clear();
                std::int64_t t0 = steadyNs();
                if (db.popYcBatch(&batch, options.consumerBatch) == 0) {
                    break;
                }
                const std::int64_t t1 = steadyNs();
                popNs.push_back(t1 - t0);
                images.clear();
                for (std::size_t i = 0; i < batch.size(); ++i) {
                    const AnalogValue &value = batch[i];
                    e2eNs.push_back(t1 - value.CURRENTTIMETAG);
                    images.push_back(value);
                    images.back().STATUS = 0;
                    if (value.YCSIGNALID >= 1 && value.YCSIGNALID <= n) {
                        lastValue[static_cast<std::size_t>(value.YCSIGNALID)] = value.REALVALUE;
                    }
                }
                t0 = steadyNs();
                db.updateYcImages(images);
                updateNs.push_back(steadyNs() - t0);
                popped += static_cast<std::int64_t>(batch.size());
            }
        }
        tickNs.push_back(steadyNs() - tickStart);
        QCoreApplication::processEvents();
        writerOutput += writer.readAllStandardOutput();
        if (writer.state() == QProcess::NotRunning && db.queueCount(kQueueYc) == 0) {
            break;
        }
        if (steadyNs() > deadline) {
            expect(false, "shared run did not finish in time");
            break;
        }
        QThread::msleep(kConsumerSleepMs);
    }
    writerOutput += writer.readAllStandardOutput();
    reader.waitForFinished(30000);
    const QByteArray readerOutput = reader.readAllStandardOutput();
    stopChild(&writer);
    stopChild(&reader);

    std::fwrite(writerOutput.constData(), 1, static_cast<std::size_t>(writerOutput.size()), stdout);
    std::fwrite(readerOutput.constData(), 1, static_cast<std::size_t>(readerOutput.size()), stdout);
    std::printf("%-28s %s\n", "shared.e2e(write->pop)", percentiles(&e2eNs).c_str());
    const char *popName = options.consumerBatch <= 1 ? "shared.scada.popYc" : "shared.scada.popYcBatch";
    const char *updateName
        = options.consumerBatch <= 1 ? "shared.scada.updateYcImage" : "shared.scada.updateYcImages";
    std::printf("%-28s %s\n", popName, percentiles(&popNs).c_str());
    std::printf("%-28s %s\n", updateName, percentiles(&updateNs).c_str());
    std::printf("%-28s %s maxDepth=%d\n", "shared.scada.drainTick", percentiles(&tickNs).c_str(),
                maxDepth);
    std::fflush(stdout);

    const long long sent = fieldOf(writerOutput, "sent");
    const long long rejected = fieldOf(writerOutput, "rejected");
    expect(sent >= 0 && rejected >= 0, "writer result line");
    expect(sent == popped, "scada popped " + std::to_string(popped) + " of "
                               + std::to_string(sent) + " written");
    expect(readerOutput.contains("shared.hisstore.sweep"), "reader result line");
    if (rejected == 0) {
        bool lastOk = true;
        for (int i = 1; i <= n; ++i) {
            AnalogValue out;
            lastOk = lastOk && db.readYc(i, &out) && out.REALVALUE == options.seconds - 1
                && lastValue[static_cast<std::size_t>(i)] == options.seconds - 1;
        }
        expect(lastOk, "last value of every point after the run");
    }
    db.close();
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
    arp::core::Cli cli(kProgramName, "用法：arp_rtdb_perf_check [选项]\n"
                                     "实时库性能基准：进程内单线程，以及前置、scada、历史存储三个进程"
                                     "同时读写共享段。");
    cli.addOption("points", true, "遥测点数，缺省 5000（短模式）；完整规模用 100000");
    cli.addOption("seconds", true, "共享段一节跑的秒数，缺省 2");
    cli.addOption("rounds", true, "进程内一节重复的轮数，缺省 3");
    cli.addOption("queue", true, "遥测队列深度，缺省为点数的一半（至少 1024）");
    cli.addOption("slots", true, "遥测断面槽数，缺省等于点数（arp_rtdbmng --analog 按点数给时）");
    cli.addOption("consumer-batch", true,
                  "scada 每批出队与回写的条数，缺省 256（与 arp_scada 相同）；1 为逐条");
    cli.addOption("inproc-only", false, "只跑进程内一节");
    cli.addOption("role", true, "内部使用：子进程角色 writer 或 reader");
    cli.addOption("instance", true, "内部使用：子进程附着的实例名");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    Options options;
    if (!readInt(cli, "points", 1, &options.points) || !readInt(cli, "seconds", 1, &options.seconds)
        || !readInt(cli, "rounds", 1, &options.rounds) || !readInt(cli, "queue", 1, &options.queue)
        || !readInt(cli, "slots", 1, &options.slotCount)
        || !readInt(cli, "consumer-batch", 1, &options.consumerBatch)) {
        return arp::core::kExitUsage;
    }
    if (options.queue == 0) {
        options.queue = std::max(1024, options.points / 2);
    }
    if (options.slotCount == 0) {
        options.slotCount = options.points;
    }
    if (options.slotCount < options.points) {
        std::fprintf(stderr, "%s: --slots must be >= --points\n", kProgramName);
        return arp::core::kExitUsage;
    }
    options.inprocOnly = cli.has("inproc-only");
    options.role = cli.value("role");
    options.instance = cli.value("instance");
    if (options.role == "writer") {
        return runWriter(options);
    }
    if (options.role == "reader") {
        return runReader(options);
    }
    if (!options.role.empty()) {
        std::fprintf(stderr, "%s: unknown --role %s\n", kProgramName, options.role.c_str());
        return arp::core::kExitUsage;
    }

    runInproc(options);
    if (!options.inprocOnly) {
        runShared(options);
    }
    if (failures != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgramName, failures);
        return 1;
    }
    std::printf("%s: all checks passed\n", kProgramName);
    return 0;
}
