// arp_rtdb_mailbox_check：实时库布局 18（原始遥测无死区值、自动遥调邮箱、虚装置下行队列、
// 按目标过滤遥控下行、挂牌门铃与控制心跳、并发无锁读及崩溃接管修复）自检。返回 0 表示通过。

#include "arp/rtdb/rtdb_mng.h"
#include "rtdb_shm_layout.h"

#include <QCoreApplication>
#include <QRandomGenerator>
#include <QSharedMemory>
#include <QString>
#include <QThread>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

using arp::rtdb::AnalogRawValue;
using arp::rtdb::AnalogValue;
using arp::rtdb::AutoSetpointRequest;
using arp::rtdb::AutoSetpointResponse;
using arp::rtdb::Capacity;
using arp::rtdb::CommandValue;
using arp::rtdb::ControlTargetKey;
using arp::rtdb::QueueCursor;
using arp::rtdb::RtdbMng;
using arp::rtdb::WriteStatus;

const char kProgramName[] = "arp_rtdb_mailbox_check";
const char kProgramVersion[] = "2.01beta";

int g_checks = 0;
int g_failed = 0;

void expectTrue(bool cond, const char *name)
{
    g_checks += 1;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char *name)
{
    g_checks += 1;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n",
                     kProgramName, name, actual, expected);
        g_failed += 1;
    }
}

void expectNear(double actual, double expected, const char *name)
{
    g_checks += 1;
    if (std::fabs(actual - expected) > 1e-9) {
        std::fprintf(stderr, "%s: FAIL %s actual=%.12f expected=%.12f\n",
                     kProgramName, name, actual, expected);
        g_failed += 1;
    }
}

Capacity smallCapacity()
{
    Capacity cap;
    cap.analogPoints = 32;
    cap.digitalPoints = 16;
    cap.powerPoints = 8;
    cap.ycQueue = 64;
    cap.yxQueue = 32;
    cap.soeQueue = 32;
    cap.commandQueue = 16;
    cap.controlResultQueue = 16;
    cap.controlDownQueue = 16;
    cap.ackQueue = 16;
    cap.ymQueue = 16;
    cap.manualQueue = 16;
    cap.autoSetpointSlots = 4;
    cap.virtualDownQueue = 4;
    return cap;
}

void checkAnalogRawField()
{
    RtdbMng &db = RtdbMng::instance();
    expectEq(db.open(smallCapacity()), arp::rtdb::kOk, "open for rawField check");

    AnalogValue field = AnalogValue::empty();
    field.YCSIGNALID = 101;
    field.REALVALUE = 50.125;
    field.STATUS = 0;
    field.CURRENTTIMETAG = 1700000001000LL;
    expectEq(db.writeYc(field), arp::rtdb::kOk, "writeYc sets rawFieldValue");

    // 模拟 scada 因 SENSITY 死区把 REALVALUE 回滚到旧值 50.0，rawFieldValue 必须保留 50.125。
    AnalogValue rolledBack = field;
    rolledBack.REALVALUE = 50.0;
    rolledBack.BREAKLIMIT = 2;
    expectEq(db.updateYcImage(rolledBack), arp::rtdb::kOk, "updateYcImage rollback");

    std::vector<std::int64_t> ids;
    ids.push_back(101);
    ids.push_back(999);
    std::vector<AnalogRawValue> rawOut;
    std::vector<bool> found;
    WriteStatus status = arp::rtdb::kNotOpen;
    const int hits = db.readYcRawBatch(ids, &rawOut, &found, &status);
    expectEq(status, arp::rtdb::kOk, "readYcRawBatch status");
    expectEq(hits, 1, "readYcRawBatch hits");
    expectTrue(found.size() == 2 && found[0] && !found[1], "readYcRawBatch found mask");
    expectNear(rawOut[0].REALVALUE, 50.0, "REALVALUE keeps scada rolled-back image");
    expectNear(rawOut[0].rawFieldValue, 50.125, "rawFieldValue preserves field value");
    expectTrue(rawOut[0].rawFieldMonoMs > 0, "rawFieldMonoMs set by writeYc");
    expectEq(rawOut[0].manual, arp::rtdb::ManualStateNone, "manual state none");

    // 人工置数后，前置再写新值：REALVALUE 保持置数值，rawFieldValue 仍刷新且带出 manual 态。
    AnalogValue manualVal = rolledBack;
    manualVal.REALVALUE = 88.0;
    expectEq(db.setManualYc(manualVal, arp::rtdb::ManualStateSet), arp::rtdb::kOk, "setManualYc");
    field.REALVALUE = 51.75;
    field.CURRENTTIMETAG = 1700000002000LL;
    expectEq(db.writeYc(field), arp::rtdb::kOk, "writeYc while manual set");

    expectEq(db.readYcRawBatch(ids, &rawOut, &found, &status), 1, "readYcRawBatch after manual");
    expectNear(rawOut[0].REALVALUE, 88.0, "REALVALUE stays manual");
    expectNear(rawOut[0].rawFieldValue, 51.75, "rawFieldValue updates even under manual");
    expectEq(rawOut[0].manual, arp::rtdb::ManualStateSet, "manual state reported");

    db.close();
}

