// arp_rtdb_ipc_check：跨进程实时库自检。返回 0 表示通过。总超时 30 秒。
//
// 父进程建实例，先写两个读回点，再用 QProcess 启动自身的 --child <实例名>。
// 子进程附着实例，读出父进程写的两个点；然后写遥测断面（含一次覆盖）、
// 遥信断面、SOE 和命令队列，并把命令队列写满，第五条必须被整笔拒绝。
// 子进程退出后，父进程逐项核对：值、品质、时间戳、先进先出顺序、队列满拒绝。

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
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

using arp::rtdb::AnalogValue;
using arp::rtdb::Capacity;
using arp::rtdb::CommandValue;
using arp::rtdb::DigitalValue;
using arp::rtdb::RtdbMng;
using arp::rtdb::SoeValue;
using arp::rtdb::WriteStatus;
using arp::rtdb::ControlResult;
using arp::rtdb::PowerValue;
using arp::rtdb::kBadLayout;
using arp::rtdb::kNoSegment;
using arp::rtdb::kOk;
using arp::rtdb::kQueueFull;
using arp::rtdb::kSystemError;

const char kProgramName[] = "arp_rtdb_ipc_check";
const char kProgramVersion[] = "2.01beta";

// QCommandLineParser::showHelp 按本地编码写出，中文会乱码。这里自己按 UTF-8 写。
void printUtf8(FILE *stream, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
}

const int kTotalTimeoutMs = 30000;
const int kStartTimeoutMs = 5000;

// 父进程写、子进程读的两个点。
const std::int64_t kParentYc = 900;
const std::int64_t kParentYcStatus = 3;
const std::int64_t kParentYcTime = 1710000000000LL;
const std::int64_t kParentYx = 901;
const std::int64_t kParentYxStatus = 0x10;
const std::int64_t kParentYxTime = 1710000000001LL;

// 子进程写的数据基准时间。
const std::int64_t kChildYcTime = 1710000001000LL;
const std::int64_t kChildYxTime = 1710000003000LL;
const std::int64_t kChildSoeTime = 1710000004000LL;

// 子进程退出码：0 通过；2 附着失败；3 读回父进程的点不对；4 写入状态不对；5 满队列规则不对。
const int kChildOk = 0;
const int kChildAttachFailed = 2;
const int kChildReadbackFailed = 3;
const int kChildWriteFailed = 4;
const int kChildQueueRuleFailed = 5;
const std::int64_t kTearPointId = 888;
const int kTearWriteCount = 20000;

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

void expectDouble(double actual, double expected, const char *name)
{
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%.6f expected=%.6f\n",
                     kProgramName, name, actual, expected);
        g_failed += 1;
    }
}

int firstFailure(int first, int second)
{
    return first != kChildOk ? first : second;
}

Capacity checkCapacity()
{
    Capacity capacity;
    capacity.analogPoints = 16;
    capacity.digitalPoints = 16;
    capacity.ycQueue = 32;
    capacity.yxQueue = 16;
    capacity.soeQueue = 16;
    // 命令队列只有 4 条，用来验证满了之后整笔拒绝。
    capacity.commandQueue = 4;
    capacity.powerPoints = 8;
    capacity.controlResultQueue = 4;
    return capacity;
}

AnalogValue makeYc(std::int64_t id, double value, std::int64_t status, std::int64_t time)
{
    AnalogValue v;
    v.YCSIGNALID = id;
    v.REALVALUE = value;
    v.STATUS = status;
    v.CURRENTTIMETAG = time;
    return v;
}

DigitalValue makeYx(std::int64_t id, double value, std::int64_t status, std::int64_t time)
{
    DigitalValue v;
    v.YXSIGNALID = id;
    v.REALVALUE = value;
    v.STATUS = status;
    v.CURRENTTIMETAG = time;
    return v;
}

SoeValue makeSoe(std::int64_t id, double value, std::int64_t status, std::int64_t time)
{
    SoeValue v;
    v.YXSIGNALID = id;
    v.REALVALUE = value;
    v.STATUS = status;
    v.CURRENTTIMETAG = time;
    return v;
}

