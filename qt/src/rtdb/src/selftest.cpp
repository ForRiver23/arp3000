#include "arp/rtdb/rtdb_mng.h"

#include <atomic>
#include <ctime>
#include <cstdio>
#include <string>
#include <cstring>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <vector>

namespace {

int g_failed = 0;

void expectTrue(bool cond, const char *name)
{
    if (!cond) {
        std::fprintf(stderr, "FAIL %s\n", name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char *name)
{
    if (actual != expected) {
        std::fprintf(stderr,
                     "FAIL %s actual=%lld expected=%lld\n",
                     name,
                     actual,
                     expected);
        g_failed += 1;
    }
}

void expectStatus(arp::rtdb::WriteStatus actual,
                  arp::rtdb::WriteStatus expected,
                  const char *name)
{
    expectEq(static_cast<long long>(actual), static_cast<long long>(expected), name);
}

void expectDouble(double actual, double expected, const char *name)
{
    if (actual != expected) {
        std::fprintf(stderr, "FAIL %s double mismatch\n", name);
        g_failed += 1;
    }
}

using arp::rtdb::AnalogValue;
using arp::rtdb::Capacity;
using arp::rtdb::CommandValue;
using arp::rtdb::DigitalValue;
using arp::rtdb::PowerValue;
using arp::rtdb::RtdbMng;
using arp::rtdb::SoeValue;
using arp::rtdb::WriteStatus;
using arp::rtdb::kAlreadyOpen;
using arp::rtdb::kBadArgument;
using arp::rtdb::kNoSegment;
using arp::rtdb::kNoSlot;
using arp::rtdb::kNotOpen;
using arp::rtdb::kOk;
using arp::rtdb::kQueueFull;

Capacity capOf(int analog, int digital, int yc, int yx, int soe, int command)
{
    Capacity capacity;
    capacity.analogPoints = analog;
    capacity.digitalPoints = digital;
    capacity.ycQueue = yc;
    capacity.yxQueue = yx;
    capacity.soeQueue = soe;
    capacity.commandQueue = command;
    return capacity;
}

AnalogValue makeYc(std::int64_t id, double realValue, std::int64_t status, std::int64_t timeTag)
{
    AnalogValue value;
    value.YCSIGNALID = id;
    value.REALVALUE = realValue;
    value.STATUS = status;
    value.CURRENTTIMETAG = timeTag;
    value.BREAKLIMIT = 0;
    return value;
}

DigitalValue makeYx(std::int64_t id, double realValue, std::int64_t status, std::int64_t timeTag)
{
    DigitalValue value;
    value.YXSIGNALID = id;
    value.REALVALUE = realValue;
    value.STATUS = status;
    value.CURRENTTIMETAG = timeTag;
    value.unacked = 0;
    return value;
}

SoeValue makeSoe(std::int64_t id, double realValue, std::int64_t status, std::int64_t timeTag)
{
    SoeValue value;
    value.YXSIGNALID = id;
    value.REALVALUE = realValue;
    value.STATUS = status;
    value.CURRENTTIMETAG = timeTag;
    return value;
}

CommandValue makeCommand(std::int64_t id,
                         std::int64_t controlType,
                         std::int64_t operType,
                         double setting)
{
    CommandValue value = CommandValue();
    value.CTRLSIGNALID = id;
    value.CONTROLTYPE = controlType;
    value.OPERTYPE = operType;
    value.SETTINGVALUE = setting;
    value.controlStep = 0;
    return value;
}

void reopen(const Capacity &capacity, const char *name)
{
    RtdbMng::instance().close();
    expectStatus(RtdbMng::instance().open(capacity), kOk, name);
}

void testClosed()
{
    RtdbMng &db = RtdbMng::instance();
    db.close();
    expectTrue(!db.isOpen(), "closed");
    expectEq(db.sharedBytes(), 0, "closed bytes");
    const AnalogValue analog = makeYc(1, 1.0, 0, 0);
    expectStatus(db.writeYc(analog), kNotOpen, "write closed");
    AnalogValue out = makeYc(0, 0.0, 0, 0);
    expectTrue(!db.readYc(1, &out), "read closed");
    expectTrue(!db.popYc(&out), "pop closed");
    expectTrue(!db.popYx(nullptr), "null pop yx");
    expectTrue(!db.readYc(1, nullptr), "null read");
}

void testZeroCapacity()
{
    RtdbMng &db = RtdbMng::instance();
    db.close();
    Capacity empty;
    expectStatus(db.open(empty), kOk, "empty open");
    expectTrue(db.sharedBytes() > 0, "empty bytes");
    expectStatus(db.writeYc(makeYc(1, 1.0, 0, 1)), kNoSlot, "empty yc");
    expectStatus(db.writeYx(makeYx(1, 1.0, 0, 1)), kNoSlot, "empty yx");
    expectStatus(db.writeSoe(makeSoe(1, 1.0, 0, 1)), kQueueFull, "empty soe");
    expectStatus(db.writeCommand(makeCommand(1, 1, 1, 1.0)), kQueueFull, "empty command");
}

void testFourQueues()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(8, 8, 8, 8, 8, 8), "four open");
    const std::uint32_t small = db.sharedBytes();

    expectStatus(db.writeYc(makeYc(0, 0.0, 0, 0)), kOk, "yc zero id");
    expectStatus(db.writeYc(makeYc(10000000000LL, 12.5, 0x21, 1710000000123LL)), kOk, "yc big");
    expectStatus(db.writeYc(makeYc(10000000000LL, 2.0, 4, 1710000000999LL)), kOk, "yc update");

    AnalogValue yc = makeYc(0, 0.0, 0, 0);
    expectTrue(db.readYc(10000000000LL, &yc), "read yc");
    expectDouble(yc.REALVALUE, 2.0, "yc value");
    expectEq(yc.STATUS, 4, "yc status");
    expectEq(yc.CURRENTTIMETAG, 1710000000999LL, "yc time");
    expectEq(db.analogCount(), 2, "analog count");
    expectEq(db.ycCount(), 3, "yc depth");

    expectTrue(db.popYc(&yc), "pop yc 0");
    expectEq(yc.YCSIGNALID, 0, "fifo id 0");
    expectTrue(db.popYc(&yc), "pop yc 1");
    expectDouble(yc.REALVALUE, 12.5, "fifo old value");
    expectTrue(db.popYc(&yc), "pop yc 2");
    expectDouble(yc.REALVALUE, 2.0, "fifo new value");
    expectTrue(!db.popYc(&yc), "yc empty");
    expectTrue(db.readYc(10000000000LL, &yc), "image remains");
    expectDouble(yc.REALVALUE, 2.0, "image value");

    expectStatus(db.writeYx(makeYx(7, 1.0, 8, 1711111111111LL)), kOk, "yx");
    expectStatus(db.writeSoe(makeSoe(7, 0.0, 8, 1711111111222LL)), kOk, "soe");
    DigitalValue yx = makeYx(0, 0.0, 0, 0);
    expectTrue(db.readYx(7, &yx), "read yx");
    expectDouble(yx.REALVALUE, 1.0, "yx unchanged by soe");
    expectEq(yx.CURRENTTIMETAG, 1711111111111LL, "yx time");
    expectEq(db.digitalCount(), 1, "digital count");
    expectEq(db.soeCount(), 1, "soe depth");
    expectTrue(!db.readYx(99, &yx), "missing yx");

    SoeValue soe = makeSoe(0, 0.0, 0, 0);
    expectTrue(db.popSoe(&soe), "pop soe");
    expectEq(soe.YXSIGNALID, 7, "soe id");
    expectDouble(soe.REALVALUE, 0.0, "soe value");
    expectEq(soe.STATUS, 8, "soe status");
    expectEq(soe.CURRENTTIMETAG, 1711111111222LL, "soe time");
    expectTrue(db.popYx(&yx), "pop yx");
    expectDouble(yx.REALVALUE, 1.0, "yx queue value");

    expectStatus(db.writeCommand(makeCommand(42, 3, 1, -12.5)), kOk, "command");
    CommandValue command = makeCommand(0, 0, 0, 0.0);
    expectTrue(db.popCommand(&command), "pop command");
    expectEq(command.CTRLSIGNALID, 42, "ctrl id");
    expectEq(command.CONTROLTYPE, 3, "control type");
    expectEq(command.OPERTYPE, 1, "oper type");
    expectDouble(command.SETTINGVALUE, -12.5, "setting");
    expectTrue(!db.popCommand(&command), "command empty");

    expectEq(db.ycCount(), 0, "yc drained");
    expectEq(db.yxCount(), 0, "yx drained");
    expectEq(db.soeCount(), 0, "soe drained");
    expectEq(db.commandCount(), 0, "command drained");

    db.close();
    expectStatus(db.open(capOf(32, 32, 32, 32, 32, 32)), kOk, "reopen larger");
    expectTrue(db.sharedBytes() > small, "runtime capacity");
    expectTrue(!db.readYc(10000000000LL, &yc), "reopen clears image");
}

void testBackpressure()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(4, 4, 1, 1, 1, 1), "backpressure open");

    expectStatus(db.writeYc(makeYc(1, 1.0, 1, 10)), kOk, "yc first");
    expectStatus(db.writeYc(makeYc(1, 9.0, 2, 11)), kQueueFull, "yc full keeps image");
    AnalogValue yc = makeYc(0, 0.0, 0, 0);
    expectTrue(db.readYc(1, &yc), "yc still there");
    expectDouble(yc.REALVALUE, 1.0, "yc old value kept");
    expectEq(yc.STATUS, 1, "yc old status kept");
    expectEq(yc.CURRENTTIMETAG, 10, "yc old time kept");
    expectStatus(db.writeYc(makeYc(2, 3.0, 1, 12)), kQueueFull, "new yc blocked");
    expectTrue(!db.readYc(2, &yc), "blocked yc absent");
    expectEq(db.analogCount(), 1, "analog count held");
    expectEq(db.ycCount(), 1, "yc depth held");

    expectStatus(db.writeYx(makeYx(5, 1.0, 1, 20)), kOk, "yx first");
    expectStatus(db.writeYx(makeYx(5, 0.0, 2, 21)), kQueueFull, "yx full");
    DigitalValue yx = makeYx(0, 0.0, 0, 0);
    expectTrue(db.readYx(5, &yx), "yx kept");
    expectDouble(yx.REALVALUE, 1.0, "yx value kept");

    expectStatus(db.writeSoe(makeSoe(5, 1.0, 1, 30)), kOk, "soe first");
    expectStatus(db.writeSoe(makeSoe(5, 0.0, 1, 31)), kQueueFull, "soe full");
    expectEq(db.soeCount(), 1, "soe depth held");
    expectDouble(yx.REALVALUE, 1.0, "soe full leaves yx");
    expectTrue(db.readYx(5, &yx), "yx after soe full");
    expectDouble(yx.REALVALUE, 1.0, "yx value after soe");

    expectStatus(db.writeCommand(makeCommand(8, 1, 2, 1.5)), kOk, "command first");
    expectStatus(db.writeCommand(makeCommand(9, 1, 2, 2.5)), kQueueFull, "command full");
    expectEq(db.commandCount(), 1, "command depth held");

    // 一条队列满，不挡住其余三条的已有数据，取出后可以继续写。
    expectTrue(db.popYc(&yc), "pop to relieve yc");
    expectStatus(db.writeYc(makeYc(1, 4.0, 3, 40)), kOk, "yc after pop");
    expectTrue(db.readYc(1, &yc), "yc updated after relief");
    expectDouble(yc.REALVALUE, 4.0, "yc relieved value");

    expectEq(db.yxCount(), 1, "yx still full");
    expectEq(db.soeCount(), 1, "soe still full");
    expectEq(db.commandCount(), 1, "command still full");
}