AutoSetpointRequest makeReq(std::int64_t kind, std::int64_t id, double val, std::int32_t ctrlType,
                            std::uint32_t epoch, std::uint16_t prio = arp::rtdb::AutoPriorityNormal)
{
    AutoSetpointRequest req = AutoSetpointRequest::empty();
    req.targetKind = kind;
    req.targetId = id;
    req.value = val;
    req.CONTROLTYPE = ctrlType;
    req.objectId = 7;
    req.issuerEpoch = epoch;
    req.priority = prio;
    req.flags = arp::rtdb::AutoFlagNone;
    req.validUntilMonoMs = RtdbMng::monotonicNowMs() + 5000;
    return req;
}

void checkMailboxRulesAndEpoch()
{
    RtdbMng &db = RtdbMng::instance();
    expectEq(db.open(smallCapacity()), arp::rtdb::kOk, "open for mailbox check");
    expectEq(db.autoSetpointCount(), 0, "initial autoSetpointCount 0");
    expectTrue(db.autoSetpointSlotTableSize() >= 8, "autoSetpointSlotTableSize >= 2x cap");

    // 1. 合并禁区硬拦截：0/1/2/3/7/99 全部拒收（kBadArgument），-1/4/5/6 允许。
    std::vector<AutoSetpointRequest> batch;
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 1, 1.0, 0, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 2, 1.0, 1, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 3, 1.0, 2, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 4, 1.0, 3, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 5, 1.0, 7, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 6, 1.0, 99, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 1001, 12.5, -1, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetArpSet, 1001, 99.5, 6, 1,
                            arp::rtdb::AutoPriorityFast));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 1002, 42.0, 4, 1));
    batch.push_back(makeReq(arp::rtdb::SetpointTargetArpSet, 1003, 55.0, 5, 2));
    // 第 5 个唯一目标超过 autoSetpointSlots=4，应返回 kNoSlot。
    batch.push_back(makeReq(arp::rtdb::SetpointTargetControl, 1004, 77.0, 6, 2));

    std::vector<WriteStatus> statuses;
    WriteStatus last = arp::rtdb::kOk;
    const int written = db.writeAutoSetpoints(&batch, &statuses, &last);
    expectEq(written, 4, "4 valid targets written");
    expectEq(db.autoSetpointCount(), 4, "autoSetpointCount == 4");
    expectEq(db.autoSetpointSeq(), 1, "autoSetpointSeq bumped once");
    expectEq(last, arp::rtdb::kNoSlot, "lastStatus records final kNoSlot");
    for (std::size_t i = 0; i < 6; ++i) {
        expectEq(statuses[i], arp::rtdb::kBadArgument, "merge-prohibited type rejected");
    }
    expectEq(statuses[6], arp::rtdb::kOk, "ctrlType -1 accepted");
    expectEq(statuses[7], arp::rtdb::kOk, "ctrlType 6 ARPSET accepted");
    expectEq(statuses[8], arp::rtdb::kOk, "ctrlType 4 accepted");
    expectEq(statuses[9], arp::rtdb::kOk, "ctrlType 5 accepted");
    expectEq(statuses[10], arp::rtdb::kNoSlot, "5th slot returns kNoSlot");
    expectEq(static_cast<long long>(batch[6].reqSeq), 1, "initial reqSeq == 1");
    expectEq(static_cast<long long>(batch[7].reqSeq), 1, "arpset initial reqSeq == 1");

    // 2. 同号不同 targetKind 槽位独立，不撞槽。
    const int slotCtrl = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetControl, 1001);
    const int slotArp = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, 1001);
    expectTrue(slotCtrl >= 0 && slotArp >= 0 && slotCtrl != slotArp,
               "Control and ArpSet same ID occupy distinct slots");

    // 3. 覆写同一目标：reqSeq 递增，最新值覆盖，回执半区不受干扰。
    AutoSetpointResponse ack = AutoSetpointResponse::empty();
    ack.ackReqSeq = 1;
    ack.state = arp::rtdb::AutoDone;
    ack.resultCode = 0;
    ack.lastSentValue = 12.5;
    expectEq(db.ackAutoSetpointAt(slotCtrl, ack), arp::rtdb::kOk, "ack slotCtrl reqSeq=1");

    std::vector<AutoSetpointRequest> update;
    update.push_back(makeReq(arp::rtdb::SetpointTargetControl, 1001, 15.25, 6, 1));
    expectEq(db.writeAutoSetpoints(&update, nullptr, &last), 1, "overwrite existing slot");
    expectEq(static_cast<long long>(update[0].reqSeq), 2, "reqSeq incremented to 2");
    expectEq(db.autoSetpointSeq(), 2, "autoSetpointSeq incremented to 2");

    AutoSetpointRequest readReq = AutoSetpointRequest::empty();
    AutoSetpointResponse readResp = AutoSetpointResponse::empty();
    expectTrue(db.readAutoSetpointAt(slotCtrl, &readReq, &readResp), "readAutoSetpointAt");
    expectNear(readReq.value, 15.25, "overwritten request value");
    expectEq(static_cast<long long>(readReq.reqSeq), 2, "read reqSeq == 2");
    expectEq(static_cast<long long>(readResp.ackReqSeq), 1, "ack half untouched by req write");
    expectNear(readResp.lastSentValue, 12.5, "lastSentValue preserved");

    // 先把 (Control, 1002) ack 到 reqSeq=1，检验 epoch 失效只扫未回执的旧任期槽。
    const int slot1002 = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetControl, 1002);
    AutoSetpointResponse ack1002 = AutoSetpointResponse::empty();
    ack1002.ackReqSeq = 1;
    ack1002.state = arp::rtdb::AutoDone;
    ack1002.lastSentValue = 42.0;
    expectEq(db.ackAutoSetpointAt(slot1002, ack1002), arp::rtdb::kOk, "ack slot1002");

    // 升主到 epoch=2：slotCtrl(epoch=1, req=2 > ack=1) 与 slotArp(epoch=1, req=1 > ack=0) 应失效，
    // slot1002(epoch=1, req=1 == ack=1) 与 slot1003(epoch=2) 保持不动。
    const int invalidated = db.invalidateAutoSetpointsForEpoch(2);
    expectEq(invalidated, 2, "2 pending old-epoch slots invalidated");

    expectTrue(db.readAutoSetpoint(arp::rtdb::SetpointTargetControl, 1001, nullptr, &readResp),
               "read invalidated slotCtrl");
    expectEq(readResp.state, arp::rtdb::AutoStaleEpoch, "slotCtrl marked AutoStaleEpoch");
    expectEq(static_cast<long long>(readResp.ackReqSeq), 2, "slotCtrl ackReqSeq caught up to 2");
    expectNear(readResp.lastSentValue, 12.5, "invalidate preserves lastSentValue");

    expectTrue(db.readAutoSetpoint(arp::rtdb::SetpointTargetControl, 1002, nullptr, &readResp),
               "read already-acked slot1002");
    expectEq(readResp.state, arp::rtdb::AutoDone, "already-acked old-epoch slot stays AutoDone");

    expectTrue(db.readAutoSetpoint(arp::rtdb::SetpointTargetArpSet, 1003, nullptr, &readResp),
               "read current-epoch slot1003");
    expectEq(readResp.state, arp::rtdb::AutoIdle, "current-epoch pending slot untouched");

    db.close();
}