CommandValue makeCommand(std::int64_t ctrlId,
                         std::int64_t controlType,
                         std::int64_t operType,
                         double setting)
{
    CommandValue v = CommandValue();
    v.CTRLSIGNALID = ctrlId;
    v.CONTROLTYPE = controlType;
    v.OPERTYPE = operType;
    v.SETTINGVALUE = setting;
    // 子进程发的命令都处于选择阶段，父进程核对这个字段。
    v.controlStep = 1;
    // 五防字段按编号变化，父进程逐条核对；名字用中文，核对 UTF-8 字节原样跨进程。
    v.wfResult = ctrlId % 4;
    v.wfRuleId = ctrlId + 400;
    const std::string operatorName = "操作员" + std::to_string(ctrlId);
    const std::string supervisorName = "监护人" + std::to_string(ctrlId);
    std::strncpy(v.operatorName, operatorName.c_str(), sizeof(v.operatorName) - 1);
    std::strncpy(v.supervisorName, supervisorName.c_str(), sizeof(v.supervisorName) - 1);
    v.ticketId = ctrlId + 600;
    v.ticketItem = ctrlId % 7;
    v.requestId = ctrlId * 1000 + 7;
    return v;
}

// 子进程第一步：读回父进程写的两个点。
int readParentPoints(RtdbMng &db)
{
    AnalogValue parentYc = makeYc(0, 0.0, 0, 0);
    if (!db.readYc(kParentYc, &parentYc)
        || parentYc.REALVALUE != 42.5
        || parentYc.STATUS != kParentYcStatus
        || parentYc.CURRENTTIMETAG != kParentYcTime) {
        std::fprintf(stderr, "%s: child readback of parent telemetry point failed\n",
                     kProgramName);
        return kChildReadbackFailed;
    }
    DigitalValue parentYx = makeYx(0, 0.0, 0, 0);
    if (!db.readYx(kParentYx, &parentYx)
        || parentYx.REALVALUE != 1.0
        || parentYx.STATUS != kParentYxStatus
        || parentYx.CURRENTTIMETAG != kParentYxTime) {
        std::fprintf(stderr, "%s: child readback of parent status point failed\n",
                     kProgramName);
        return kChildReadbackFailed;
    }
    return kChildOk;
}

// 遥测：五个新点，然后覆盖第一个点。队列里会有两条 100。
int writeTelemetry(RtdbMng &db)
{
    int code = kChildOk;
    for (int i = 0; i < 5; ++i) {
        const WriteStatus s = db.writeYc(makeYc(100 + i, 0.25 + 1.5 * i, 0x20 + i,
                                                kChildYcTime + i));
        if (s != kOk) {
            std::fprintf(stderr, "%s: child writeYc %d status=%d\n",
                         kProgramName, 100 + i, static_cast<int>(s));
            code = kChildWriteFailed;
        }
    }
    if (db.writeYc(makeYc(100, 99.0, 0x30, kChildYcTime + 1000)) != kOk) {
        std::fprintf(stderr, "%s: child writeYc overwrite failed\n", kProgramName);
        code = kChildWriteFailed;
    }
    return code;
}

// 遥信断面四个点，SOE 四条。SOE 只进队列，不改遥信断面。
int writeStatusAndSoe(RtdbMng &db)
{
    int code = kChildOk;
    for (int i = 0; i < 4; ++i) {
        const WriteStatus s = db.writeYx(makeYx(200 + i, static_cast<double>(i % 2),
                                                0x10 + i, kChildYxTime + i));
        if (s != kOk) {
            std::fprintf(stderr, "%s: child writeYx %d status=%d\n",
                         kProgramName, 200 + i, static_cast<int>(s));
            code = kChildWriteFailed;
        }
    }
    for (int i = 0; i < 4; ++i) {
        const WriteStatus s = db.writeSoe(makeSoe(200 + i, 1.0, 0x40 + i, kChildSoeTime + i));
        if (s != kOk) {
            std::fprintf(stderr, "%s: child writeSoe %d status=%d\n",
                         kProgramName, 200 + i, static_cast<int>(s));
            code = kChildWriteFailed;
        }
    }
    return code;
}