void testSlotFull()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(1, 1, 4, 4, 1, 1), "slot open");
    expectStatus(db.writeYc(makeYc(1, 1.0, 0, 1)), kOk, "slot first");
    expectStatus(db.writeYc(makeYc(2, 2.0, 0, 2)), kNoSlot, "slot full");
    AnalogValue yc = makeYc(0, 0.0, 0, 0);
    expectTrue(db.readYc(1, &yc), "first slot");
    expectTrue(!db.readYc(2, &yc), "second absent");
    expectEq(db.ycCount(), 1, "queue not filled by rejected point");
}

void testManyPoints()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(128, 1, 128, 1, 1, 1), "many open");
    for (int i = 0; i < 100; ++i) {
        const std::int64_t id = static_cast<std::int64_t>(i) * 17 + 3;
        const WriteStatus status = db.writeYc(makeYc(id, static_cast<double>(i), i, 1000 + i));
        expectStatus(status, kOk, "many write");
    }
    expectEq(db.analogCount(), 100, "many count");
    expectEq(db.ycCount(), 100, "many depth");
    for (int i = 0; i < 100; ++i) {
        const std::int64_t id = static_cast<std::int64_t>(i) * 17 + 3;
        AnalogValue yc = makeYc(0, 0.0, 0, 0);
        expectTrue(db.readYc(id, &yc), "many read");
        expectEq(yc.YCSIGNALID, id, "many id");
        expectDouble(yc.REALVALUE, static_cast<double>(i), "many value");
        expectTrue(db.popYc(&yc), "many pop");
        expectEq(yc.YCSIGNALID, id, "many fifo");
        expectEq(yc.STATUS, i, "many status");
        expectEq(yc.CURRENTTIMETAG, 1000 + i, "many time");
    }
    AnalogValue missing = makeYc(0, 0.0, 0, 0);
    expectTrue(!db.readYc(2, &missing), "many missing");
    expectTrue(!db.popYc(&missing), "many empty");
}

