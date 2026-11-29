// arp_front_capacity_check：前置写实时库因容量被拒时的日志。返回 0 表示全部通过。
//
// 父进程以 --child 再起一次自己。子进程在进程内建一个只有 2 个遥测点、遥测队列 8 条的实时库，
// 经 RtdbSink 写 4 个不同的遥测点：后两个没有空槽。父进程读子进程的标准错误，要求：
//   - 有「实时库容量不够」，写出了上限 2 和第一个写不进的点 3；
//   - 一分钟内同一种问题只报一次（点 4 不再报）；
//   - 子进程的拒绝计数是 2。
// 只用进程内实时库和子进程的管道，没有机器级资源。

#include "arp/front/rtdb_sink.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QProcess>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <cstdio>

namespace {

const char kProgramName[] = "arp_front_capacity_check";
const int kChildTimeoutMs = 20000;

int runChild()
{
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 2;
    capacity.ycQueue = 8;
    if (db.open(capacity) != arp::rtdb::kOk) {
        std::fprintf(stderr, "%s: in-process realtime database not opened\n", kProgramName);
        return 1;
    }
    arp::front::RtdbSink sink(&db);
    for (std::int64_t id = 1; id <= 4; ++id) {
        sink.writeAnalog(id, 1.0, 0, 0);
    }
    std::printf("rejected=%d\n", sink.rejectedCount());
    db.close();
    return 0;
}

// P2-1 回归：SOE 队列满（容量 4）时，超出的 SOE 暂存有界重试缓冲并在队列腾出后按 FIFO 全部补刷。
bool checkSoeRetryBuffer()
{
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity capacity;
    capacity.digitalPoints = 16;
    capacity.soeQueue = 4;
    if (db.open(capacity) != arp::rtdb::kOk) {
        return false;
    }
    arp::front::RtdbSink sink(&db);
    for (int i = 1; i <= 7; ++i) {
        sink.writeSoe(100 + i, 1.0, 0, 1700000000000LL + i * 10);
    }
    const int buffered = sink.pendingSoeCount();
    int received = 0;
    bool orderOk = true;
    arp::rtdb::SoeValue soe = arp::rtdb::SoeValue();
    while (db.popSoe(&soe)) {
        ++received;
        if (soe.YXSIGNALID != 100 + received) {
            orderOk = false;
        }
    }
    const int flushed = sink.flushPendingSoe();
    while (db.popSoe(&soe)) {
        ++received;
        if (soe.YXSIGNALID != 100 + received) {
            orderOk = false;
        }
    }
    const int left = sink.pendingSoeCount();
    db.close();
    return buffered == 3 && flushed == 3 && received == 7 && orderOk && left == 0;
}

int countOf(const QString& text, const QString& part)
{
    return text.count(part);
}

}  // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf("Usage: %s\nChecks that arp_front logs a capacity problem when the realtime "
                    "database has no free slot.\n",
                    kProgramName);
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        std::printf("%s 2.01beta\n", kProgramName);
        return 0;
    }
    if (args.contains(QStringLiteral("--child"))) {
        return runChild();
    }

    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), QStringList() << QStringLiteral("--child"));
    if (!child.waitForFinished(kChildTimeoutMs)) {
        child.kill();
        child.waitForFinished(kChildTimeoutMs);
        std::fprintf(stderr, "%s: FAIL child did not finish\n", kProgramName);
        return 1;
    }
    const QString out = QString::fromUtf8(child.readAllStandardOutput());
    const QString err = QString::fromUtf8(child.readAllStandardError());
    int failed = 0;
    struct Expectation {
        bool ok;
        const char* name;
    } expectations[] = {
        {child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, "child exits 0"},
        {err.contains(QStringLiteral("arp_front: 实时库容量不够：遥测点数已到上限 2，点 3 写不进")),
         "capacity problem logged with the limit and the point"},
        {countOf(err, QStringLiteral("实时库容量不够")) == 1, "the same problem is logged once"},
        {out.contains(QStringLiteral("rejected=2")), "both rejected writes counted"},
        {checkSoeRetryBuffer(),
         "overflowed SOE entries buffered and flushed in FIFO order without loss"},
    };
    for (const Expectation& expectation : expectations) {
        if (!expectation.ok) {
            std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, expectation.name);
            failed += 1;
        }
    }
    if (failed != 0) {
        const QByteArray text = err.toUtf8();
        std::fprintf(stderr, "%s: child stderr:\n%s\n", kProgramName, text.constData());
        return 1;
    }
    std::printf("%s: all %d checks passed\n", kProgramName,
                static_cast<int>(sizeof(expectations) / sizeof(expectations[0])));
    return 0;
}
