// arp_rtdb_cursor_check：只读游标自检。返回 0 表示全部通过。
//
// 父进程建共享段，两个读者各持一个游标。子进程（--child 模式）写入四条 SOE。
// 两个读者各自完整读到这四条。父进程再写八条、用 popSoe 出队（与 scada 的消费一样），
// 读者 B 在出队前读完这八条，不丢；再写八条，读者 A 落后了整整一圈，应报告丢失 8 条，
// 并从仍然有效的最老一条读起。出队的顺序始终是先进先出，不受读者影响。

#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using arp::rtdb::Capacity;
using arp::rtdb::QueueCursor;
using arp::rtdb::RtdbMng;
using arp::rtdb::SoeValue;
using arp::rtdb::kOk;

const char kProgramName[] = "arp_rtdb_cursor_check";
const char kProgramVersion[] = "2.01beta";
const int kChildTimeoutMs = 15000;
const int kQueueDepth = 8;

int g_failed = 0;

void expectTrue(bool cond, const char *name)
{
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char *name)
{
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n",
                     kProgramName, name, actual, expected);
        g_failed += 1;
    }
}

SoeValue makeSoe(std::int64_t id)
{
    SoeValue value;
    value.YXSIGNALID = id;
    value.REALVALUE = 1.0;
    value.STATUS = 0;
    value.CURRENTTIMETAG = 1700000000000LL + id;
    return value;
}

Capacity checkCapacity()
{
    Capacity capacity;
    capacity.analogPoints = 4;
    capacity.digitalPoints = 4;
    capacity.ycQueue = kQueueDepth;
    capacity.yxQueue = kQueueDepth;
    capacity.soeQueue = kQueueDepth;
    capacity.commandQueue = 4;
    return capacity;
}

// 子进程：附着段，写入四条 SOE。
int runChild(const std::string &instance)
{
    RtdbMng &db = RtdbMng::instance();
    if (db.attachShared(instance) != kOk) {
        std::fprintf(stderr, "%s: child attach failed\n", kProgramName);
        return 2;
    }
    for (std::int64_t id = 0; id < 4; ++id) {
        if (db.writeSoe(makeSoe(id)) != kOk) {
            std::fprintf(stderr, "%s: child writeSoe failed\n", kProgramName);
            db.close();
            return 3;
        }
    }
    db.close();
    return 0;
}

// 检查一批读到的 SOE 是否恰好是 first 起的 count 条，编号连续。
void expectIds(const std::vector<SoeValue> &values, std::int64_t first, int count,
               const char *name)
{
    expectEq(static_cast<long long>(values.size()), count, name);
    for (int i = 0; i < count && i < static_cast<int>(values.size()); ++i) {
        if (values[static_cast<std::size_t>(i)].YXSIGNALID != first + i) {
            std::fprintf(stderr, "%s: FAIL %s at %d\n", kProgramName, name, i);
            g_failed += 1;
            return;
        }
    }
}

