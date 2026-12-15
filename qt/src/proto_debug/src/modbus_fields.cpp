#include "field_writer.h"

#include <QStringList>

// Modbus：TCP 的 MBAP 头（事务标识、协议标识、长度、单元标识），RTU 的从站地址和 CRC，
// 两者共用的 PDU（功能码和常用功能码 1、2、3、4、5、6、15、16 的请求与应答，异常应答）。
// 前置是主站：本端发出的是请求，收到的是应答。

namespace arp {
namespace proto_debug {
namespace {

typedef FieldWriter W;

QString functionName(int fc) {
    switch (fc) {
        case 1:
            return W::tr("读线圈");
        case 2:
            return W::tr("读离散输入");
        case 3:
            return W::tr("读保持寄存器");
        case 4:
            return W::tr("读输入寄存器");
        case 5:
            return W::tr("写单个线圈");
        case 6:
            return W::tr("写单个寄存器");
        case 7:
            return W::tr("读异常状态");
        case 8:
            return W::tr("诊断");
        case 15:
            return W::tr("写多个线圈");
        case 16:
            return W::tr("写多个寄存器");
        case 17:
            return W::tr("报告从站标识");
        case 23:
            return W::tr("读写多个寄存器");
        default:
            return W::tr("未细分的功能码");
    }
}

QString exceptionName(int code) {
    switch (code) {
        case 1:
            return W::tr("非法功能");
        case 2:
            return W::tr("非法数据地址");
        case 3:
            return W::tr("非法数据值");
        case 4:
            return W::tr("从站设备故障");
        case 5:
            return W::tr("确认，处理需要较长时间");
        case 6:
            return W::tr("从站设备忙");
        case 8:
            return W::tr("存储奇偶性差错");
        case 10:
            return W::tr("网关路径不可用");
        case 11:
            return W::tr("网关目标设备响应失败");
        default:
            return W::tr("未定义");
    }
}

void addWord(W* w, int level, int at, const QString& name) {
    const int value = w->u16be(at);
    w->add(level, at, 2, name, W::tr("%1（%2）").arg(value).arg(W::hexWord(value)));
}

// 线圈、离散输入的状态字节：每字节 8 个点，低位在前。
void addBits(W* w, int level, int at, int count) {
    for (int i = 0; i < count; ++i) {
        const int value = w->byteAt(at + i);
        QStringList on;
        for (int bit = 0; bit < 8; ++bit) {
            if ((value & (1 << bit)) != 0) {
                on << QString::number(i * 8 + bit);
            }
        }
        w->add(level, at + i, 1, W::tr("状态字节 %1").arg(i + 1),
               W::tr("%1，为 1 的点：%2")
                   .arg(W::hexByte(value))
                   .arg(on.isEmpty() ? W::tr("无") : on.join(QLatin1Char(' '))));
    }
}

// 请求和应答里的数据。返回解析到的末尾位置；字节不够时记失败并返回 -1。
int parseData(W* w, int fc, bool request, int at, int end) {
    const int level = 1;
    if (request) {
        switch (fc) {
            case 1:
            case 2:
            case 3:
            case 4:
                if (!w->needIn(at, 4, end, W::tr("请求"))) {
                    return -1;
                }
                addWord(w, level, at, W::tr("起始地址"));
                addWord(w, level, at + 2, W::tr("数量"));
                return at + 4;
            case 5: {
                if (!w->needIn(at, 4, end, W::tr("请求"))) {
                    return -1;
                }
                addWord(w, level, at, W::tr("输出地址"));
                const int value = w->u16be(at + 2);
                const QString text = value == 0xFF00   ? W::tr("FF00H 合")
                                     : value == 0x0000 ? W::tr("0000H 分")
                                                       : W::tr("%1 非法").arg(W::hexWord(value));
                w->add(level, at + 2, 2, W::tr("输出值"), text);
                return at + 4;
            }
            case 6:
                if (!w->needIn(at, 4, end, W::tr("请求"))) {
                    return -1;
                }
                addWord(w, level, at, W::tr("寄存器地址"));
                addWord(w, level, at + 2, W::tr("寄存器值"));
                return at + 4;
            case 15:
            case 16: {
                if (!w->needIn(at, 5, end, W::tr("请求"))) {
                    return -1;
                }
                addWord(w, level, at, W::tr("起始地址"));
                addWord(w, level, at + 2, W::tr("数量"));
                const int bytes = w->byteAt(at + 4);
                w->add(level, at + 4, 1, W::tr("字节数"), QString::number(bytes));
                if (!w->needIn(at + 5, bytes, end, W::tr("写入的数据"))) {
                    return -1;
                }
                if (fc == 15) {
                    addBits(w, level, at + 5, bytes);
                } else {
                    for (int i = 0; i + 1 < bytes; i += 2) {
                        addWord(w, level, at + 5 + i, W::tr("寄存器值 %1").arg(i / 2 + 1));
                    }
                }
                return at + 5 + bytes;
            }
            default:
                break;
        }
    } else {
        switch (fc) {
            case 1:
            case 2:
            case 3:
            case 4: {
                if (!w->needIn(at, 1, end, W::tr("应答"))) {
                    return -1;
                }
                const int bytes = w->byteAt(at);
                w->add(level, at, 1, W::tr("字节数"), QString::number(bytes));
                if (!w->needIn(at + 1, bytes, end, W::tr("应答的数据"))) {
                    return -1;
                }
                if (fc <= 2) {
                    addBits(w, level, at + 1, bytes);
                } else {
                    if ((bytes % 2) != 0) {
                        w->fail(at + 1 + (bytes - 1), W::tr("寄存器应答字节数 %1 不是偶数").arg(bytes));
                        return -1;
                    }
                    for (int i = 0; i + 1 < bytes; i += 2) {
                        addWord(w, level, at + 1 + i, W::tr("寄存器 %1").arg(i / 2 + 1));
                    }
                }
                return at + 1 + bytes;
            }
            case 5:
            case 6:
            case 15:
            case 16:
                if (!w->needIn(at, 4, end, W::tr("应答"))) {
                    return -1;
                }
                addWord(w, level, at, fc <= 6 ? W::tr("地址") : W::tr("起始地址"));
                addWord(w, level, at + 2,
                        fc == 5   ? W::tr("输出值")
                        : fc == 6 ? W::tr("寄存器值")
                                  : W::tr("数量"));
                return at + 4;
            default:
                break;
        }
    }
    if (at < end) {
        w->add(level, at, end - at, W::tr("数据（不细分）"),
               W::hexBytes(w->frame().mid(at, end - at)));
    }
    return end;
}

void parsePdu(W* w, int at, int end, bool request) {
    if (!w->needIn(at, 1, end, W::tr("功能码"))) {
        return;
    }
    const int fc = w->byteAt(at);
    if ((fc & 0x80) != 0) {
        const int original = fc & 0x7F;
        w->add(0, at, end - at, W::tr("PDU"), W::tr("异常应答"));
        w->add(1, at, 1, W::tr("功能码"),
               W::tr("%1 异常应答（原功能码 %2 %3）")
                   .arg(W::hexByte(fc))
                   .arg(original)
                   .arg(functionName(original)));
        if (!w->needIn(at + 1, 1, end, W::tr("异常码"))) {
            return;
        }
        const int code = w->byteAt(at + 1);
        w->add(1, at + 1, 1, W::tr("异常码"), W::tr("%1 %2").arg(code).arg(exceptionName(code)));
        if (at + 2 < end) {
            w->fail(at + 2, W::tr("多出 %1 字节").arg(end - at - 2));
        }
        return;
    }
    w->add(
        0, at, end - at, W::tr("PDU"),
        W::tr("%1 %2，%3").arg(fc).arg(functionName(fc), request ? W::tr("请求") : W::tr("应答")));
    w->add(1, at, 1, W::tr("功能码"), W::tr("%1 %2").arg(fc).arg(functionName(fc)));
    const int stop = parseData(w, fc, request, at + 1, end);
    if (stop >= 0 && stop < end) {
        w->fail(stop, W::tr("多出 %1 字节，与功能码对不上").arg(end - stop));
    }
}

int crc16(const QByteArray& bytes, int length) {
    int crc = 0xFFFF;
    for (int i = 0; i < length; ++i) {
        crc ^= static_cast<quint8>(bytes.at(i));
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x0001) != 0 ? (crc >> 1) ^ 0xA001 : crc >> 1;
        }
    }
    return crc & 0xFFFF;
}

}  // namespace

