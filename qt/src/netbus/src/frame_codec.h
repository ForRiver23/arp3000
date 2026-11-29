#ifndef ARP_NETBUS_FRAME_CODEC_H
#define ARP_NETBUS_FRAME_CODEC_H

#include "arp/netbus/net_bus.h"

#include <QByteArray>
#include <QtGlobal>

namespace arp {
namespace netbus {

// 线上帧：20 字节帧头加正文。多字节字段全部是网络字节序（大端）。
//   偏移 0   4 字节  魔数 0x41524E50（ASCII "ARNP"），用来识别是否为本协议的流
//   偏移 4   2 字节  版本号，当前为 1
//   偏移 6   1 字节  平面号：0 为 A，1 为 B。接收端与套接字所在平面核对
//   偏移 7   1 字节  帧类别：0 数据帧，1 心跳帧
//   偏移 8   4 字节  正文长度。心跳帧为 0
//   偏移 12  8 字节  发送序号。同一报文的 A、B 两份序号相同，接收端据此去重
// 数据帧正文依次为：
//   1 字节长度 + 发送进程名（UTF-8）
//   1 字节长度 + 接收进程名（UTF-8）
//   1 字节个数，随后每个是 1 字节长度 + 节点字段名（ASCII，即 NodeEndpoint 的字段名）
//   4 字节载荷长度 + 载荷
// 字段名只有已有列的名字，不编列，也不携带节点 IP。

const int kFrameHeaderBytes = 20;
// 正文上限。小于 UDP 单包上限，TCP 上沿用同一上限，便于两路行为一致。
const int kFrameMaxBodyBytes = 60000;
// 版本 2（HMAC-SHA256 认证帧）在正文末尾附加 32 字节认证码。
const int kFrameHmacBytes = 32;
const quint32 kFrameMagic = 0x41524E50u;
const quint16 kFrameVersion = 1;
const quint16 kFrameVersionAuth = 2;

struct Frame {
    NetPlane plane;
    bool heartbeat;
    quint64 sequence;
    QByteArray body;

    Frame()
        : plane(kNetA)
        , heartbeat(false)
        , sequence(0) {
    }
};

enum FrameStatus {
    kFrameOk = 0,
    kFrameNeedMore = 1,
    kFrameBad = 2
};

class FrameCodec {
public:
    static QByteArray encodeFrame(NetPlane plane,
                                  bool heartbeat,
                                  quint64 sequence,
                                  const QByteArray& body,
                                  const QByteArray& authSecret = QByteArray());
    // 从字节流指定偏移解出一帧。数据不够返回 kFrameNeedMore，格式或认证错误返回 kFrameBad。
    // consumed 返回本帧占的总字节数（含认证码），调用方据此推进读偏移。
    static FrameStatus decodeFrame(const QByteArray& bytes,
                                   int offset,
                                   Frame* frame,
                                   int* consumed,
                                   const QByteArray& authSecret = QByteArray());
    static FrameStatus decodeFrame(const QByteArray& bytes,
                                   Frame* frame,
                                   int* consumed,
                                   const QByteArray& authSecret = QByteArray());
    static bool encodeBody(const Message& message, QByteArray* body);
    static bool decodeBody(const QByteArray& body, Message* message);
};

}  // namespace netbus
}  // namespace arp

#endif