// 命令：写满四条，第五条必须整笔拒绝。
int writeCommands(RtdbMng &db)
{
    int code = kChildOk;
    for (int i = 0; i < 4; ++i) {
        const WriteStatus s = db.writeCommand(makeCommand(300 + i, 3, 1 + (i % 2), -1.5 * i));
        if (s != kOk) {
            std::fprintf(stderr, "%s: child writeCommand %d status=%d\n",
                         kProgramName, 300 + i, static_cast<int>(s));
            code = kChildWriteFailed;
        }
    }
    if (db.writeCommand(makeCommand(304, 3, 1, 7.0)) != kQueueFull) {
        std::fprintf(stderr, "%s: child fifth command was not rejected when full\n",
                     kProgramName);
        code = kChildQueueRuleFailed;
    }
    if (db.commandCount() != 4) {
        std::fprintf(stderr, "%s: child command depth is not 4\n", kProgramName);
        code = kChildQueueRuleFailed;
    }
    return code;
}

PowerValue makePower(std::int64_t id, double value, std::int64_t status, std::int64_t time)
{
    PowerValue v;
    v.YMSIGNALID = id;
    v.REALVALUE = value;
    v.STATUS = status;
    v.CURRENTTIMETAG = time;
    return v;
}

ControlResult makeResult(std::int64_t ctrlId,
                         std::int64_t controlStep,
                         std::int64_t resultCode,
                         std::int64_t time)
{
    ControlResult v = ControlResult();
    v.CTRLSIGNALID = ctrlId;
    v.controlStep = controlStep;
    v.resultCode = resultCode;
    v.CURRENTTIMETAG = time;
    return v;
}

// scada 写的遥控结论：带票号、项号和结论文字（UTF-8）。
ControlResult makeScadaResult(std::int64_t ctrlId, std::int64_t controlStep,
                              std::int64_t resultCode, std::int64_t time)
{
    ControlResult v = makeResult(ctrlId, controlStep, resultCode, time);
    v.source = arp::rtdb::ControlResultSourceScada;
    v.ticketId = 31;
    v.ticketItem = 2;
    arp::rtdb::copyUtf8Field("执行成功", v.reason, sizeof(v.reason));
    v.requestId = 301007;
    return v;
}

// 遥脉断面和遥控结果：子进程写一个遥脉点，并写同一个命令的选择与执行两条结果。
int writePowerAndResults(RtdbMng &db)
{
    int code = kChildOk;
    if (db.writePower(makePower(700, 12.5, 0x20, kChildYxTime + 9)) != kOk) {
        std::fprintf(stderr, "%s: child writePower failed\n", kProgramName);
        code = kChildWriteFailed;
    }
    if (db.writeControlResult(makeResult(301, 1, 0, kChildYxTime + 10)) != kOk
        || db.writeControlResult(makeScadaResult(301, 2, 0, kChildYxTime + 11)) != kOk) {
        std::fprintf(stderr, "%s: child writeControlResult failed\n", kProgramName);
        code = kChildWriteFailed;
    }
    return code;
}

int runChild(const std::string &instance)
{
    RtdbMng &db = RtdbMng::instance();
    if (db.attachShared(instance) != kOk) {
        std::fprintf(stderr, "%s: child attach failed\n", kProgramName);
        return kChildAttachFailed;
    }
    int code = readParentPoints(db);
    code = firstFailure(code, writeTelemetry(db));
    code = firstFailure(code, writeStatusAndSoe(db));
    code = firstFailure(code, writeCommands(db));
    code = firstFailure(code, writePowerAndResults(db));
    db.close();
    return code;
}

