#include "arp/rtdb/rtdb_mng.h"

#include <atomic>
#include <climits>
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
    // 空指针防御。
    copyUtf8Field("abc", nullptr, 8);
    expectTrue(utf8Field(nullptr, 8).empty(), "null utf8Field returns empty");
    expectTrue(utf8Field(nullptr, 0).empty(), "null zero-size utf8Field returns empty");
}

// 边界与防溢出检查：超大 maxCount 按队列容量裁剪、非法队列种类返回 0、心跳非法值与时钟回拨。
void testBoundaryGuards()
{
    RtdbMng &db = RtdbMng::instance();
    Capacity capacity = capOf(4, 4, 4, 4, 4, 4);
    capacity.powerPoints = 4;
    capacity.ymQueue = 4;
    reopen(capacity, "boundary open");
    expectStatus(db.writeYc(makeYc(1, 2.5, 0, 100)), kOk, "boundary write yc");
    expectEq(db.queueCount(static_cast<arp::rtdb::QueueKind>(99)), 0,
             "invalid QueueKind returns 0 instead of ycCount");

    arp::rtdb::QueueCursor ycCursor;
    std::vector<AnalogValue> ycSeen;
    std::uint64_t lost = 0;
    expectEq(db.readYcSince(&ycCursor, &ycSeen, INT_MAX, &lost), 1,
             "readYcSince clamps INT_MAX safely");
    expectTrue(ycSeen.size() == 1 && ycSeen[0].YCSIGNALID == 1, "readYcSince content");

    arp::rtdb::QueueCursor cmdCursor;
    std::vector<CommandValue> cmdSeen;
    expectEq(db.readCommandSince(&cmdCursor, &cmdSeen, INT_MAX, &lost), 0,
             "readCommandSince clamps INT_MAX on empty queue");

    std::vector<AnalogValue> popped;
    expectEq(db.popYcBatch(&popped, INT_MAX), 1, "popYcBatch clamps INT_MAX safely");
    std::vector<DigitalValue> yxPopped;
    expectEq(db.popYxBatch(&yxPopped, INT_MAX), 0, "popYxBatch clamps INT_MAX on empty queue");
    std::vector<PowerValue> ymPopped;
    expectEq(db.popYmBatch(&ymPopped, INT_MAX), 0, "popYmBatch clamps INT_MAX on empty queue");

    expectStatus(db.beatData(0), kBadArgument, "beatData rejects 0");
    expectStatus(db.beatData(-5), kBadArgument, "beatData rejects negative");
    expectStatus(db.beatData(100000), kOk, "beatData accepts positive timestamp");
    expectTrue(!db.dataStale(105000), "beat within limit is fresh");
    expectTrue(db.dataStale(111000), "beat past limit is stale");
    expectTrue(db.dataStale(80000), "backward clock jump beyond limit is stale");
    db.close();
}

template <typename T>
bool isAllZero(const T &value)
{
    unsigned char zeros[sizeof(T)];
    std::memset(zeros, 0, sizeof(zeros));
    return std::memcmp(&value, zeros, sizeof(T)) == 0;
}

// 布局 15 新接口用的小段：遥测 2 个槽、遥测队列 3 条（成批写的停下与续传靠它），其余够用。
Capacity smallBatchCapacity()
{
    Capacity capacity = capOf(2, 4, 3, 4, 4, 4);
    capacity.powerPoints = 4;
    capacity.ymQueue = 4;
    capacity.controlDownQueue = 4;
    return capacity;
}

// 八种记录的 empty() 全零；readYc 在未打开、空指针时的状态出参，且不改调用方的值。
void testEmptyAndReadStatus()
{
    expectTrue(isAllZero(AnalogValue::empty()), "AnalogValue::empty is all zeros");
    expectTrue(isAllZero(DigitalValue::empty()), "DigitalValue::empty is all zeros");
    expectTrue(isAllZero(SoeValue::empty()), "SoeValue::empty is all zeros");
    expectTrue(isAllZero(PowerValue::empty()), "PowerValue::empty is all zeros");
    expectTrue(isAllZero(CommandValue::empty()), "CommandValue::empty is all zeros");
    expectTrue(isAllZero(arp::rtdb::ControlResult::empty()), "ControlResult::empty is all zeros");
    expectTrue(isAllZero(arp::rtdb::AckValue::empty()), "AckValue::empty is all zeros");
    expectTrue(isAllZero(arp::rtdb::ManualCommand::empty()), "ManualCommand::empty is all zeros");

    RtdbMng &db = RtdbMng::instance();
    db.close();
    AnalogValue sentinel = makeYc(77, 77.0, 7, 700);
    WriteStatus status = kOk;
    expectTrue(!db.readYc(1, &sentinel, &status), "readYc closed returns false");
    expectStatus(status, kNotOpen, "readYc closed status kNotOpen");
    expectDouble(sentinel.REALVALUE, 77.0, "readYc closed does not clobber out");
    expectTrue(!db.readYc(1, nullptr, &status), "readYc null returns false");
    expectStatus(status, kBadArgument, "readYc null status kBadArgument");
}

