#ifndef ARP_PROTOCOL_CP56TIME_H
#define ARP_PROTOCOL_CP56TIME_H

#include "arp/protocol/types.h"

namespace arp {
namespace protocol {

// CP56Time2a 的年份按 2000+yy 解释，yy 为 0..99。
SessionError encodeCp56(const QDateTime& time, quint8 out[7]);
SessionError decodeCp56(const quint8 in[7], QDateTime* time, bool* invalid);

// IEC 60870-5-103 四字节时标：毫秒、分、时。
SessionError encodeCp32(const QDateTime& time, quint8 out[4]);
SessionError decodeCp32(const quint8 in[4], int* millisecond, int* minute, int* hour, bool* invalid);

}  // namespace protocol
}  // namespace arp

#endif
