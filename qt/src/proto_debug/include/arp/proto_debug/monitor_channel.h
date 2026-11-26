#ifndef ARP_PROTO_DEBUG_MONITOR_CHANNEL_H
#define ARP_PROTO_DEBUG_MONITOR_CHANNEL_H

#include "arp/proto_debug/export.h"

#include "arp/proto_debug/monitor_types.h"

#include <QByteArray>
#include <QString>

namespace arp {
namespace proto_debug {

// 报文监视通道：前置进程把收发的报文推给报文监视页。走本地套接字（Windows 命名管道、
// Linux Unix 域套接字），只在本机。
//
// 线格式：每条前面 4 字节大端长度，后面是内容。内容的第一个字节说明是什么：
//   1  报文记录（encodeRecord，版本 1）
//   2  端口状态（encodePortStatus，版本 1）
// 不认识的、字段越界的整条丢弃，不猜；所以只认报文记录的旧订阅方照样能用。

// 一条记录编码后的长度上限。超过时订阅方认为通道错乱，断开重连。
const int kMaxWireRecordBytes = 1024 * 1024;

// 按实时库实例名取通道名：同一实例的前置进程和报文监视页用同一个名字。
// 自检的实例名每次运行唯一，通道名也就唯一。
ARP_PROTO_DEBUG_EXPORT QString monitorChannelName(const QString& instanceName);

ARP_PROTO_DEBUG_EXPORT QByteArray encodeRecord(const DebugRecord& record);
// 失败时 record 不变。成功时补齐十六进制原文。
ARP_PROTO_DEBUG_EXPORT bool decodeRecord(const QByteArray& bytes, DebugRecord* record);

// 带 4 字节长度头的一帧，直接写到套接字。
ARP_PROTO_DEBUG_EXPORT QByteArray frameRecord(const DebugRecord& record);

ARP_PROTO_DEBUG_EXPORT QByteArray encodePortStatus(const PortStatus& status);
// 失败时 status 不变。
ARP_PROTO_DEBUG_EXPORT bool decodePortStatus(const QByteArray& bytes, PortStatus* status);
ARP_PROTO_DEBUG_EXPORT QByteArray framePortStatus(const PortStatus& status);

}  // namespace proto_debug
}  // namespace arp

#endif