void testOpenGuards()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(2, 2, 2, 2, 2, 2), "guard open");
    expectStatus(db.writeYc(makeYc(3, 1.5, 6, 7)), kOk, "guard write");
    Capacity negative = capOf(2, 2, 2, 2, 2, 2);
    negative.commandQueue = -3;
    expectStatus(db.open(negative), kAlreadyOpen, "second open");
    AnalogValue yc = makeYc(0, 0.0, 0, 0);
    expectTrue(db.readYc(3, &yc), "second open keeps data");
    expectDouble(yc.REALVALUE, 1.5, "kept value");

    db.close();
    expectStatus(db.open(negative), kBadArgument, "negative capacity");
    expectTrue(!db.isOpen(), "still closed");

    Capacity huge;
    huge.analogPoints = 2000000000;
    huge.digitalPoints = 2000000000;
    expectStatus(db.open(huge), kBadArgument, "overflow capacity");
    expectTrue(!db.isOpen(), "overflow closed");
}

class YxWriter : public QThread {
public:
    YxWriter(int first, int count)
        : m_first(first)
        , m_count(count)
        , m_ok(true)
    {
    }

    void run() override
    {
        for (int i = 0; i < m_count; ++i) {
            const std::int64_t id = static_cast<std::int64_t>(m_first) + i;
            const WriteStatus status = RtdbMng::instance().writeYx(makeYx(id, 1.0, 0, 1000 + i));
            if (status != kOk) {
                m_ok = false;
                return;
            }
        }
    }