void parseModbusTcpFields(FieldWriter* w, bool request) {
    if (!w->need(0, 7, W::tr("MBAP 头"))) {
        return;
    }
    const int length = w->u16be(4);
    w->add(0, 0, 7, W::tr("MBAP 头"), W::tr("事务 %1，单元 %2").arg(w->u16be(0)).arg(w->byteAt(6)));
    w->add(1, 0, 2, W::tr("事务标识"), QString::number(w->u16be(0)));
    w->add(1, 2, 2, W::tr("协议标识"),
           w->u16be(2) == 0 ? W::tr("0 Modbus") : QString::number(w->u16be(2)));
    w->add(1, 4, 2, W::tr("长度"), W::tr("%1 字节").arg(length));
    w->add(1, 6, 1, W::tr("单元标识"), QString::number(w->byteAt(6)));
    if (w->u16be(2) != 0) {
        w->fail(2, W::tr("协议标识应为 0，收到 %1").arg(w->u16be(2)));
        return;
    }
    if (length != w->size() - 6) {
        w->fail(4, W::tr("长度 %1 与实际的 %2 字节对不上").arg(length).arg(w->size() - 6));
        return;
    }
    parsePdu(w, 7, w->size(), request);
}

void parseModbusRtuFields(FieldWriter* w, bool request) {
    if (!w->need(0, 4, W::tr("RTU 帧"))) {
        return;
    }
    const int end = w->size() - 2;
    w->add(0, 0, 1, W::tr("从站地址"), QString::number(w->byteAt(0)));
    const int received = w->byteAt(end) | (w->byteAt(end + 1) << 8);
    const int computed = crc16(w->frame(), end);
    parsePdu(w, 1, end, request);
    if (w->failed()) {
        return;
    }
    w->add(0, end, 2, W::tr("CRC 校验"), W::hexWord(received));
    if (received != computed) {
        w->fail(end, W::tr("CRC 不对：报文里是 %1，算出 %2")
                         .arg(W::hexWord(received), W::hexWord(computed)));
    }
}

}  // namespace proto_debug
}  // namespace arp
