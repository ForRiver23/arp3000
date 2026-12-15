// arp_rtdb_lock_check：共享段持锁超时与接管的故障注入自检。返回 0 表示全部通过。
//
// 父进程建实例并写数据，三个场景依次用子进程持锁，子进程按段内布局直接操作锁字：
//   1. 持锁者活着、只是慢（持锁 1.5 秒后放锁）：父进程等待后写入成功，不发生接管。
//   2. 持锁者崩溃，且队列写到一半（尾指针动了、计数没动）：父进程接管，队列被修复，
//      接管次数加一。
//   3. 持锁者活着却一直不放（持锁 6 秒，超过等待上限）：父进程写入失败返回 kSystemError，
//      活着的持锁者不被接管。
// --hold、--crash 是子进程模式，只在本自检内部使用。

#include "arp/rtdb/rtdb_mng.h"
#include "rtdb_shm_layout.h"

#include <QByteArray>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QRandomGenerator>
#include <QSharedMemory>
#include <QString>
#include <QStringList>
#include <QThread>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

using arp::rtdb::AnalogValue;
using arp::rtdb::Capacity;
using arp::rtdb::QueueCursor;
using arp::rtdb::RtdbMng;
using arp::rtdb::WriteStatus;
using arp::rtdb::kBadLayout;
using arp::rtdb::kOk;
using arp::rtdb::kQueueYc;
using arp::rtdb::kSystemError;
namespace shm = arp::rtdb::shm;

const char kProgramName[] = "arp_rtdb_lock_check";
const char kProgramVersion[] = "2.01beta";
const int kHoldSlowMs = 1500;
const int kHoldHungMs = 6000;
const int kChildWaitMs = 15000;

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

void expectStatus(WriteStatus actual, WriteStatus expected, const char *name)
{
    expectEq(static_cast<long long>(actual), static_cast<long long>(expected), name);
}

Capacity checkCapacity()
{
    Capacity capacity;
    capacity.analogPoints = 8;
    capacity.digitalPoints = 4;
    capacity.ycQueue = 8;
    capacity.yxQueue = 4;
    capacity.soeQueue = 4;
    capacity.commandQueue = 4;
    return capacity;
}

AnalogValue makeYc(std::int64_t id, double value, std::int64_t time)
{
    AnalogValue v;
    v.YCSIGNALID = id;
    v.REALVALUE = value;
    v.STATUS = 0;
    v.CURRENTTIMETAG = time;
    return v;
}

QString segmentKey(const QString &instance)
{
    return QStringLiteral("arp3000.%1.rtdb").arg(instance);
}

// 子进程：附着段，按布局持锁。
// crashMode == 1：模拟写队列写到一半（tail 前进，count 未加）后直接结束。
// crashMode == 2：模拟 tail 和 count 均已前进但 pushed 未加一后直接结束。
// crashMode == 3：模拟持锁改断面槽和配置版本写到一半（槽 seq 与 configSeq 停在奇数）后直接结束。
// crashMode == 0：持锁 holdMs 毫秒后正常放锁。拿到锁之后在标准输出打一行 HELD。
int runHolder(const QString &instance, int crashMode, int holdMs)
{
    QSharedMemory segment;
    segment.setKey(segmentKey(instance));
    if (!segment.attach()) {
        std::fprintf(stderr, "%s: child attach failed\n", kProgramName);
        return 2;
    }
    shm::ShmHeader *header = static_cast<shm::ShmHeader *>(segment.data());
    const int me = static_cast<int>(QCoreApplication::applicationPid());
    if (!header->lockOwner.testAndSetOrdered(0, me)) {
        std::fprintf(stderr, "%s: child could not take the lock\n", kProgramName);
        return 3;
    }
    header->lockBeat.fetchAndAddOrdered(1);
    if (crashMode != 0) {
        unsigned char *base = static_cast<unsigned char *>(segment.data());
        if (crashMode == 3) {
            // 把第一个已占用遥测槽的 seq 和段头 configSeq 置为奇数，模拟写到一半崩溃。
            shm::AnalogSlot *analogTable =
                reinterpret_cast<shm::AnalogSlot *>(base + header->analogOffset);
            std::uint32_t tableCap = 1u;
            while (tableCap < header->analogCapacity * 2u) {
                tableCap <<= 1;
            }
            for (std::uint32_t i = 0; i < tableCap; ++i) {
                if (analogTable[i].occupied.loadAcquire() != 0u && analogTable[i].YCSIGNALID == 1) {
                    const quint32 seq = analogTable[i].seq.loadRelaxed();
                    analogTable[i].seq.storeRelease((seq & 1u) != 0u ? seq : seq + 1u);
                    break;
                }
            }
            const quint32 cfgSeq = header->configSeq.loadRelaxed();
            header->configSeq.storeRelease((cfgSeq & 1u) != 0u ? cfgSeq : cfgSeq + 1u);
        } else {
            shm::QueueHeader *yc = reinterpret_cast<shm::QueueHeader *>(base + header->ycOffset);
            yc->tail = (yc->tail + 1) % yc->capacity;
            if (crashMode == 2) {
                yc->count += 1;
            }
        }
        std::printf("HELD\n");
        std::fflush(stdout);
        // 直接结束进程：不跑析构，不放锁。
        std::_Exit(0);
    }
    std::printf("HELD\n");
    std::fflush(stdout);
    QThread::msleep(static_cast<unsigned long>(holdMs));
    header->lockBeat.fetchAndAddOrdered(1);
    header->lockOwner.testAndSetOrdered(me, 0);
    segment.detach();
    return 0;
}