    bool ok() const
    {
        return m_ok;
    }

private:
    int m_first;
    int m_count;
    bool m_ok;
};

class YxProducer : public QThread {
public:
    explicit YxProducer(int count, std::atomic<int> *done)
        : m_count(count)
        , m_done(done)
        , m_ok(true)
    {
    }

    void run() override
    {
        for (int i = 0; i < m_count; ++i) {
            const DigitalValue value = makeYx(1000 + i, 1.0, 1, 50);
            for (;;) {
                const WriteStatus status = RtdbMng::instance().writeYx(value);
                if (status == kOk) {
                    break;
                }
                if (status != kQueueFull) {
                    m_ok = false;
                    m_done->store(1);
                    return;
                }
                QThread::yieldCurrentThread();
            }
        }
        m_done->store(1);
    }

    bool ok() const
    {
        return m_ok;
    }

private:
    int m_count;
    std::atomic<int> *m_done;
    bool m_ok;
};

class YxConsumer : public QThread {
public:
    YxConsumer(int count, std::atomic<int> *done)
        : m_count(count)
        , m_done(done)
        , m_got(0)
        , m_ok(true)
    {
        for (int i = 0; i < 500; ++i) {
            m_seen[i] = 0;
        }
    }

    void run() override
    {
        const std::clock_t start = std::clock();
        while (m_got < m_count) {
            DigitalValue value = makeYx(0, 0.0, 0, 0);
            if (RtdbMng::instance().popYx(&value)) {
                const std::int64_t index = value.YXSIGNALID - 1000;
                if (index < 0 || index >= m_count || m_seen[index] != 0) {
                    m_ok = false;
                } else {
                    m_seen[index] = 1;
                }
                m_got += 1;
                continue;
            }
            if (m_done->load() == 1 && RtdbMng::instance().yxCount() == 0) {
                break;
            }
            const double seconds = static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC;
            if (seconds > 5.0) {
                m_ok = false;
                return;
            }
            QThread::yieldCurrentThread();
        }
        if (m_got != m_count) {
            m_ok = false;
        }
    }

    bool ok() const
    {
        return m_ok;
    }

private:
    int m_count;
    std::atomic<int> *m_done;
    int m_got;
    bool m_ok;
    char m_seen[500];
};

void testConcurrent()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(1, 400, 1, 400, 1, 1), "writers open");
    YxWriter left(1, 200);
    YxWriter right(201, 200);
    left.start();
    right.start();
    left.wait();
    right.wait();
    expectTrue(left.ok(), "left writer");
    expectTrue(right.ok(), "right writer");
    expectEq(db.digitalCount(), 400, "writer points");
    expectEq(db.yxCount(), 400, "writer queue");

    reopen(capOf(1, 500, 1, 64, 1, 1), "pressure open");
    std::atomic<int> done(0);
    YxProducer producer(500, &done);
    YxConsumer consumer(500, &done);
    consumer.start();
    producer.start();
    producer.wait();
    consumer.wait();
    expectTrue(producer.ok(), "producer");
    expectTrue(consumer.ok(), "consumer backpressure");
    expectEq(db.digitalCount(), 500, "pressure points");
    expectEq(db.yxCount(), 0, "pressure drained");
}

// 批量读：2000 点一次加锁读出，与逐点读的结果一致；不存在的点标为未找到。
// 耗时打印出来，并设一个宽的上限。这个上限只防止批量读退化成逐点加锁那样的数量级。
void testBatchRead()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(2048, 4, 2048, 1, 1, 1), "batch open");
    const int count = 2000;
    std::vector<std::int64_t> ids;
    for (int i = 0; i < count; ++i) {
        const std::int64_t id = static_cast<std::int64_t>(i) * 3 + 1;
        ids.push_back(id);
        expectStatus(db.writeYc(makeYc(id, static_cast<double>(i) * 0.5, i % 7, 5000 + i)), kOk,
                     "batch write");
    }
    ids.push_back(999999999LL);
    std::vector<AnalogValue> values;
    std::vector<bool> found;
    QElapsedTimer timer;
    timer.start();
    const int hits = db.readYcBatch(ids, &values, &found);
    const qint64 elapsed = timer.elapsed();
    expectEq(hits, count, "batch hit count");
    expectTrue(!found.back(), "batch missing point is not found");
    for (int i = 0; i < count; ++i) {
        AnalogValue single = makeYc(0, 0.0, 0, 0);
        expectTrue(db.readYc(ids[i], &single), "batch point readable one by one");
        expectTrue(found[i] && values[i].REALVALUE == single.REALVALUE
                       && values[i].STATUS == single.STATUS
                       && values[i].CURRENTTIMETAG == single.CURRENTTIMETAG,
                   "batch value, quality and time match single reads");
    }
    expectTrue(elapsed < 1000, "batch read of 2000 points within budget");
    std::printf("batch read: %d points in %lld ms\n", hits, static_cast<long long>(elapsed));
    db.close();
}