void checkVirtualDownAndTargetFilter()
{
    RtdbMng &db = RtdbMng::instance();
    expectEq(db.open(smallCapacity()), arp::rtdb::kOk, "open for virtual/filter check");

    // 1. 挂牌门铃与控制心跳。
    expectEq(db.signGeneration(), 0, "initial signGeneration 0");
    db.bumpSignGeneration();
    db.bumpSignGeneration();
    expectEq(db.signGeneration(), 2, "signGeneration bumped twice");
    expectEq(db.controlBeatMs(), 0, "initial controlBeatMs 0");
    expectEq(db.beatControl(0), arp::rtdb::kBadArgument, "beatControl rejects 0");
    expectEq(db.beatControl(1700000012345LL), arp::rtdb::kOk, "beatControl ok");
    expectEq(db.controlBeatMs(), 1700000012345LL, "controlBeatMs readback");

    // 2. 虚装置下行队列 + 只读游标 + 满队背压。
    QueueCursor cursor = db.cursorAtEnd(arp::rtdb::kQueueVirtualDown);
    for (int i = 1; i <= 4; ++i) {
        CommandValue cmd = CommandValue::empty();
        cmd.CTRLSIGNALID = 500 + i;
        cmd.targetKind = (i % 2 == 0) ? arp::rtdb::SetpointTargetArpSet
                                      : arp::rtdb::SetpointTargetControl;
        cmd.SETTINGVALUE = 10.0 * i;
        expectEq(db.writeVirtualDown(cmd), arp::rtdb::kOk, "writeVirtualDown ok");
    }
    CommandValue overflow = CommandValue::empty();
    overflow.CTRLSIGNALID = 599;
    expectEq(db.writeVirtualDown(overflow), arp::rtdb::kQueueFull, "writeVirtualDown full");
    expectEq(db.virtualDownCount(), 4, "virtualDownCount == 4");

    std::vector<CommandValue> seen;
    std::uint64_t lost = 99;
    expectEq(db.readVirtualDownSince(&cursor, &seen, 10, &lost), 4, "readVirtualDownSince 4");
    expectEq(static_cast<long long>(lost), 0, "readVirtualDownSince lost 0");
    expectEq(seen[1].CTRLSIGNALID, 502, "cursor sees 502");
    expectEq(seen[1].targetKind, arp::rtdb::SetpointTargetArpSet, "cursor preserves targetKind");

    CommandValue popped = CommandValue::empty();
    expectTrue(db.popVirtualDown(&popped), "popVirtualDown 1");
    expectEq(popped.CTRLSIGNALID, 501, "popVirtualDown FIFO 501");
    expectEq(db.virtualDownCount(), 3, "virtualDownCount == 3");

    // 3. popControlDownForTargets 按 (targetKind, id) 精准过滤，同号不误弹。
    CommandValue c1 = CommandValue::empty();
    c1.targetKind = arp::rtdb::SetpointTargetControl;
    c1.CTRLSIGNALID = 10;
    CommandValue c2 = CommandValue::empty();
    c2.targetKind = arp::rtdb::SetpointTargetArpSet;
    c2.CTRLSIGNALID = 10;
    CommandValue c3 = CommandValue::empty();
    c3.targetKind = arp::rtdb::SetpointTargetControl;
    c3.CTRLSIGNALID = 20;
    expectEq(db.writeControlDown(c1), arp::rtdb::kOk, "writeControlDown c1");
    expectEq(db.writeControlDown(c2), arp::rtdb::kOk, "writeControlDown c2");
    expectEq(db.writeControlDown(c3), arp::rtdb::kOk, "writeControlDown c3");

    const ControlTargetKey frontB[] = {{arp::rtdb::SetpointTargetArpSet, 10}};
    const ControlTargetKey frontA[] = {
        {arp::rtdb::SetpointTargetControl, 10},
        {arp::rtdb::SetpointTargetControl, 20}
    };
    CommandValue out = CommandValue::empty();
    expectTrue(!db.popControlDownForTargets(frontB, 1, &out),
               "frontB does not pop Control:10 despite same numeric ID");
    expectEq(db.controlDownCount(), 3, "queue untouched when head does not match");

    expectTrue(db.popControlDownForTargets(frontA, 2, &out), "frontA pops Control:10");
    expectEq(out.targetKind, arp::rtdb::SetpointTargetControl, "popped targetKind Control");
    expectEq(out.CTRLSIGNALID, 10, "popped id 10");

    expectTrue(!db.popControlDownForTargets(frontA, 2, &out), "frontA does not pop ArpSet:10");
    expectTrue(db.popControlDownForTargets(frontB, 1, &out), "frontB pops ArpSet:10");
    expectEq(out.targetKind, arp::rtdb::SetpointTargetArpSet, "popped targetKind ArpSet");
    expectEq(out.CTRLSIGNALID, 10, "popped id 10 (ArpSet)");

    expectTrue(db.popControlDownForTargets(frontA, 2, &out), "frontA pops Control:20");
    expectEq(out.CTRLSIGNALID, 20, "popped id 20");
    expectEq(db.controlDownCount(), 0, "controlDown empty");

    db.close();
}