int runSleeper(int holdMs)
{
    std::printf("SLEEPING\n");
    std::fflush(stdout);
    QThread::msleep(static_cast<unsigned long>(holdMs > 0 ? holdMs : 6000));
    return 0;
}

void startHolder(QProcess *child, const QString &instance, int crashMode, int holdMs)
{
    child->setProcessChannelMode(QProcess::MergedChannels);
    QStringList args;
    args << QStringLiteral("--hold") << instance << QStringLiteral("--hold-ms")
         << QString::number(holdMs);
    if (crashMode == 1) {
        args << QStringLiteral("--crash");
    } else if (crashMode == 2) {
        args << QStringLiteral("--crash-pushed");
    } else if (crashMode == 3) {
        args << QStringLiteral("--crash-seq");
    }
    child->start(QCoreApplication::applicationFilePath(), args);
}

// 等子进程输出 HELD，说明它已经持锁。子进程先退出也算失败。
bool waitForHeld(QProcess *child)
{
    QByteArray output;
    QElapsedTimer clock;
    clock.start();
    while (!output.contains("HELD")) {
        if (clock.elapsed() > kChildWaitMs) {
            return false;
        }
        child->waitForReadyRead(50);
        output += child->readAllStandardOutput();
        if (child->state() == QProcess::NotRunning) {
            output += child->readAllStandardOutput();
            return output.contains("HELD");
        }
    }
    return true;
}

// 场景 1：持锁者活着、慢。写入等它放锁后成功，不接管。返回退出后不再存活的子进程号。
int scenarioSlowHolder(RtdbMng &db, const QString &instance)
{
    QProcess child;
    startHolder(&child, instance, 0, kHoldSlowMs);
    expectTrue(waitForHeld(&child), "slow holder took the lock");
    const int childPid = static_cast<int>(child.processId());
    expectTrue(childPid > 0, "slow holder pid recorded");
    expectStatus(db.writeYc(makeYc(3, 3.0, 300)), kOk, "slow holder: write waits and succeeds");
    expectEq(db.takeoverCount(), 0, "slow holder is not taken over");
    expectTrue(child.waitForFinished(kChildWaitMs), "slow holder exits");
    expectEq(child.exitCode(), 0, "slow holder exit code");
    return childPid;
}

// 场景 2：持锁者崩溃，队列写到一半。接管、修复、告警计数加一，之后写入成功。
void scenarioCrashedHolder(RtdbMng &db, const QString &instance)
{
    QProcess child;
    startHolder(&child, instance, 1, 0);
    expectTrue(waitForHeld(&child), "crashing holder took the lock");
    expectTrue(child.waitForFinished(kChildWaitMs), "crashing holder is gone");
    expectStatus(db.writeYc(makeYc(4, 4.0, 400)), kOk, "crashed holder: takeover then write");
    expectEq(db.takeoverCount(), 1, "crashed holder: one takeover recorded");
    // 写到一半的队列被清空，之前的 1、2、3 都丢了，只剩刚写进去的 4。
    expectEq(db.ycCount(), 1, "crashed holder: inconsistent yc queue was reset");
    expectEq(db.analogCount(), 4, "crashed holder: analog count recounted");
    AnalogValue out = makeYc(0, 0.0, 0);
    expectTrue(db.popYc(&out), "crashed holder: the new point is queued");
    expectEq(out.YCSIGNALID, 4, "crashed holder: queued point id");
}