// 成批出队与成批回写：顺序、条数上限、与逐条接口一致，槽满的那条跳过。
void testBatchPopAndImages()
{
    RtdbMng &db = RtdbMng::instance();
    reopen(capOf(4, 4, 8, 8, 1, 1), "batch pop open");
    for (int i = 0; i < 6; ++i) {
        expectStatus(db.writeYc(makeYc(i % 3 + 1, i * 1.5, 0, 100 + i)), kOk, "batch pop yc write");
        expectStatus(db.writeYx(makeYx(i % 2 + 1, i % 2, 0, 200 + i)), kOk, "batch pop yx write");
    }
    std::vector<AnalogValue> analogs;
    expectEq(db.popYcBatch(&analogs, 4), 4, "batch pop honours maxCount");
    expectEq(db.popYcBatch(&analogs, 100), 2, "batch pop takes the rest");
    expectEq(db.popYcBatch(&analogs, 100), 0, "batch pop on empty queue");
    expectEq(static_cast<int>(analogs.size()), 6, "batch pop appends");
    bool ordered = true;
    for (int i = 0; i < 6; ++i) {
        ordered = ordered && analogs[i].YCSIGNALID == i % 3 + 1 && analogs[i].REALVALUE == i * 1.5
            && analogs[i].CURRENTTIMETAG == 100 + i;
    }
    expectTrue(ordered, "batch pop keeps FIFO order");
    std::vector<DigitalValue> digitals;
    expectEq(db.popYxBatch(&digitals, 10), 6, "batch pop yx");
    expectTrue(digitals.size() == 6 && digitals[5].CURRENTTIMETAG == 205, "batch pop yx order");

    std::vector<AnalogValue> images;
    images.push_back(makeYc(1, 7.0, 0x80, 300));
    images.push_back(makeYc(1, 8.0, 0x40, 301));
    images.push_back(makeYc(4, 9.0, 0, 302));
    images.push_back(makeYc(5, 1.0, 0, 303));
    images.back().BREAKLIMIT = 2;
    images[1].BREAKLIMIT = 1;
    // 已有 1、2、3 号点，4 号占第 4 个位置，5 号超过上限被跳过。
    expectEq(db.updateYcImages(images), 3, "batch image update count");
    AnalogValue yc = makeYc(0, 0.0, 0, 0);
    expectTrue(db.readYc(1, &yc) && yc.REALVALUE == 8.0 && yc.STATUS == 0x40 && yc.BREAKLIMIT == 1,
               "batch image update keeps the last value");
    expectTrue(db.readYc(4, &yc) && yc.REALVALUE == 9.0, "batch image update adds a point");
    expectTrue(!db.readYc(5, &yc), "batch image update skips a point over the limit");
    expectEq(db.ycCount(), 0, "batch image update does not queue");
    std::vector<DigitalValue> yxImages;
    yxImages.push_back(makeYx(2, 1.0, 0, 400));
    yxImages.back().unacked = 1;
    expectEq(db.updateYxImages(yxImages), 1, "batch yx image update count");
    DigitalValue yx = makeYx(0, 0.0, 0, 0);
    expectTrue(db.readYx(2, &yx) && yx.unacked == 1 && yx.CURRENTTIMETAG == 400,
               "batch yx image update fields");
    db.close();
    std::vector<AnalogValue> none;
    expectEq(db.popYcBatch(&none, 4), 0, "batch pop when closed");
    expectEq(db.updateYcImages(images), 0, "batch image update when closed");
}

