#ifndef ARP_PROTOCOL_CP56TIME_H
#define ARP_PROTOCOL_CP56TIME_H

#include "arp/protocol/export.h"

#include "arp/protocol/types.h"

namespace arp {
namespace protocol {

// CP56Time2a 的年份按 2000+yy 解释，yy 为 0..99。不带时基参数的两个函数按 UTC 编解码。
ARP_PROTOCOL_EXPORT SessionError encodeCp56(const QDateTime& time, quint8 out[7]);
ARP_PROTOCOL_EXPORT SessionError decodeCp56(const quint8 in[7], QDateTime* time, bool* invalid);
// 指定时基：Qt::UTC 或 Qt::LocalTime。国内调度和装置多按北京时间填 CP56Time2a，由端口配置决定。
ARP_PROTOCOL_EXPORT SessionError encodeCp56(const QDateTime& time, Qt::TimeSpec timeSpec, quint8 out[7]);
ARP_PROTOCOL_EXPORT SessionError decodeCp56(const quint8 in[7], Qt::TimeSpec timeSpec, QDateTime* time, bool* invalid);

// IEC 60870-5-103 四字节时标：毫秒、分、时。不带时基的重载按 UTC 编码。
ARP_PROTOCOL_EXPORT SessionError encodeCp32(const QDateTime& time, quint8 out[4]);
ARP_PROTOCOL_EXPORT SessionError encodeCp32(const QDateTime& time, Qt::TimeSpec timeSpec, quint8 out[4]);
ARP_PROTOCOL_EXPORT SessionError decodeCp32(const quint8 in[4], int* millisecond, int* minute, int* hour, bool* invalid);

}  // namespace protocol
}  // namespace arp

#endif