// 场景 3：持锁者活着却不放。写入等到上限后失败，且不接管；本地状态查询不受跨进程锁阻塞。
void scenarioHungHolder(RtdbMng &db, const QString &instance)
{
    QProcess child;
    startHolder(&child, instance, 0, kHoldHungMs);
    expectTrue(waitForHeld(&child), "hung holder took the lock");
    expectTrue(db.isOpen(), "hung holder: isOpen stays true without taking shared lock");
    expectTrue(db.isShared(), "hung holder: isShared stays true without taking shared lock");
    expectTrue(db.sharedBytes() > 0, "hung holder: sharedBytes stays valid");
    expectEq(db.capacity().analogPoints, 8, "hung holder: capacity stays readable");
    expectStatus(db.writeYc(makeYc(5, 5.0, 500)), kSystemError,
                 "hung holder: write gives up after the wait limit");
    expectEq(db.takeoverCount(), 1, "hung holder is alive, so it is not taken over");
    expectTrue(child.waitForFinished(kChildWaitMs), "hung holder finishes");
    expectStatus(db.writeYc(makeYc(5, 5.0, 500)), kOk,
                 "after the holder released, write succeeds");
    expectEq(db.takeoverCount(), 1, "takeover count unchanged after normal release");
}

// 场景 4：持锁者在 count += 1 与 pushed += 1 之间崩溃。接管必须检测到 pushed % capacity != tail
// 并重置队列，确保只读游标不会永久错位。
void scenarioPushedDesync(RtdbMng &db, const QString &instance)
{
    QueueCursor cursor = db.cursorAtEnd(kQueueYc);
    QProcess child;
    startHolder(&child, instance, 2, 0);
    expectTrue(waitForHeld(&child), "pushed-desync holder took the lock");
    expectTrue(child.waitForFinished(kChildWaitMs), "pushed-desync holder is gone");
    expectStatus(db.writeYc(makeYc(6, 6.0, 600)), kOk, "pushed-desync: takeover then write");
    expectEq(db.takeoverCount(), 2, "pushed-desync: second takeover recorded");
    expectEq(db.ycCount(), 1, "pushed-desync: queue reset when pushed % capacity != tail");
    std::vector<AnalogValue> seen;
    std::uint64_t lost = 0;
    expectEq(db.readYcSince(&cursor, &seen, 8, &lost), 1,
             "pushed-desync: cursor reads the newly written point");
    expectTrue(seen.size() == 1 && seen[0].YCSIGNALID == 6 && seen[0].REALVALUE == 6.0,
               "pushed-desync: cursor stays aligned with slot index");
}

// 场景 5：持锁者在改断面槽和配置版本半路崩溃（槽 seq 与 configSeq 停在奇数）。
// 无锁读（readYc、configStamp）检测到奇数后退回持段锁读，触发接管并把奇数序号修回偶数，
// 在有限时间内返回并读出一致值。
void scenarioOddSeqCrash(RtdbMng &db, const QString &instance)
{
    expectStatus(db.publishConfigVersion(99), kOk, "odd-seq: publish initial config version");
    QProcess child;
    startHolder(&child, instance, 3, 0);
    expectTrue(waitForHeld(&child), "odd-seq holder took the lock");
    expectTrue(child.waitForFinished(kChildWaitMs), "odd-seq holder is gone");
    AnalogValue out = makeYc(0, 0.0, 0);
    WriteStatus status = kSystemError;
    expectTrue(db.readYc(1, &out, &status), "odd-seq: readYc recovers via takeover");
    expectStatus(status, kOk, "odd-seq: readYc status kOk");
    expectEq(static_cast<long long>(out.REALVALUE), 1, "odd-seq: readYc value intact");
    expectEq(db.takeoverCount(), 3, "odd-seq: third takeover recorded");
    const arp::rtdb::ConfigStamp stamp = db.configStamp();
    expectTrue(stamp.generation >= 1 && stamp.version == 99,
               "odd-seq: configStamp recovers after odd configSeq repair");
}