// 遥脉队列：writeYm 同时写断面与队列，队列满时整笔拒绝、断面不改；出队、成批出队、游标。
void testYmQueue()
{
    RtdbMng &db = RtdbMng::instance();
    Capacity capacity = capOf(1, 1, 1, 1, 1, 1);
    capacity.powerPoints = 2;
    capacity.ymQueue = 3;
    reopen(capacity, "ym open");
    PowerValue power;
    power.YMSIGNALID = 7;
    power.STATUS = 0;
    for (int i = 0; i < 3; ++i) {
        power.REALVALUE = 100.0 + i;
        power.CURRENTTIMETAG = 1000 + i;
        expectStatus(db.writeYm(power), kOk, "ym write");
    }
    expectEq(db.ymCount(), 3, "ym depth");
    expectEq(db.queueCount(arp::rtdb::kQueueYm), 3, "ym depth by kind");
    power.REALVALUE = 999.0;
    expectStatus(db.writeYm(power), kQueueFull, "ym full rejects");
    PowerValue image;
    expectTrue(db.readPower(7, &image) && image.REALVALUE == 102.0,
               "ym full leaves the image unchanged");
    arp::rtdb::QueueCursor cursor;
    std::vector<PowerValue> seen;
    std::uint64_t lost = 0;
    expectEq(db.readYmSince(&cursor, &seen, 10, &lost), 3, "ym cursor reads");
    PowerValue first;
    expectTrue(db.popYm(&first) && first.REALVALUE == 100.0, "ym pop FIFO");
    std::vector<PowerValue> rest;
    expectEq(db.popYmBatch(&rest, 10), 2, "ym batch pop");
    expectTrue(rest.size() == 2 && rest[1].CURRENTTIMETAG == 1002, "ym batch order");
    power.YMSIGNALID = 8;
    expectStatus(db.writeYm(power), kOk, "ym second point");
    power.YMSIGNALID = 9;
    expectStatus(db.writeYm(power), kNoSlot, "ym point over the limit");
    expectStatus(db.writePower(power), kNoSlot, "power point over the limit");
    db.close();
    Capacity noQueue = capOf(1, 1, 1, 1, 1, 1);
    noQueue.powerPoints = 2;
    reopen(noQueue, "ym no queue open");
    power.YMSIGNALID = 7;
    expectStatus(db.writeYm(power), kQueueFull, "ym without queue");
    expectStatus(db.writePower(power), kOk, "power image without queue");
    std::vector<PowerValue> powers;
    powers.push_back(power);
    powers.back().YMSIGNALID = 8;
    powers.back().REALVALUE = 5.5;
    powers.push_back(power);
    powers.back().YMSIGNALID = 9;
    expectEq(db.writePowers(powers), 1, "batch power write skips a point over the limit");
    PowerValue eight;
    expectTrue(db.readPower(8, &eight) && eight.REALVALUE == 5.5, "batch power write value");
    expectEq(db.ymCount(), 0, "batch power write does not queue");
    db.close();
}

// 人工置数与封锁（布局 8）：人工操作队列先进先出、满时拒绝；人工状态非 0 的点，
// 前置写入照常入队但不改断面；只写断面的接口不受约束；取消后前置写入恢复改断面；列出人工点。
void testManual()
{
    using arp::rtdb::ManualCommand;
    RtdbMng &db = RtdbMng::instance();
    Capacity capacity = capOf(4, 4, 8, 8, 1, 1);
    capacity.powerPoints = 4;
    capacity.ymQueue = 8;
    capacity.manualQueue = 2;
    reopen(capacity, "manual open");

    ManualCommand command;
    std::memset(&command, 0, sizeof(command));
    command.action = arp::rtdb::ManualActionSet;
    command.pointType = arp::rtdb::ManualPointAnalog;
    command.pointId = 11;
    command.value = 42.5;
    std::strcpy(command.operatorName, "op");
    expectStatus(db.writeManual(command), kOk, "manual write 1");
    command.action = arp::rtdb::ManualActionCancel;
    expectStatus(db.writeManual(command), kOk, "manual write 2");
    expectStatus(db.writeManual(command), kQueueFull, "manual queue full");
    expectEq(db.manualCount(), 2, "manual depth");
    ManualCommand out;
    expectTrue(db.popManual(&out) && out.action == arp::rtdb::ManualActionSet
                   && out.value == 42.5 && std::strcmp(out.operatorName, "op") == 0,
               "manual pop FIFO");
    expectTrue(db.popManual(&out) && out.action == arp::rtdb::ManualActionCancel,
               "manual pop second");
    expectTrue(!db.popManual(&out), "manual queue empty");

    // 遥测：置数建槽，前置写入入队不改断面。
    expectEq(db.manualState(arp::rtdb::ManualPointAnalog, 11), -1, "manual state of a missing point");
    expectStatus(db.setManualYc(makeYc(11, 42.5, 0x20, 500), 3), kBadArgument,
                 "manual state out of range");
    expectStatus(db.setManualYc(makeYc(11, 42.5, 0x20, 500), arp::rtdb::ManualStateSet), kOk,
                 "manual set analog");
    expectEq(db.manualState(arp::rtdb::ManualPointAnalog, 11), arp::rtdb::ManualStateSet,
             "manual state set");
    expectStatus(db.writeYc(makeYc(11, 7.0, 0, 600)), kOk, "front write on a held analog");
    AnalogValue analog;
    expectTrue(db.readYc(11, &analog) && analog.REALVALUE == 42.5 && analog.STATUS == 0x20,
               "held analog image unchanged by the front");
    AnalogValue queued;
    expectTrue(db.popYc(&queued) && queued.REALVALUE == 7.0, "front value still queued");
    expectStatus(db.updateYcImage(makeYc(11, 43.0, 0x20, 700)), kOk, "image write on held point");
    expectTrue(db.readYc(11, &analog) && analog.REALVALUE == 43.0
                   && db.manualState(arp::rtdb::ManualPointAnalog, 11) == arp::rtdb::ManualStateSet,
               "image-only write ignores the hold and keeps the state");

    // 遥信封锁、遥脉置数。
    expectStatus(db.writeYx(makeYx(21, 1.0, 0, 100)), kOk, "front digital");
    DigitalValue digital;
    db.readYx(21, &digital);
    digital.STATUS |= 0x10;
    expectStatus(db.setManualYx(digital, arp::rtdb::ManualStateBlocked), kOk, "manual block digital");
    expectStatus(db.writeYx(makeYx(21, 0.0, 0, 200)), kOk, "front write on a blocked digital");
    expectTrue(db.readYx(21, &digital) && digital.REALVALUE == 1.0 && digital.STATUS == 0x10,
               "blocked digital image frozen");
    PowerValue power;
    power.YMSIGNALID = 31;
    power.REALVALUE = 1000.0;
    power.STATUS = 0x20;
    power.CURRENTTIMETAG = 100;
    expectStatus(db.setManualPower(power, arp::rtdb::ManualStateSet), kOk, "manual set power");
    power.REALVALUE = 5.0;
    power.STATUS = 0;
    expectStatus(db.writeYm(power), kOk, "front write on a held power point");
    PowerValue powerImage;
    expectTrue(db.readPower(31, &powerImage) && powerImage.REALVALUE == 1000.0,
               "held power image unchanged by the front");

    std::vector<std::int64_t> ids;
    std::vector<int> states;
    expectEq(db.readManualPoints(arp::rtdb::ManualPointAnalog, &ids, &states), 1, "list analog");
    expectTrue(ids.size() == 1 && ids[0] == 11 && states[0] == arp::rtdb::ManualStateSet,
               "listed analog");
    expectEq(db.readManualPoints(arp::rtdb::ManualPointDigital, &ids, &states), 1, "list digital");
    expectTrue(states.size() == 1 && states[0] == arp::rtdb::ManualStateBlocked, "listed digital");
    expectEq(db.readManualPoints(arp::rtdb::ManualPointPower, &ids, &states), 1, "list power");
    expectEq(db.readManualPoints(9, &ids, &states), 0, "list of an unknown table");

    // 取消：恢复值、状态清零，之后前置写入照常改断面。
    expectStatus(db.setManualYc(makeYc(11, 7.0, 0, 600), arp::rtdb::ManualStateNone), kOk,
                 "manual cancel analog");
    expectStatus(db.writeYc(makeYc(11, 8.0, 0, 800)), kOk, "front write after cancel");
    expectTrue(db.readYc(11, &analog) && analog.REALVALUE == 8.0, "front changes the image again");
    expectEq(db.readManualPoints(arp::rtdb::ManualPointAnalog, &ids, &states), 0,
             "no analog listed after cancel");
    db.close();
}

