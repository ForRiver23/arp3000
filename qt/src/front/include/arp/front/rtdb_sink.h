#ifndef ARP_FRONT_RTDB_SINK_H
#define ARP_FRONT_RTDB_SINK_H

#include <cstdint>

#include "arp/rtdb/rtdb_mng.h"

namespace arp {
namespace front {

// 前置进程写实时库的出口。遥测写 RTANALOG 断面并压遥测队列；遥信写 RTDIGITAL 断面并压遥信队列；
// SOE 只压 SOE 队列。品质对应 STATUS 列，0 表示有效；时间对应 CURRENTTIMETAG，按 Unix 纪元毫秒。
// 队列满时 rtdb 整笔拒绝，这里只计数，不重试。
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

    // 遥控结果：CTRLSIGNALID、controlStep、resultCode（取值见 scada 的 records.h）、时间。
    rtdb::WriteStatus writeControlResult(std::int64_t ctrlSignalId, std::int64_t controlStep,
                                         std::int64_t resultCode, std::int64_t timeMs);

    // 被拒绝（队列满、库未附着等）的写入次数。
    int rejectedCount() const;

private:
    rtdb::WriteStatus recordStatus(rtdb::WriteStatus status);

    rtdb::RtdbMng* m_db;
    int m_rejected;
};

}  // namespace front
}  // namespace arp

#endif