// 场景 7：PID 复用检测。持锁记录指向一个仍在运行的无关进程 PID，但 lockOwnerStartTime 与该进程
// 真实启动时间不符：必须识别出原持锁者已死亡且 PID 被复用，并在超时窗口内主动接管，不误判为活锁卡死。
void scenarioPidReuseTakeover(RtdbMng &db, const QString &instance)
{
    QProcess sleeper;
    sleeper.setProcessChannelMode(QProcess::MergedChannels);
    sleeper.start(QCoreApplication::applicationFilePath(),
                  QStringList() << QStringLiteral("--sleep")
                                << QStringLiteral("--hold-ms") << QStringLiteral("8000"));
    QByteArray out;
    QElapsedTimer waitClock;
    waitClock.start();
    while (!out.contains("SLEEPING") && waitClock.elapsed() < kChildWaitMs) {
        sleeper.waitForReadyRead(50);
        out += sleeper.readAllStandardOutput();
        if (sleeper.state() == QProcess::NotRunning) {
            break;
        }
    }
    const int sleeperPid = static_cast<int>(sleeper.processId());
    expectTrue(out.contains("SLEEPING") && sleeperPid > 0,
               "pid-reuse: unrelated live sleeper process started");

    QSharedMemory keeper;
    keeper.setKey(segmentKey(instance));
    expectTrue(keeper.attach(), "pid-reuse: keeper attaches shared segment");
    if (keeper.isAttached()) {
        shm::ShmHeader *header = static_cast<shm::ShmHeader *>(keeper.data());
        header->lockOwnerStartTime.storeRelease(1);
        header->lockOwner.storeRelease(sleeperPid);
        QElapsedTimer takeoverClock;
        takeoverClock.start();
        const WriteStatus ws = db.writeYc(makeYc(7, 7.0, 700));
        const qint64 elapsedMs = takeoverClock.elapsed();
        expectStatus(ws, kOk, "pid-reuse: writeYc takes over mismatched-startTime live PID");
        expectTrue(elapsedMs < 2500, "pid-reuse: takeover completes promptly without waiting full lock timeout");
        expectEq(db.takeoverCount(), 4, "pid-reuse: fourth takeover recorded");
        expectTrue(sleeper.state() == QProcess::Running, "pid-reuse: unrelated sleeper process still alive");
        keeper.detach();
    }
    sleeper.kill();
    sleeper.waitForFinished(kChildWaitMs);
}

// 场景 8（RTDB-05）：正常放锁后锁字与启动时刻都清零、心跳成对推进（加锁一次、放锁一次）；
// 放锁先清 lockOwnerStartTime 再释放 lockOwner，新持锁者写下的启动时刻不会被旧持锁者迟到清零。
void scenarioReleaseOrder(RtdbMng &db, const QString &instance)
{
    QSharedMemory keeper;
    keeper.setKey(segmentKey(instance));
    expectTrue(keeper.attach(), "release-order: keeper attaches");
    if (!keeper.isAttached()) {
        return;
    }
    shm::ShmHeader *header = static_cast<shm::ShmHeader *>(keeper.data());
    const int beatBefore = header->lockBeat.loadAcquire();
    expectStatus(db.writeYc(makeYc(8, 8.0, 800)), kOk, "release-order: write succeeds");
    expectEq(header->lockOwner.loadAcquire(), 0, "release-order: lockOwner cleared");
    expectEq(header->lockOwnerStartTime.loadAcquire(), 0,
             "release-order: lockOwnerStartTime cleared");
    expectEq(header->lockBeat.loadAcquire() - beatBefore, 2,
             "release-order: one acquire and one release beat");
    keeper.detach();
}

