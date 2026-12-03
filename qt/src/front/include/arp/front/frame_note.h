#ifndef ARP_FRONT_FRAME_NOTE_H
#define ARP_FRONT_FRAME_NOTE_H

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/front/export.h"
#include "arp/front/port_config.h"
#include "arp/proto_debug/monitor_types.h"

namespace arp {
namespace front {

// 报文监视里一帧的类别和一行解析。解析只写规约的标准助记符和字段名（I、S、U，M_ME_NC_1，
// COT，FC 等），不随界面语言变；类别由报文监视页翻成界面文字。
// 解不开的帧 parsed 为假、brief 为空，记录照样保留十六进制原文。
struct FrameNote {
    proto_debug::MessageCategory category;
    QString brief;
    bool parsed;

    FrameNote() : category(proto_debug::kCatRaw), brief(), parsed(false) {}
};

// 把传输一次交来的字节按规约切成帧：IEC 104、Modbus TCP、IEC 103 按帧头和长度切；
// Modbus RTU 没有长度字段，整段算一帧。切不开的尾部单独成一段，不丢字节。
ARP_FRONT_IO_EXPORT QVector<QByteArray> splitFrames(PortKind kind, const QByteArray& bytes);
// splitFrames 切出的段数，不拷贝字节：没有订阅方时照样累计收发帧数用。
ARP_FRONT_IO_EXPORT int countFrames(PortKind kind, const QByteArray& bytes);

// sent 为真表示本端（主站）发出，Modbus 用它区分请求和应答。
ARP_FRONT_IO_EXPORT FrameNote describeFrame(PortKind kind, const QByteArray& frame, bool sent);

}  // namespace front
}  // namespace arp

#endif