// writeYcBatch：kNoSlot 跳过接着写；kQueueFull 停下，这条和后面的都不写、断面不变；
// processed 指向停下的那条，消费后从那里续传，不重复入队。
void testWriteYcBatch()
{
    RtdbMng &db = RtdbMng::instance();
    WriteStatus status = kOk;
    reopen(smallBatchCapacity(), "layout15 small open");
    expectStatus(db.writeYc(makeYc(1, 1.0, 0, 10)), kOk, "seed slot 1");
    expectStatus(db.writeYc(makeYc(2, 2.0, 0, 20)), kOk, "seed slot 2");
    std::vector<AnalogValue> drain;
    expectEq(db.popYcBatch(&drain, 8, &status), 2, "drain seed yc");
    expectStatus(status, kOk, "popYcBatch status kOk");
    expectEq(db.popYcBatch(&drain, 8, &status), 0, "popYcBatch empty returns 0");
    expectStatus(status, kOk, "popYcBatch empty status kOk");

    // 两个槽已占满、队列空 3 条。依次：写成、点 3 没有槽跳过、写成、写成（队列满前最后一条）、
    // 队列满停下（下标 4）、没写。
    std::vector<AnalogValue> ycBatch;
    ycBatch.push_back(makeYc(1, 10.0, 1, 100));
    ycBatch.push_back(makeYc(3, 30.0, 1, 101));
    ycBatch.push_back(makeYc(2, 20.0, 1, 102));
    ycBatch.push_back(makeYc(1, 11.0, 2, 103));
    ycBatch.push_back(makeYc(2, 21.0, 2, 104));
    ycBatch.push_back(makeYc(1, 12.0, 3, 105));
    std::size_t processed = 99;
    expectEq(db.writeYcBatch(ycBatch, &status, &processed), 3,
             "writeYcBatch skips kNoSlot and stops on kQueueFull");
    expectStatus(status, kQueueFull, "writeYcBatch lastStatus kQueueFull");
    expectEq(static_cast<long long>(processed), 4,
             "writeYcBatch processed points to exact resume index");
    AnalogValue checkYc = AnalogValue::empty();
    expectTrue(db.readYc(2, &checkYc, &status) && checkYc.REALVALUE == 20.0,
               "stopped point 2 image unchanged on kQueueFull");
    expectStatus(status, kOk, "readYc existing status kOk");
    expectTrue(!db.readYc(3, &checkYc, &status), "kNoSlot point absent");
    expectStatus(status, kOk, "readYc missing status kOk");

    drain.clear();
    expectEq(db.popYcBatch(&drain, 8), 3, "pop first batch");
    const std::vector<AnalogValue> tail(ycBatch.begin() + processed, ycBatch.end());
    expectEq(db.writeYcBatch(tail, &status, &processed), 2, "resume tail succeeds");
    expectStatus(status, kOk, "resume tail status kOk");
    expectEq(static_cast<long long>(processed), 2, "resume tail processed all");
    expectTrue(db.readYc(2, &checkYc) && checkYc.REALVALUE == 21.0, "resumed point 2 updated");
    expectTrue(db.readYc(1, &checkYc) && checkYc.REALVALUE == 12.0, "resumed point 1 updated");
    db.close();
}