void verifyTelemetry()
{
    RtdbMng &db = RtdbMng::instance();
    AnalogValue v = makeYc(0, 0.0, 0, 0);

    expectTrue(db.readYc(kParentYc, &v), "parent yc image present");
    expectDouble(v.REALVALUE, 42.5, "parent yc value");
    expectEq(v.STATUS, kParentYcStatus, "parent yc status");
    expectEq(v.CURRENTTIMETAG, kParentYcTime, "parent yc time");

    expectTrue(db.readYc(100, &v), "child yc 100 image");
    expectDouble(v.REALVALUE, 99.0, "child overwrite value");
    expectEq(v.STATUS, 0x30, "child overwrite status");
    expectEq(v.CURRENTTIMETAG, kChildYcTime + 1000, "child overwrite time");
    for (int i = 1; i < 5; ++i) {
        const std::int64_t id = 100 + i;
        expectTrue(db.readYc(id, &v), "child yc image");
        expectDouble(v.REALVALUE, 0.25 + 1.5 * i, "child yc value");
        expectEq(v.STATUS, 0x20 + i, "child yc status");
        expectEq(v.CURRENTTIMETAG, kChildYcTime + i, "child yc time");
    }
    // 断面：900 加 100 到 104，共 6 个点。
    expectEq(db.analogCount(), 6, "analog image count");

    // 遥测队列：900 在前，然后是子进程的六次写入，最后一条覆盖的 100 在队尾。
    expectEq(db.ycCount(), 7, "yc queue depth");
    expectTrue(db.popYc(&v), "pop parent yc");
    expectEq(v.YCSIGNALID, kParentYc, "yc fifo 0 id");
    expectDouble(v.REALVALUE, 42.5, "yc fifo 0 value");
    for (int i = 0; i < 5; ++i) {
        expectTrue(db.popYc(&v), "pop child yc");
        expectEq(v.YCSIGNALID, 100 + i, "yc fifo id");
        expectDouble(v.REALVALUE, 0.25 + 1.5 * i, "yc fifo value");
        expectEq(v.STATUS, 0x20 + i, "yc fifo status");
        expectEq(v.CURRENTTIMETAG, kChildYcTime + i, "yc fifo time");
    }
    expectTrue(db.popYc(&v), "pop overwrite yc");
    expectEq(v.YCSIGNALID, 100, "yc overwrite fifo id");
    expectDouble(v.REALVALUE, 99.0, "yc overwrite fifo value");
    expectEq(v.STATUS, 0x30, "yc overwrite fifo status");
    expectEq(v.CURRENTTIMETAG, kChildYcTime + 1000, "yc overwrite fifo time");
    expectTrue(!db.popYc(&v), "yc queue drained");
    expectEq(db.ycCount(), 0, "yc depth after drain");
}

void verifyStatusAndSoe()
{
    RtdbMng &db = RtdbMng::instance();
    DigitalValue d = makeYx(0, 0.0, 0, 0);

    expectTrue(db.readYx(kParentYx, &d), "parent yx image present");
    expectDouble(d.REALVALUE, 1.0, "parent yx value");
    expectEq(d.STATUS, kParentYxStatus, "parent yx status");
    expectEq(d.CURRENTTIMETAG, kParentYxTime, "parent yx time");

    for (int i = 0; i < 4; ++i) {
        expectTrue(db.readYx(200 + i, &d), "child yx image");
        expectDouble(d.REALVALUE, static_cast<double>(i % 2), "child yx value");
        expectEq(d.STATUS, 0x10 + i, "child yx status");
        expectEq(d.CURRENTTIMETAG, kChildYxTime + i, "child yx time");
    }
    expectEq(db.digitalCount(), 5, "digital image count");

    // 遥信队列：901 在前，然后是 200 到 203。
    expectEq(db.yxCount(), 5, "yx queue depth");
    expectTrue(db.popYx(&d), "pop parent yx");
    expectEq(d.YXSIGNALID, kParentYx, "yx fifo 0 id");
    for (int i = 0; i < 4; ++i) {
        expectTrue(db.popYx(&d), "pop child yx");
        expectEq(d.YXSIGNALID, 200 + i, "yx fifo id");
        expectDouble(d.REALVALUE, static_cast<double>(i % 2), "yx fifo value");
        expectEq(d.STATUS, 0x10 + i, "yx fifo status");
        expectEq(d.CURRENTTIMETAG, kChildYxTime + i, "yx fifo time");
    }
    expectTrue(!db.popYx(&d), "yx queue drained");

    SoeValue s = makeSoe(0, 0.0, 0, 0);
    expectEq(db.soeCount(), 4, "soe queue depth");
    for (int i = 0; i < 4; ++i) {
        expectTrue(db.popSoe(&s), "pop child soe");
        expectEq(s.YXSIGNALID, 200 + i, "soe fifo id");
        expectDouble(s.REALVALUE, 1.0, "soe fifo value");
        expectEq(s.STATUS, 0x40 + i, "soe fifo status");
        expectEq(s.CURRENTTIMETAG, kChildSoeTime + i, "soe fifo time");
    }
    expectTrue(!db.popSoe(&s), "soe queue drained");
}