class MailboxWriterThread : public QThread {
public:
    MailboxWriterThread(RtdbMng *db, int iterations, std::atomic<bool> *done)
        : m_db(db)
        , m_iterations(iterations)
        , m_done(done)
    {
    }

protected:
    void run() override
    {
        for (int i = 1; i <= m_iterations; ++i) {
            std::vector<AutoSetpointRequest> reqs;
            AutoSetpointRequest req = AutoSetpointRequest::empty();
            req.targetKind = arp::rtdb::SetpointTargetArpSet;
            req.targetId = 777;
            req.value = static_cast<double>(i) * 1.5;
            req.CONTROLTYPE = 6;
            req.objectId = i;
            req.issuerEpoch = static_cast<std::uint32_t>(i);
            req.priority = arp::rtdb::AutoPriorityFast;
            req.flags = arp::rtdb::AutoFlagPeriodicRefresh;
            req.validUntilMonoMs = static_cast<std::int64_t>(i) * 10;
            reqs.push_back(req);
            m_db->writeAutoSetpoints(&reqs);
        }
        m_done->store(true, std::memory_order_release);
    }

private:
    RtdbMng *m_db;
    int m_iterations;
    std::atomic<bool> *m_done;
};

class MailboxAckThread : public QThread {
public:
    MailboxAckThread(RtdbMng *db, int slotIndex, std::atomic<bool> *done)
        : m_db(db)
        , m_slotIndex(slotIndex)
        , m_done(done)
    {
    }

protected:
    void run() override
    {
        std::uint64_t seq = 1;
        while (!m_done->load(std::memory_order_acquire)) {
            AutoSetpointResponse resp = AutoSetpointResponse::empty();
            resp.ackReqSeq = seq;
            resp.state = arp::rtdb::AutoDone;
            resp.resultCode = static_cast<std::int64_t>(seq % 4);
            resp.lastSentValue = static_cast<double>(seq) * 2.0;
            resp.ackMonoMs = static_cast<std::int64_t>(seq) * 100;
            m_db->ackAutoSetpointAt(m_slotIndex, resp);
            seq += 1;
        }
    }

private:
    RtdbMng *m_db;
    int m_slotIndex;
    std::atomic<bool> *m_done;
};