// writeYxBatch、writeYmBatch、writeSoeBatch 与 popSoeBatch（先进先出），以及 readYcBatch 的空 ids。
void testOtherBatches()
{
    RtdbMng &db = RtdbMng::instance();
    WriteStatus status = kOk;
    reopen(smallBatchCapacity(), "layout15 batches open");
    std::vector<DigitalValue> yxBatch;
    yxBatch.push_back(makeYx(10, 1.0, 0, 200));
    yxBatch.push_back(makeYx(11, 0.0, 0, 201));
    expectEq(db.writeYxBatch(yxBatch, &status), 2, "writeYxBatch ok");
    expectStatus(status, kOk, "writeYxBatch status kOk");

    std::vector<PowerValue> ymBatch;
    PowerValue pv = PowerValue::empty();
    pv.YMSIGNALID = 50;
    pv.REALVALUE = 123.5;
    pv.CURRENTTIMETAG = 300;
    ymBatch.push_back(pv);
    pv.YMSIGNALID = 51;
    pv.REALVALUE = 456.5;
    ymBatch.push_back(pv);
    expectEq(db.writeYmBatch(ymBatch, &status), 2, "writeYmBatch ok");
    expectStatus(status, kOk, "writeYmBatch status kOk");
    expectEq(db.ymCount(), 2, "writeYmBatch queued");

    std::vector<SoeValue> soeBatch;
    for (int i = 0; i < 4; ++i) {
        soeBatch.push_back(makeSoe(100 + i, 1.0, 0, 400 + i));
    }
    expectEq(db.writeSoeBatch(soeBatch, &status), 4, "writeSoeBatch ok");
    expectStatus(status, kOk, "writeSoeBatch status kOk");
    std::vector<SoeValue> poppedSoe;
    expectEq(db.popSoeBatch(&poppedSoe, 2, &status), 2, "popSoeBatch first 2");
    expectStatus(status, kOk, "popSoeBatch status kOk");
    expectEq(db.popSoeBatch(&poppedSoe, 10, &status), 2, "popSoeBatch remaining 2");
    expectTrue(poppedSoe.size() == 4 && poppedSoe[0].YXSIGNALID == 100
                   && poppedSoe[3].YXSIGNALID == 103,
               "popSoeBatch preserves FIFO order");

    std::vector<std::int64_t> emptyIds;
    std::vector<AnalogValue> batchOut;
    std::vector<bool> batchFound;
    expectEq(db.readYcBatch(emptyIds, &batchOut, &batchFound, &status), 0,
             "readYcBatch empty ids returns 0");
    expectStatus(status, kOk, "readYcBatch empty ids status kOk");
    expectTrue(batchOut.empty() && batchFound.empty(), "readYcBatch empty clears outputs");
    db.close();
}

// 遥控下行队列的只读游标：cursorAtEnd、readControlDownSince；没有新记录时不分配内存；
// 非法队列种类报 kBadArgument。
void testControlDownCursor()
{
    RtdbMng &db = RtdbMng::instance();
    WriteStatus status = kOk;
    reopen(smallBatchCapacity(), "layout15 control down open");
    arp::rtdb::QueueCursor cdCursor = db.cursorAtEnd(arp::rtdb::kQueueControlDown, &status);
    expectStatus(status, kOk, "cursorAtEnd kQueueControlDown status kOk");
    CommandValue cdCmd = CommandValue::empty();
    cdCmd.CTRLSIGNALID = 777;
    cdCmd.controlStep = 2;
    expectStatus(db.writeControlDown(cdCmd), kOk, "writeControlDown");
    std::vector<CommandValue> cdSeen;
    std::uint64_t lost = 0;
    expectEq(db.readControlDownSince(&cdCursor, &cdSeen, 8, &lost, &status), 1,
             "readControlDownSince reads 1");
    expectStatus(status, kOk, "readControlDownSince status kOk");
    expectTrue(cdSeen.size() == 1 && cdSeen[0].CTRLSIGNALID == 777 && lost == 0,
               "readControlDownSince content");

    std::vector<CommandValue> emptyPoll;
    expectEq(db.readControlDownSince(&cdCursor, &emptyPoll, 100000, &lost, &status), 0,
             "empty cursor poll returns 0");
    expectStatus(status, kOk, "empty cursor poll status kOk");
    expectEq(static_cast<long long>(emptyPoll.capacity()), 0,
             "empty cursor poll allocates nothing");
    db.cursorAtEnd(static_cast<arp::rtdb::QueueKind>(99), &status);
    expectStatus(status, kBadArgument, "cursorAtEnd invalid kind status kBadArgument");
    db.close();
}

// 读出的遥测是否正好 count 条，主键依次是 first、first + 1……
bool ycIdsRun(const std::vector<AnalogValue> &values, std::int64_t first, int count)
{
    if (values.size() != static_cast<std::size_t>(count)) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (values[static_cast<std::size_t>(i)].YCSIGNALID != first + i) {
            return false;
        }
    }
    return true;
}