void verifyPowerAndResults()
{
    RtdbMng &db = RtdbMng::instance();
    PowerValue p = makePower(0, 0.0, 0, 0);
    expectTrue(db.readPower(700, &p), "power point present");
    expectDouble(p.REALVALUE, 12.5, "power value");
    expectEq(p.STATUS, 0x20, "power status");
    expectEq(p.CURRENTTIMETAG, kChildYxTime + 9, "power time");
    expectEq(db.powerCount(), 1, "power image count");

    expectEq(db.controlResultCount(), 2, "control result depth");
    // 人机的只读游标先读到两条（不出队）：前置的回执和 scada 的结论，后者带票号与文字。
    arp::rtdb::QueueCursor cursor;
    std::vector<ControlResult> seen;
    std::uint64_t lost = 0;
    expectEq(db.readControlResultSince(&cursor, &seen, 8, &lost), 2, "cursor reads two results");
    expectEq(static_cast<long long>(lost), 0, "cursor loses nothing");
    expectTrue(seen.size() == 2 && seen[0].source == arp::rtdb::ControlResultSourceFront
                   && seen[0].ticketId == 0,
               "first result is the front's receipt");
    expectTrue(seen.size() == 2 && seen[1].source == arp::rtdb::ControlResultSourceScada
                   && seen[1].ticketId == 31 && seen[1].ticketItem == 2
                   && arp::rtdb::utf8Field(seen[1].reason, sizeof(seen[1].reason)) == "执行成功"
                   && seen[1].requestId == 301007,
               "second result is scada's conclusion with ticket, text and request id");
    expectEq(db.controlResultCount(), 2, "cursor does not consume");
    expectEq(static_cast<long long>(db.cursorAtEnd(arp::rtdb::kQueueControlResult).next), 2,
             "cursor at the end of the result queue");
    ControlResult r = makeResult(0, 0, 0, 0);
    expectTrue(db.popControlResult(&r), "pop select control result");
    expectEq(r.CTRLSIGNALID, 301, "control result id");
    expectEq(r.controlStep, 1, "control result select step");
    expectEq(r.CURRENTTIMETAG, kChildYxTime + 10, "control result time");
    expectTrue(db.popControlResult(&r), "pop execute control result");
    expectEq(r.controlStep, 2, "control result execute step");
    expectTrue(!db.popControlResult(&r), "control result queue drained");
}

int runTearWriter(const std::string &instance)
{
    RtdbMng &db = RtdbMng::instance();
    if (db.attachShared(instance) != kOk) {
        std::fprintf(stderr, "%s: tear writer attach failed\n", kProgramName);
        return kChildAttachFailed;
    }
    for (int i = 1; i <= kTearWriteCount; ++i) {
        AnalogValue value = AnalogValue::empty();
        value.YCSIGNALID = kTearPointId;
        value.REALVALUE = static_cast<double>(i);
        value.STATUS = i;
        value.CURRENTTIMETAG = static_cast<std::int64_t>(i) * 10;
        value.BREAKLIMIT = i % 5;
        if (db.updateYcImage(value) != kOk) {
            std::fprintf(stderr, "%s: tear writer update failed at %d\n", kProgramName, i);
            db.close();
            return kChildWriteFailed;
        }
    }
    db.close();
    return kChildOk;
}

// 跨进程撕裂读检测：子进程反复把同一点的 REALVALUE、STATUS、CURRENTTIMETAG、BREAKLIMIT
// 写成互相关联的新值，父进程并发无锁 readYc，核对每次读到的四个字段始终属于同一笔写入。
void verifyLockFreeNoTear(const QString &instance, const QElapsedTimer &clock)
{
    RtdbMng &db = RtdbMng::instance();
    AnalogValue initial = AnalogValue::empty();
    initial.YCSIGNALID = kTearPointId;
    expectStatus(db.updateYcImage(initial), kOk, "tear check: seed point");

    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(),
                QStringList() << QStringLiteral("--tear-writer") << instance);
    expectTrue(child.waitForStarted(kStartTimeoutMs), "tear check: child starts");

    std::int64_t reads = 0;
    std::int64_t tears = 0;
    std::int64_t lastSeen = 0;
    while (child.state() != QProcess::NotRunning) {
        for (int burst = 0; burst < 256; ++burst) {
            AnalogValue out = AnalogValue::empty();
            WriteStatus status = kSystemError;
            if (!db.readYc(kTearPointId, &out, &status) || status != kOk) {
                tears += 1;
                break;
            }
            const std::int64_t k = out.STATUS;
            if (out.YCSIGNALID != kTearPointId || out.REALVALUE != static_cast<double>(k)
                || out.CURRENTTIMETAG != k * 10 || out.BREAKLIMIT != k % 5 || k < lastSeen) {
                tears += 1;
                break;
            }
            lastSeen = k;
            reads += 1;
        }
        if (tears != 0 || clock.elapsed() > kTotalTimeoutMs) {
            break;
        }
        child.waitForFinished(1);
    }
    const qint64 remaining = kTotalTimeoutMs - clock.elapsed();
    if (child.state() != QProcess::NotRunning
        && (remaining <= 0 || !child.waitForFinished(static_cast<int>(remaining)))) {
        child.kill();
        child.waitForFinished(2000);
        expectTrue(false, "tear check: child finished in time");
    }
    expectEq(child.exitCode(), kChildOk, "tear check: child exit code");
    expectEq(static_cast<long long>(tears), 0, "tear check: zero torn reads");
    expectTrue(reads > 0, "tear check: performed concurrent lock-free reads");
    AnalogValue finalValue = AnalogValue::empty();
    expectTrue(db.readYc(kTearPointId, &finalValue) && finalValue.STATUS == kTearWriteCount
                   && finalValue.REALVALUE == static_cast<double>(kTearWriteCount)
                   && finalValue.CURRENTTIMETAG == static_cast<std::int64_t>(kTearWriteCount) * 10,
               "tear check: final value matches last write");
}