int runParent()
{
    const QString instance = QStringLiteral("cursor_check_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
    const std::string name = instance.toStdString();
    RtdbMng &db = RtdbMng::instance();
    expectTrue(db.createShared(name, checkCapacity()) == kOk, "parent creates the segment");

    // 两个读者都从最老的位置起读。
    QueueCursor readerA;
    QueueCursor readerB;

    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(),
                QStringList() << QStringLiteral("--child") << instance);
    expectTrue(child.waitForStarted(5000), "child starts");
    expectTrue(child.waitForFinished(kChildTimeoutMs), "child finishes");
    expectEq(child.exitCode(), 0, "child exit code");

    // 1. 子进程写的四条，两个读者各自完整读到。
    std::vector<SoeValue> values;
    std::uint64_t lost = 0;
    expectEq(db.readSoeSince(&readerA, &values, kQueueDepth, &lost), 4, "reader A reads 4");
    expectIds(values, 0, 4, "reader A sees ids 0..3 in order");
    expectEq(static_cast<long long>(lost), 0, "reader A loses nothing");
    expectEq(db.readSoeSince(&readerB, &values, kQueueDepth, &lost), 4, "reader B reads 4");
    expectIds(values, 0, 4, "reader B sees ids 0..3 in order");
    expectEq(static_cast<long long>(lost), 0, "reader B loses nothing");

    // 出队前先把子进程写的四条按 scada 的方式取走，给后面的八条腾出位置。
    SoeValue popped = makeSoe(0);
    for (std::int64_t id = 0; id < 4; ++id) {
        expectTrue(db.popSoe(&popped), "scada pops the child's entries");
        expectEq(popped.YXSIGNALID, id, "scada pops ids 0..3 in order");
    }

    // 2. 父进程写八条，读者 B 在出队前读完，不丢。
    for (std::int64_t id = 4; id < 4 + kQueueDepth; ++id) {
        expectTrue(db.writeSoe(makeSoe(id)) == kOk, "parent writes ids 4..11");
    }
    expectEq(db.readSoeSince(&readerB, &values, kQueueDepth, &lost), kQueueDepth,
             "reader B reads the eight new entries");
    expectIds(values, 4, kQueueDepth, "reader B sees ids 4..11 in order");
    expectEq(static_cast<long long>(lost), 0, "reader B loses nothing while keeping up");

    // 3. 出队（scada 的消费）不受读者影响：先进先出，队列空。
    for (std::int64_t id = 4; id < 4 + kQueueDepth; ++id) {
        expectTrue(db.popSoe(&popped), "scada pops an entry");
        expectEq(popped.YXSIGNALID, id, "scada pops in FIFO order");
    }
    expectEq(db.soeCount(), 0, "queue drained by the consumer");

    // 4. 再写八条。读者 A 还停在 4，已落后整整一圈：报告丢了 8 条，并从最老的一条读起。
    for (std::int64_t id = 12; id < 12 + kQueueDepth; ++id) {
        expectTrue(db.writeSoe(makeSoe(id)) == kOk, "parent writes ids 12..19");
    }
    lost = 0;
    expectEq(db.readSoeSince(&readerA, &values, kQueueDepth, &lost), kQueueDepth,
             "reader A reads the surviving entries");
    // 读者 A 读到了位置 3，下一条是 4；队列已推到 20，最老有效位置是 12，跳过 4..11 共 8 条。
    expectEq(static_cast<long long>(lost), 8, "reader A reports the overwritten entries");
    expectIds(values, 12, kQueueDepth, "reader A sees ids 12..19 after the gap");

    // 读者 B 一直跟得上，没有丢失。
    lost = 0;
    expectEq(db.readSoeSince(&readerB, &values, kQueueDepth, &lost), kQueueDepth,
             "reader B reads the new entries");
    expectEq(static_cast<long long>(lost), 0, "reader B still loses nothing");

    // 5. 出队仍然照常：读者读走的不影响队列里的记录。
    for (std::int64_t id = 12; id < 12 + kQueueDepth; ++id) {
        expectTrue(db.popSoe(&popped), "scada still pops after the readers");
        expectEq(popped.YXSIGNALID, id, "scada pops ids 12..19 in order");
    }
    db.close();

    if (g_failed == 0) {
        std::printf("%s ok\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    return 1;
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "只读游标自检：两个读者各自读到，落后时报告丢失条数，出队不受影响。"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption childOption(QStringLiteral("child"),
                                   QStringLiteral("内部使用：以子进程身份写入"),
                                   QStringLiteral("instance"));
    childOption.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(childOption);
    if (!parser.parse(QCoreApplication::arguments())) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        const QByteArray text = parser.helpText().toUtf8();
        std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        parser.showVersion();
    }
    if (parser.isSet(childOption)) {
        return runChild(parser.value(childOption).toStdString());
    }
    return runParent();
}