// 队列绕回后 readYcSince、popYcBatch 按两段拷贝，内容与次序不变；
// 超过 kBatchChunk（256）条的 updateYcImages 分片持锁，全部写进。
void testQueueWrapAndChunks()
{
    RtdbMng &db = RtdbMng::instance();
    WriteStatus status = kOk;
    std::uint64_t lost = 0;
    reopen(capOf(600, 4, 6, 4, 4, 4), "layout15 wrap and chunk open");
    arp::rtdb::QueueCursor wrapCursor = db.cursorAtEnd(arp::rtdb::kQueueYc);
    for (int i = 1; i <= 4; ++i) {
        expectStatus(db.writeYc(makeYc(i, static_cast<double>(i), 0, i)), kOk, "wrap seed");
    }
    std::vector<AnalogValue> wrapPop;
    expectEq(db.popYcBatch(&wrapPop, 4), 4, "wrap pop seed to move head to 4");
    expectEq(db.readYcSince(&wrapCursor, &wrapPop, 4, &lost), 4, "wrap cursor catches up to 4");
    // 现在队头、队尾都在 4，容量 6：再写 5 条占 4、5、0、1、2 号槽，跨过环的末尾。
    for (int i = 5; i <= 9; ++i) {
        expectStatus(db.writeYc(makeYc(i, static_cast<double>(i), 0, i)), kOk, "wrap push");
    }
    std::vector<AnalogValue> wrapRead;
    expectEq(db.readYcSince(&wrapCursor, &wrapRead, 6, &lost, &status), 5,
             "wrap readYcSince two-segment copy");
    expectStatus(status, kOk, "wrap readYcSince status kOk");
    expectEq(static_cast<long long>(lost), 0, "wrap readYcSince zero lost");
    expectTrue(ycIdsRun(wrapRead, 5, 5), "wrap readYcSince order across ring boundary");

    wrapPop.clear();
    expectEq(db.popYcBatch(&wrapPop, 6, &status), 5, "wrap popYcBatch two-segment copy");
    expectStatus(status, kOk, "wrap popYcBatch status kOk");
    expectTrue(ycIdsRun(wrapPop, 5, 5), "wrap popYcBatch order across ring boundary");

    std::vector<AnalogValue> chunkImages;
    for (int i = 1; i <= 600; ++i) {
        chunkImages.push_back(makeYc(i, static_cast<double>(i) * 2.0, 3, 1000 + i));
    }
    expectEq(db.updateYcImages(chunkImages, &status), 600,
             "updateYcImages >256 chunked writes all 600");
    expectStatus(status, kOk, "updateYcImages 600 status kOk");
    AnalogValue checkYc = AnalogValue::empty();
    expectTrue(db.readYc(1, &checkYc) && checkYc.REALVALUE == 2.0
                   && db.readYc(600, &checkYc) && checkYc.REALVALUE == 1200.0,
               "updateYcImages 600 boundary points readable");
    db.close();
}