// 布局版本不符的段必须拒绝附着（kBadLayout），版本恢复后又能附着。
// 本进程的创建方要先释放映射，段靠一个额外的句柄保活，才能改它的头再附着。
void verifyVersionMismatch(const QString &instance)
{
    RtdbMng &db = RtdbMng::instance();
    QSharedMemory keeper;
    keeper.setKey(QStringLiteral("arp3000.%1.rtdb").arg(instance));
    expectTrue(keeper.attach(), "version check: segment kept alive for patching");
    db.close();
    arp::rtdb::shm::ShmHeader *header =
        static_cast<arp::rtdb::shm::ShmHeader *>(keeper.data());
    const std::uint32_t current = header->version;
    header->version = current - 1;
    expectStatus(db.attachShared(instance.toStdString()), kBadLayout,
                 "older layout version is refused");
    header->version = current;
    expectStatus(db.attachShared(instance.toStdString()), kOk,
                 "restored layout version attaches");
    db.close();
    keeper.detach();
}

void verifyCommands()
{
    RtdbMng &db = RtdbMng::instance();

    // 队列由子进程写满。父进程此时再写，必须整笔拒绝，且深度不变。
    expectEq(db.commandCount(), 4, "command queue full from child");
    expectStatus(db.writeCommand(makeCommand(399, 9, 9, 9.0)), kQueueFull,
                 "parent command rejected while full");
    expectEq(db.commandCount(), 4, "command depth held after rejection");

    CommandValue c = makeCommand(0, 0, 0, 0.0);
    for (int i = 0; i < 4; ++i) {
        expectTrue(db.popCommand(&c), "pop child command");
        expectEq(c.CTRLSIGNALID, 300 + i, "command fifo id");
        expectEq(c.CONTROLTYPE, 3, "command control type");
        expectEq(c.OPERTYPE, 1 + (i % 2), "command oper type");
        expectEq(c.controlStep, 1, "command control step");
        expectDouble(c.SETTINGVALUE, -1.5 * i, "command setting");
        expectEq(c.wfResult, (300 + i) % 4, "command wf result");
        expectEq(c.wfRuleId, 700 + i, "command wf rule");
        expectTrue(std::string(c.operatorName) == "操作员" + std::to_string(300 + i),
                   "command operator name");
        expectTrue(std::string(c.supervisorName) == "监护人" + std::to_string(300 + i),
                   "command supervisor name");
        expectEq(c.ticketId, 900 + i, "command ticket id");
        expectEq(c.ticketItem, (300 + i) % 7, "command ticket item");
        expectEq(c.requestId, (300 + i) * 1000 + 7, "command request id");
    }
    // 第五条被拒的 304 不在队列里，也不能被补进来。
    expectTrue(!db.popCommand(&c), "rejected command absent");

    // 取出之后可以再写，并且能读回。
    expectStatus(db.writeCommand(makeCommand(305, 3, 2, 2.5)), kOk, "command after relief");
    expectTrue(db.popCommand(&c), "pop relief command");
    expectEq(c.CTRLSIGNALID, 305, "relief command id");
    expectDouble(c.SETTINGVALUE, 2.5, "relief command setting");
    expectEq(db.commandCount(), 0, "command drained");
}