// 节点角色与确认、命令队列的只读游标（布局 9）。
void testNodeRoleAndCursors()
{
    RtdbMng &db = RtdbMng::instance();
    db.close();
    expectEq(db.nodeRole(), -1, "node role when closed");
    Capacity capacity = capOf(1, 1, 1, 1, 1, 4);
    capacity.ackQueue = 4;
    reopen(capacity, "role open");
    expectEq(db.nodeRole(), arp::rtdb::NodeRoleUnknown, "node role starts unknown");
    expectStatus(db.setNodeRole(arp::rtdb::NodeRoleStandby), kOk, "set standby");
    expectEq(db.nodeRole(), arp::rtdb::NodeRoleStandby, "node role standby");
    expectStatus(db.setNodeRole(7), kBadArgument, "node role out of range");
    expectEq(db.nodeRole(), arp::rtdb::NodeRoleStandby, "bad role leaves the role");

    arp::rtdb::QueueCursor ackCursor = db.cursorAtEnd(arp::rtdb::kQueueAck);
    arp::rtdb::QueueCursor commandCursor = db.cursorAtEnd(arp::rtdb::kQueueCommand);
    arp::rtdb::AckValue ack;
    std::memset(&ack, 0, sizeof(ack));
    ack.YXSIGNALID = 5;
    std::strcpy(ack.ackPerson, "op");
    expectStatus(db.writeAck(ack), kOk, "ack written");
    expectStatus(db.writeCommand(makeCommand(9, 0, 1, 0.0)), kOk, "command written");
    arp::rtdb::AckValue popped;
    expectTrue(db.popAck(&popped), "ack consumed by scada");
    std::vector<arp::rtdb::AckValue> acks;
    std::uint64_t lost = 0;
    expectEq(db.readAckSince(&ackCursor, &acks, 8, &lost), 1, "ack cursor still reads it");
    expectTrue(acks.size() == 1 && acks[0].YXSIGNALID == 5 && lost == 0, "ack cursor record");
    expectEq(db.readAckSince(&ackCursor, &acks, 8, &lost), 0, "ack cursor at end");
    std::vector<CommandValue> commands;
    expectEq(db.readCommandSince(&commandCursor, &commands, 8, &lost), 1, "command cursor reads");
    expectTrue(commands.size() == 1 && commands[0].CTRLSIGNALID == 9, "command cursor record");
    expectEq(db.commandCount(), 1, "command cursor does not consume");
    db.close();
    Capacity manualCapacity = capOf(1, 1, 1, 1, 1, 1);
    manualCapacity.manualQueue = 2;
    reopen(manualCapacity, "manual cursor open");
    arp::rtdb::QueueCursor manualCursor = db.cursorAtEnd(arp::rtdb::kQueueManual);
    arp::rtdb::ManualCommand manual;
    std::memset(&manual, 0, sizeof(manual));
    manual.action = arp::rtdb::ManualActionBlock;
    manual.pointId = 4;
    expectStatus(db.writeManual(manual), kOk, "manual written for the cursor");
    std::vector<arp::rtdb::ManualCommand> manuals;
    expectEq(db.readManualSince(&manualCursor, &manuals, 4, &lost), 1, "manual cursor reads");
    expectTrue(manuals.size() == 1 && manuals[0].pointId == 4, "manual cursor record");
    expectEq(db.manualCount(), 1, "manual cursor does not consume");
    db.close();
}

