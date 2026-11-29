#ifndef ARP_FRONT_RTDB_SINK_H
#define ARP_FRONT_RTDB_SINK_H

#include <cstdint>
#include <deque>

#include "arp/protocol/types.h"
#include "arp/rtdb/capacity_warning.h"
#include "arp/rtdb/rtdb_mng.h"

namespace arp {
namespace front {

// 前置进程写实时库的出口。遥测写 RTANALOG 断面并压遥测队列；遥信写 RTDIGITAL 断面并压遥信队列；
// SOE 压 SOE 队列，队列满时暂存有界重试缓冲并在后续写入或周期心跳中补刷，避免保护突发 SOE 丢失。
// 品质对应 STATUS 列，0 表示有效；时间对应 CURRENTTIMETAG，按 Unix 纪元毫秒。
// 因容量被拒（点数到上限、队列满）时写错误日志，说明是实时库容量不够、上限多大（同一种问题每分钟最多一条）。
class RtdbSink {
public:
    explicit RtdbSink(rtdb::RtdbMng* db);

    rtdb::WriteStatus writeAnalog(std::int64_t ycSignalId, double value, std::int64_t status,
                                  std::int64_t timeMs);
    rtdb::WriteStatus writeDigital(std::int64_t yxSignalId, double value, std::int64_t status,
                                   std::int64_t timeMs);
    // 累计量（遥脉，RTPOWER）：写断面并入遥脉队列。
    rtdb::WriteStatus writePower(std::int64_t ymSignalId, double value, std::int64_t status,
                                 std::int64_t timeMs);
    rtdb::WriteStatus writeSoe(std::int64_t yxSignalId, double value, std::int64_t status,
                               std::int64_t timeMs);
    // 将因队列满暂存的 SOE 按先入先出补刷到实时库，返回本次成功补刷的条数。
    int flushPendingSoe();
    int pendingSoeCount() const;

    // 遥控结果：CTRLSIGNALID、controlStep、resultCode（取值见 scada 的 records.h）、时间。
    rtdb::WriteStatus writeControlResult(std::int64_t ctrlSignalId, std::int64_t controlStep,
                                         std::int64_t resultCode, std::int64_t timeMs);

    // 通讯中断：把一个点的品质置无效（STATUS 加 IV 0x80），值保持断面里的值，断面里还没有的写 0。
    // role 为 RoleAnalog、RoleDigital、RolePower，其他角色不写。和普通写入一样进队列。
    rtdb::WriteStatus markInvalid(protocol::PointRole role, std::int64_t signalId,
                                  std::int64_t timeMs);

    // 被拒绝（队列满、库未附着等）的写入次数。
    int rejectedCount() const;

private:
    rtdb::WriteStatus recordStatus(rtdb::WriteStatus status, rtdb::CapacityWarning::Target target,
                                   std::int64_t pointId);

    rtdb::RtdbMng* m_db;
    int m_rejected;
    rtdb::CapacityWarning m_capacityWarning;
    std::deque<rtdb::SoeValue> m_pendingSoe;
};

}  // namespace front
}  // namespace arp

#endif