// 启动子进程并等它结束。总超时由调用方给出的时钟限制。返回 0 表示子进程正常退出且码为 0。
int runChildProcess(const QString &instance, const QElapsedTimer &clock)
{
    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(),
                QStringList() << QStringLiteral("--child") << instance);
    if (!child.waitForStarted(kStartTimeoutMs)) {
        std::fprintf(stderr, "%s: child did not start\n", kProgramName);
        return 1;
    }
    const qint64 remaining = kTotalTimeoutMs - clock.elapsed();
    if (remaining <= 0 || !child.waitForFinished(static_cast<int>(remaining))) {
        child.kill();
        child.waitForFinished(2000);
        std::fprintf(stderr, "%s: child timed out after %d ms\n", kProgramName, kTotalTimeoutMs);
        return 1;
    }
    const QByteArray output = child.readAll();
    if (!output.isEmpty()) {
        std::fprintf(stderr, "%s", output.constData());
    }
    expectTrue(child.exitStatus() == QProcess::NormalExit, "child exited normally");
    expectEq(child.exitCode(), kChildOk, "child exit code");
    return 0;
}

int runParent(const QElapsedTimer &clock)
{
    RtdbMng &db = RtdbMng::instance();
    // 进程号加随机后缀，自检隔离：同一台机器上多个 worktree 会同时跑 ctest。
    const QString instance = QStringLiteral("ipc_check_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
    const std::string name = instance.toStdString();

    // 不存在的段不能附着。
    expectStatus(db.attachShared(name + "_missing"), kNoSegment, "attach missing segment");
    expectTrue(!db.isOpen(), "missing attach leaves closed");

    expectStatus(db.createShared(name, checkCapacity()), kOk, "parent create");
    expectTrue(db.isShared(), "parent is shared");
    expectTrue(db.sharedBytes() > 0, "parent shared bytes");

    expectStatus(db.writeYc(makeYc(kParentYc, 42.5, kParentYcStatus, kParentYcTime)), kOk,
                 "parent yc write");
    expectStatus(db.writeYx(makeYx(kParentYx, 1.0, kParentYxStatus, kParentYxTime)), kOk,
                 "parent yx write");

    if (runChildProcess(instance, clock) != 0) {
        db.close();
        return 1;
    }

    verifyTelemetry();
    verifyStatusAndSoe();
    verifyCommands();
    verifyPowerAndResults();
    verifyLockFreeNoTear(instance, clock);
    verifyVersionMismatch(instance);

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
        "main",
        "跨进程实时库自检。父进程自动启动自身的子进程去附着，通过返回 0，总超时 30 秒。"));
    parser.addHelpOption();
    parser.addVersionOption();
    // --child 只由父进程内部使用，不列入帮助。
    QCommandLineOption childOption(
        QStringLiteral("child"),
        QCoreApplication::translate("main", "内部使用：以子进程身份附着指定实例"),
        QStringLiteral("instance"));
    childOption.setFlags(QCommandLineOption::HiddenFromHelp);
    QCommandLineOption tearWriterOption(
        QStringLiteral("tear-writer"),
        QCoreApplication::translate("main", "内部使用：反复写同一点以测试跨进程无锁读一致"),
        QStringLiteral("instance"));
    tearWriterOption.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(childOption);
    parser.addOption(tearWriterOption);
    if (!parser.parse(QCoreApplication::arguments())) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        printUtf8(stdout, parser.helpText());
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        parser.showVersion();
    }

    if (parser.isSet(childOption)) {
        const QString instance = parser.value(childOption);
        if (instance.isEmpty()) {
            std::fprintf(stderr, "%s: --child needs an instance name\n", kProgramName);
            return 2;
        }
        return runChild(instance.toStdString());
    }
    if (parser.isSet(tearWriterOption)) {
        const QString instance = parser.value(tearWriterOption);
        if (instance.isEmpty()) {
            std::fprintf(stderr, "%s: --tear-writer needs an instance name\n", kProgramName);
            return 2;
        }
        return runTearWriter(instance.toStdString());
    }
    QElapsedTimer clock;
    clock.start();
    return runParent(clock);
}
