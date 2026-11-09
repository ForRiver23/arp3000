#ifndef ARP_RTDB_RTDB_MNG_H
#define ARP_RTDB_RTDB_MNG_H

#include <cstdint>

namespace arp {
namespace rtdb {

// rtdbmng 的进程内共享内存。
// 遥测、遥信、SOE、命令四条队列对应 interProcessConfig.xml 的队列概念，
// 数据放在本进程的一块内存里。容量由 open 的运行参数决定。
//
// 遥测点值用 RTANALOG 已有列，遥信和 SOE 点值用 RTDIGITAL 已有列：
//   REALVALUE       值
//   STATUS          品质
//   CURRENTTIMETAG  时间。原列是 DATE，这里按 Unix 纪元毫秒存放。
// 主键是 YCSIGNALID、YXSIGNALID。
// 命令队列用 RTCONTROL 已有列：CTRLSIGNALID、CONTROLTYPE、OPERTYPE、SETTINGVALUE。
//
// 断面按主键覆盖，记录保留到 close。队列是先进先出。
// 队列已满时这一笔整笔拒绝，断面和队列都保持原样。

enum WriteStatus {
    kOk = 0,
    kNotOpen = 1,
    kBadArgument = 2,
    kNoSlot = 3,
    kQueueFull = 4,
    kAlreadyOpen = 5,
    kNoMemory = 6
};

enum QueueKind {
    kQueueYc = 0,
    kQueueYx = 1,
    kQueueSoe = 2,
    kQueueCommand = 3
};

// 断面槽数和队列深度。0 表示这块不接收对应数据。负值会被 open 拒绝。
struct Capacity {
    int analogPoints;
    int digitalPoints;
    int ycQueue;
    int yxQueue;
    int soeQueue;
    int commandQueue;

    Capacity()
        : analogPoints(0)
        , digitalPoints(0)
        , ycQueue(0)
        , yxQueue(0)
        , soeQueue(0)
        , commandQueue(0)
    {
    }
};

struct AnalogValue {
    std::int64_t YCSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

struct DigitalValue {
    std::int64_t YXSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

struct SoeValue {
    std::int64_t YXSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

struct CommandValue {
    std::int64_t CTRLSIGNALID;
    std::int64_t CONTROLTYPE;
    std::int64_t OPERTYPE;
    double SETTINGVALUE;
};

// 整个进程共用 instance() 持有的那一块内存。
class RtdbMng {
public:
    static RtdbMng &instance();

    ~RtdbMng();

    WriteStatus open(const Capacity &capacity);
    void close();
    bool isOpen() const;

    // open 之后是共享内存字节数，close 之后为 0。
    std::uint32_t sharedBytes() const;

    // 写入遥测断面，并压入遥测队列。
    WriteStatus writeYc(const AnalogValue &value);
    // 写入遥信断面，并压入遥信队列。
    WriteStatus writeYx(const DigitalValue &value);
    // 只压入 SOE 队列，不改遥信断面。
    WriteStatus writeSoe(const SoeValue &value);
    // 只压入命令队列。
    WriteStatus writeCommand(const CommandValue &value);

    bool readYc(std::int64_t ycSignalId, AnalogValue *out) const;
    bool readYx(std::int64_t yxSignalId, DigitalValue *out) const;

    bool popYc(AnalogValue *out);
    bool popYx(DigitalValue *out);
    bool popSoe(SoeValue *out);
    bool popCommand(CommandValue *out);

    int queueCount(QueueKind kind) const;
    int ycCount() const;
    int yxCount() const;
    int soeCount() const;
    int commandCount() const;
    int analogCount() const;
    int digitalCount() const;

private:
    RtdbMng();
    RtdbMng(const RtdbMng &) = delete;
    RtdbMng &operator=(const RtdbMng &) = delete;

    // 调用方须已持有互斥量。
    bool usable() const;

    struct Impl;
    Impl *impl_;
};

} // namespace rtdb
} // namespace arp

#endif