void checkConcurrentMailboxReadWrite()
{
    RtdbMng &db = RtdbMng::instance();
    expectEq(db.open(smallCapacity()), arp::rtdb::kOk, "open for concurrent stress");
    std::vector<AutoSetpointRequest> init;
    init.push_back(makeReq(arp::rtdb::SetpointTargetArpSet, 777, 1.5, 6, 1));
    init[0].objectId = 1;
    init[0].validUntilMonoMs = 10;
    expectEq(db.writeAutoSetpoints(&init), 1, "seed concurrent slot");
    const int slotIdx = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, 777);
    expectTrue(slotIdx >= 0, "find seeded slot");

    std::atomic<bool> done(false);
    MailboxWriterThread writer(&db, 2000, &done);
    MailboxAckThread acker(&db, slotIdx, &done);
    writer.start();
    acker.start();

    bool reqConsistent = true;
    bool ackConsistent = true;
    int reads = 0;
    while (!done.load(std::memory_order_acquire)) {
        AutoSetpointRequest req = AutoSetpointRequest::empty();
        AutoSetpointResponse resp = AutoSetpointResponse::empty();
        if (db.readAutoSetpointAt(slotIdx, &req, &resp)) {
            reads += 1;
            const double expectedVal = static_cast<double>(req.objectId) * 1.5;
            if (std::fabs(req.value - expectedVal) > 1e-9
                || req.issuerEpoch != static_cast<std::uint32_t>(req.objectId)
                || req.validUntilMonoMs != static_cast<std::int64_t>(req.objectId) * 10) {
                reqConsistent = false;
                break;
            }
            if (resp.ackReqSeq > 0) {
                const double expectedSent = static_cast<double>(resp.ackReqSeq) * 2.0;
                if (std::fabs(resp.lastSentValue - expectedSent) > 1e-9
                    || resp.ackMonoMs != static_cast<std::int64_t>(resp.ackReqSeq) * 100) {
                    ackConsistent = false;
                    break;
                }
            }
        }
    }
    writer.wait();
    acker.wait();
    expectTrue(reads > 0, "concurrent lock-free reads executed");
    expectTrue(reqConsistent, "zero torn reads on Cache Line 0 (request half)");
    expectTrue(ackConsistent, "zero torn reads on Cache Line 1 (response half)");

    db.close();
}

