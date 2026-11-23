#include "field_writer.h"

// CAN 帧映像（与 protocol 的 CanSession 一致）：
// 0xCA | flags (bit0=IDE, bit1=RTR) | 4 字节大端标识 | DLC (0..8) | data[DLC]（远程帧无数据）。

namespace arp {
namespace proto_debug {
namespace {

typedef FieldWriter W;

const int kCanStart = 0xCA;
const int kCanHeaderSize = 7;
const quint32 kStandardMask = 0x7FFu;
const quint32 kExtendedMask = 0x1FFFFFFFu;

}  // namespace

void parseCanFields(FieldWriter* w) {
    if (!w->need(0, kCanHeaderSize, W::tr("CAN 帧头"))) {
        return;
    }
    const int start = w->byteAt(0);
    if (start != kCanStart) {
        w->fail(0, W::tr("起始字节应为 CAH，收到 %1").arg(W::hexByte(start)));
        return;
    }
    const int flags = w->byteAt(1);
    if ((flags & ~0x03) != 0) {
        w->fail(1, W::tr("标志字节有未定义位：%1").arg(W::hexByte(flags)));
        return;
    }
    const bool extended = (flags & 0x01) != 0;
    const bool remote = (flags & 0x02) != 0;
    const quint32 id = w->u32be(2);
    const int dlc = w->byteAt(6);
    const QString idHex =
        QStringLiteral("0x") + QStringLiteral("%1").arg(id, extended ? 8 : 3, 16, QLatin1Char('0')).toUpper();

    w->add(0, 0, kCanHeaderSize, W::tr("CAN 帧头"),
           W::tr("%1 %2，标识 %3，DLC=%4")
               .arg(extended ? W::tr("扩展帧") : W::tr("标准帧"),
                    remote ? W::tr("远程帧") : W::tr("数据帧"), idHex)
               .arg(dlc));
    w->add(1, 0, 1, W::tr("起始字节"), W::hexByte(start));
    w->add(1, 1, 1, W::tr("标志"),
           W::tr("%1（%2，%3）")
               .arg(W::hexByte(flags), extended ? W::tr("IDE=1 29 位") : W::tr("IDE=0 11 位"),
                    remote ? W::tr("RTR=1 远程帧") : W::tr("RTR=0 数据帧")));
    w->add(1, 2, 4, W::tr("帧标识"), W::tr("%1（%2）").arg(id).arg(idHex));
    w->add(1, 6, 1, W::tr("数据长度 DLC"), W::tr("%1 字节").arg(dlc));

    const quint32 mask = extended ? kExtendedMask : kStandardMask;
    if (id > mask) {
        w->fail(2, W::tr("帧标识 %1 超出 %2 位范围").arg(idHex).arg(extended ? 29 : 11));
        return;
    }
    if (dlc > 8) {
        w->fail(6, W::tr("数据长度 DLC 为 %1，不能超过 8").arg(dlc));
        return;
    }
    if (remote) {
        if (w->size() > kCanHeaderSize) {
            w->fail(kCanHeaderSize, W::tr("远程帧不应带数据，多出 %1 字节").arg(w->size() - kCanHeaderSize));
        }
        return;
    }
    if (!w->need(kCanHeaderSize, dlc, W::tr("CAN 数据"))) {
        return;
    }
    if (dlc > 0) {
        w->add(0, kCanHeaderSize, dlc, W::tr("数据"), W::hexBytes(w->frame().mid(kCanHeaderSize, dlc)));
    }
    if (kCanHeaderSize + dlc < w->size()) {
        w->fail(kCanHeaderSize + dlc,
                W::tr("多出 %1 字节，与 DLC 对不上").arg(w->size() - kCanHeaderSize - dlc));
    }
}

}  // namespace proto_debug
}  // namespace arp