// 跨进程后端的入口检查。真正的跨进程读写在 arp_rtdb_ipc_check 里做。
void testSharedGuards()
{
    RtdbMng &db = RtdbMng::instance();
    db.close();
    expectTrue(!RtdbMng::validInstanceName(""), "empty instance name");
    expectTrue(!RtdbMng::validInstanceName("a/b"), "slash instance name");
    expectTrue(!RtdbMng::validInstanceName("a.b"), "dot instance name");
    expectTrue(!RtdbMng::validInstanceName(std::string(65, 'a')), "long instance name");
    expectTrue(RtdbMng::validInstanceName("selftest_01-A"), "good instance name");
    expectStatus(db.createShared("bad name", capOf(1, 1, 1, 1, 1, 1)), kBadArgument,
                 "create bad name");
    expectStatus(db.createShared("selftest_neg", capOf(-1, 1, 1, 1, 1, 1)), kBadArgument,
                 "create negative capacity");
    expectStatus(db.attachShared("selftest_missing_segment"), kNoSegment,
                 "attach missing segment");
    expectTrue(!db.isOpen(), "shared guards leave closed");
    expectTrue(!db.isShared(), "shared guards not shared");
}

// 定长文本字段：在字符边界上截断，读回到第一个 0 为止。
void testUtf8Field()
{
    using arp::rtdb::copyUtf8Field;
    using arp::rtdb::utf8Field;
    CommandValue command = CommandValue();
    std::string han;
    for (int i = 0; i < 21; ++i) {
        han += "值";
    }
    // 21 个汉字正好 63 字节，原样放下。
    copyUtf8Field(han, command.operatorName, sizeof(command.operatorName));
    expectTrue(utf8Field(command.operatorName, sizeof(command.operatorName)) == han,
               "63 bytes of UTF-8 fit");
    // 多一个字节：最后一个汉字放不下，整个去掉，不留半个。
    copyUtf8Field("a" + han, command.operatorName, sizeof(command.operatorName));
    expectTrue(utf8Field(command.operatorName, sizeof(command.operatorName))
                   == "a" + han.substr(0, 60),
               "truncated on a character boundary");
    expectEq(command.operatorName[63], 0, "field stays terminated");
    copyUtf8Field("监护人", command.supervisorName, sizeof(command.supervisorName));
    expectTrue(utf8Field(command.supervisorName, sizeof(command.supervisorName)) == "监护人",
               "short text round-trips");
    // 没有 0 结尾的字段（别的程序写满了）读满 size 字节。
    char full[4] = {'a', 'b', 'c', 'd'};
    expectTrue(utf8Field(full, sizeof(full)) == "abcd", "unterminated field reads its size");
}

// 请求编号：不为 0，高 32 位是本进程号，接连取的不重复。
void testRequestId()
{
    const std::int64_t first = arp::rtdb::newRequestId();
    const std::int64_t second = arp::rtdb::newRequestId();
    expectTrue(first != 0 && second != 0 && first != second, "request ids are distinct and non-zero");
    expectEq(first >> 32, QCoreApplication::applicationPid() & 0x7fffffff,
             "request id carries the process id");
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication application(argc, argv);
    (void)application;
    testClosed();
    testZeroCapacity();
    testFourQueues();
    testBackpressure();
    testSlotFull();
    testManyPoints();
    testOpenGuards();
    testConcurrent();
    testSharedGuards();
    testBatchRead();
    testBatchPopAndImages();
    testYmQueue();
    testManual();
    testNodeRoleAndCursors();
    testUtf8Field();
    testRequestId();
    RtdbMng::instance().close();
    if (g_failed == 0) {
        std::printf("arp_rtdb_selftest ok\n");
        return 0;
    }
    std::fprintf(stderr, "arp_rtdb_selftest failed %d\n", g_failed);
    return 1;
}