// 队列满断面兜底写入（update*ImageFromField）：尊重人工态、保留 BREAKLIMIT/unacked、推进 overflowGeneration。
void testOverflowFallback()
{
    RtdbMng &db = RtdbMng::instance();
    Capacity cap = smallBatchCapacity();
    cap.ycQueue = 1;
    cap.yxQueue = 1;
    cap.ymQueue = 1;
    reopen(cap, "overflow fallback open");
    expectEq(static_cast<long long>(db.overflowGeneration()), 0, "overflowGen starts at 0");

    // 1. 遥测：非人工点更新值与品质并保留 BREAKLIMIT，人工置数点不被覆盖。
    AnalogValue yc1 = makeYc(1, 10.0, 0, 100);
    yc1.BREAKLIMIT = 2;
    expectStatus(db.updateYcImage(yc1), kOk, "overflow fallback: seed yc1 with BREAKLIMIT");
    AnalogValue yc2 = makeYc(2, 99.0, 0x20, 100);
    expectStatus(db.setManualYc(yc2, arp::rtdb::ManualStateSet), kOk,
                 "overflow fallback: set manual yc2");
    AnalogValue yc1Field = makeYc(1, 15.5, 0x80, 200);
    yc1Field.BREAKLIMIT = 0;
    expectStatus(db.updateYcImageFromField(yc1Field), kOk,
                 "overflow fallback: updateYcImageFromField non-manual");
    AnalogValue yc2Field = makeYc(2, 12.0, 0x00, 200);
    expectStatus(db.updateYcImageFromField(yc2Field), kOk,
                 "overflow fallback: updateYcImageFromField manual");
    AnalogValue outYc = AnalogValue::empty();
    expectTrue(db.readYc(1, &outYc) && outYc.REALVALUE == 15.5 && outYc.STATUS == 0x80
                   && outYc.BREAKLIMIT == 2,
               "overflow fallback: yc1 image updated and BREAKLIMIT preserved");
    expectTrue(db.readYc(2, &outYc) && outYc.REALVALUE == 99.0 && outYc.STATUS == 0x20,
               "overflow fallback: manual yc2 protected from field fallback");
    expectEq(static_cast<long long>(db.overflowGeneration()), 2,
             "overflow fallback: overflowGen incremented");

    // 2. 遥信：非人工点更新并保留 unacked，封锁点不受影响。
    DigitalValue yx1 = makeYx(10, 1.0, 0, 100);
    yx1.unacked = 1;
    expectStatus(db.updateYxImage(yx1), kOk, "overflow fallback: seed yx1 unacked");
    expectStatus(db.setManualYx(makeYx(11, 0.0, 0x10, 100), arp::rtdb::ManualStateBlocked), kOk,
                 "overflow fallback: block yx11");
    expectStatus(db.updateYxImageFromField(makeYx(10, 0.0, 0x80, 200)), kOk,
                 "overflow fallback: updateYxImageFromField yx10");
    expectStatus(db.updateYxImageFromField(makeYx(11, 1.0, 0x00, 200)), kOk,
                 "overflow fallback: updateYxImageFromField blocked yx11");
    DigitalValue outYx = DigitalValue::empty();
    expectTrue(db.readYx(10, &outYx) && outYx.REALVALUE == 0.0 && outYx.STATUS == 0x80
                   && outYx.unacked == 1,
               "overflow fallback: yx10 updated and unacked preserved");
    expectTrue(db.readYx(11, &outYx) && outYx.REALVALUE == 0.0 && outYx.STATUS == 0x10,
               "overflow fallback: blocked yx11 protected");

    // 2b. 队列旧样本回写（clearOverflow=false）不得反向覆盖溢出兜底新值；对账回写（clearOverflow=true）可收口。
    std::vector<AnalogValue> staleYc;
    staleYc.push_back(makeYc(1, 10.0, 0, 200));  // 同时标旧队列样本
    staleYc.back().BREAKLIMIT = 3;
    db.updateYcImages(staleYc, nullptr, false);
    expectTrue(db.readYc(1, &outYc) && outYc.REALVALUE == 15.5 && outYc.STATUS == 0x80
                   && outYc.BREAKLIMIT == 3,
               "overflow fallback: stale queued yc writeback cannot roll back overflow image");
    std::vector<DigitalValue> staleYx;
    staleYx.push_back(makeYx(10, 1.0, 0, 150));
    db.updateYxImages(staleYx, nullptr, false);
    expectTrue(db.readYx(10, &outYx) && outYx.REALVALUE == 0.0 && outYx.STATUS == 0x80,
               "overflow fallback: stale queued yx writeback cannot roll back overflow image");
    staleYx[0] = makeYx(10, 0.0, 0x80, 200);
    staleYx[0].unacked = 1;
    db.updateYxImages(staleYx, nullptr, true);
    staleYx[0] = makeYx(10, 1.0, 0, 200);
    db.updateYxImages(staleYx, nullptr, false);
    expectTrue(db.readYx(10, &outYx) && outYx.REALVALUE == 1.0 && outYx.STATUS == 0,
               "overflow fallback: clearOverflow=true clears guard for subsequent normal writebacks");

    // 3. 遥脉与显式 recordQueueOverflow。
    PowerValue ym1 = PowerValue::empty();
    ym1.YMSIGNALID = 50;
    ym1.REALVALUE = 321.5;
    ym1.STATUS = 0x80;
    ym1.CURRENTTIMETAG = 300;
    expectStatus(db.updatePowerImageFromField(ym1), kOk, "overflow fallback: power fallback");
    PowerValue outYm = PowerValue::empty();
    expectTrue(db.readPower(50, &outYm) && outYm.REALVALUE == 321.5 && outYm.STATUS == 0x80,
               "overflow fallback: ym50 updated");
    const std::uint32_t before = db.overflowGeneration();
    db.recordQueueOverflow();
    expectEq(static_cast<long long>(db.overflowGeneration()), static_cast<long long>(before + 1u),
             "overflow fallback: recordQueueOverflow increments overflowGen");
    db.close();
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
    testBoundaryGuards();
    testEmptyAndReadStatus();
    testWriteYcBatch();
    testOtherBatches();
    testControlDownCursor();
    testQueueWrapAndChunks();
    testOverflowFallback();
    testRequestId();
    RtdbMng::instance().close();
    if (g_failed == 0) {
        std::printf("arp_rtdb_selftest ok\n");
        return 0;
    }
    std::fprintf(stderr, "arp_rtdb_selftest failed %d\n", g_failed);
    return 1;
}