// 场景 6：旧版布局段或损坏偏移的段带死掉的 lockOwner，附着必须安全拒绝返回 kBadLayout，不能越界崩溃。
void scenarioDeadBadLayout(RtdbMng &db, const QString &instance, int deadPid)
{
    QSharedMemory keeper;
    keeper.setKey(segmentKey(instance));
    expectTrue(keeper.attach(), "bad-layout check: keeper attaches");
    db.close();

    shm::ShmHeader *header = static_cast<shm::ShmHeader *>(keeper.data());
    const std::uint32_t savedVersion = header->version;
    const std::uint32_t savedAnalogCap = header->analogCapacity;
    const std::uint32_t savedAnalogOff = header->analogOffset;

    // 5a: 版本不符 + 死锁主 + 越界偏移，在抢锁前即被拒绝，且不改锁字。
    header->version = savedVersion - 1;
    header->analogCapacity = 0x10000000u;
    header->analogOffset = 0x7fffffffu;
    header->lockOwner.storeRelease(deadPid);
    expectStatus(db.attachShared(instance.toStdString()), kBadLayout,
                 "dead bad version is refused safely");
    expectEq(header->lockOwner.loadAcquire(), deadPid,
             "dead bad version lockOwner is untouched");

    // 5b: 版本相符但偏移损坏 + 死锁主：接管时 repairAfterTakeover 检测到布局损坏，安全跳过修复再返 kBadLayout。
    header->version = savedVersion;
    expectStatus(db.attachShared(instance.toStdString()), kBadLayout,
                 "dead corrupt layout is refused without out-of-bounds access");

    header->analogCapacity = savedAnalogCap;
    header->analogOffset = savedAnalogOff;
    header->lockOwner.storeRelease(0);
    expectStatus(db.attachShared(instance.toStdString()), kOk,
                 "restored segment attaches cleanly");
    db.close();
    keeper.detach();
}

int runParent()
{
    // 进程号加随机后缀，自检隔离：同一台机器上多个 worktree 会同时跑 ctest。
    const QString instance = QStringLiteral("lock_check_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
    RtdbMng &db = RtdbMng::instance();
    expectStatus(db.createShared(instance.toStdString(), checkCapacity()), kOk,
                 "parent create shared segment");
    if (g_failed != 0) {
        db.close();
        return 1;
    }
    expectStatus(db.writeYc(makeYc(1, 1.0, 100)), kOk, "parent write before scenarios");
    expectStatus(db.writeYc(makeYc(2, 2.0, 200)), kOk, "parent write before scenarios");
    const int deadPid = scenarioSlowHolder(db, instance);
    scenarioCrashedHolder(db, instance);
    scenarioHungHolder(db, instance);
    scenarioPushedDesync(db, instance);
    scenarioOddSeqCrash(db, instance);
    scenarioPidReuseTakeover(db, instance);
    scenarioReleaseOrder(db, instance);
    scenarioDeadBadLayout(db, instance, deadPid);
    db.close();
    if (g_failed == 0) {
        std::printf("%s ok\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    return 1;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "共享段持锁超时与接管的故障注入自检。通过返回 0。"));
    parser.addHelpOption();
    parser.addVersionOption();
    // 以下选项只供自检的子进程使用，不列入帮助。
    QCommandLineOption holdOption(QStringLiteral("hold"),
                                  QStringLiteral("内部使用：以持锁者身份运行"),
                                  QStringLiteral("instance"));
    holdOption.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption holdMsOption(QStringLiteral("hold-ms"),
                                    QStringLiteral("内部使用：持锁毫秒数"),
                                    QStringLiteral("ms"));
    holdMsOption.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption crashOption(QStringLiteral("crash"),
                                   QStringLiteral("内部使用：持锁后崩溃，不放锁"));
    crashOption.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption crashPushedOption(
        QStringLiteral("crash-pushed"),
        QStringLiteral("内部使用：推进 tail 与 count 但未推进 pushed 后崩溃"));
    crashPushedOption.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption crashSeqOption(
        QStringLiteral("crash-seq"),
        QStringLiteral("内部使用：把断面槽 seq 与 configSeq 置为奇数后崩溃"));
    crashSeqOption.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption sleepOption(
        QStringLiteral("sleep"),
        QStringLiteral("内部使用：作为无关存活进程休眠指定毫秒"));
    sleepOption.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(holdOption);
    parser.addOption(holdMsOption);
    parser.addOption(crashOption);
    parser.addOption(crashPushedOption);
    parser.addOption(crashSeqOption);
    parser.addOption(sleepOption);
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
    if (parser.isSet(sleepOption)) {
        return runSleeper(parser.value(holdMsOption).toInt());
    }
    if (parser.isSet(holdOption)) {
        const int holdMs = parser.value(holdMsOption).toInt();
        const int crashMode = parser.isSet(crashSeqOption)
            ? 3
            : (parser.isSet(crashPushedOption) ? 2 : (parser.isSet(crashOption) ? 1 : 0));
        return runHolder(parser.value(holdOption), crashMode, holdMs);
    }
    return runParent();
}