void checkTakeoverRepair()
{
    const quint32 suffix = QRandomGenerator::global()->generate();
    const std::string instance = QStringLiteral("rtdb_mb_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(suffix, 8, 16, QLatin1Char('0'))
        .toStdString();

    RtdbMng &db = RtdbMng::instance();
    expectEq(db.createShared(instance, smallCapacity()), arp::rtdb::kOk, "createShared takeover");

    std::vector<AutoSetpointRequest> init;
    init.push_back(makeReq(arp::rtdb::SetpointTargetControl, 3001, 25.0, 6, 3));
    expectEq(db.writeAutoSetpoints(&init), 1, "seed mailbox slot in shm");
    const int slotIdx = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetControl, 3001);
    expectTrue(slotIdx >= 0, "slotIdx valid in shm");

    // 附加一个独立映射，模拟持锁者崩溃留下奇数 reqSeqLock / ackSeqLock 与撕裂的 virtualDown 队列头。
    QSharedMemory raw;
    raw.setKey(QStringLiteral("arp3000.") + QString::fromStdString(instance)
               + QStringLiteral(".rtdb"));
    expectTrue(raw.attach(), "raw QSharedMemory attach for fault injection");
    unsigned char *base = static_cast<unsigned char *>(raw.data());
    arp::rtdb::shm::ShmHeader *header = reinterpret_cast<arp::rtdb::shm::ShmHeader *>(base);
    arp::rtdb::shm::AutoSetpointSlot *slotTable =
        reinterpret_cast<arp::rtdb::shm::AutoSetpointSlot *>(base + header->autoSetpointOffset);
    arp::rtdb::shm::QueueHeader *vq =
        reinterpret_cast<arp::rtdb::shm::QueueHeader *>(base + header->virtualDownOffset);

    slotTable[slotIdx].reqSeqLock.storeRelaxed(5u);
    slotTable[slotIdx].ackSeqLock.storeRelaxed(7u);
    header->autoSetpointCount.storeRelaxed(0u);
    vq->count = 3u;  // 与 tail==0 / pushed==0 矛盾，触发队列复位。
    // 写入不存在的死进程号（2147483000）占锁，触发接管与修复。
    header->lockOwnerStartTime.storeRelaxed(1);
    header->lockOwner.storeRelease(2147483000);

    // 一次无锁读遇到奇数 seqlock 后会自动降级加段锁 → 触发接管 → 修复两个 seqlock 和计数与虚队列。
    AutoSetpointRequest reqOut = AutoSetpointRequest::empty();
    AutoSetpointResponse respOut = AutoSetpointResponse::empty();
    expectTrue(db.readAutoSetpointAt(slotIdx, &reqOut, &respOut),
               "readAutoSetpointAt recovers via takeover");
    expectEq(static_cast<long long>(db.takeoverCount()), 1, "takeoverCount incremented");
    expectEq(static_cast<long long>(slotTable[slotIdx].reqSeqLock.loadAcquire() & 1u), 0,
             "reqSeqLock repaired to even");
    expectEq(static_cast<long long>(slotTable[slotIdx].ackSeqLock.loadAcquire() & 1u), 0,
             "ackSeqLock repaired to even");
    expectEq(db.autoSetpointCount(), 1, "autoSetpointCount recomputed to 1");
    expectEq(db.virtualDownCount(), 0, "corrupted virtualDown queue reset to 0");

    raw.detach();
    db.close();
}

} // namespace

int main(int argc, char *argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf("Usage: %s [--help] [--version]\n", kProgramName);
            return 0;
        }
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::printf("%s %s\n", kProgramName, kProgramVersion);
            return 0;
        }
    }
    QCoreApplication app(argc, argv);

    checkAnalogRawField();
    checkMailboxRulesAndEpoch();
    checkVirtualDownAndTargetFilter();
    checkConcurrentMailboxReadWrite();
    checkTakeoverRepair();

    if (g_failed != 0) {
        std::fprintf(stderr, "%s: %d of %d checks failed\n", kProgramName, g_failed, g_checks);
        return 1;
    }
    std::printf("%s: all %d checks passed\n", kProgramName, g_checks);
    return 0;
}
