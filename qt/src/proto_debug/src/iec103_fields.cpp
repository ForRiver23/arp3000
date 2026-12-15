#include "field_writer.h"

// IEC 60870-5-103（FT1.2 帧）：单字符 E5，定长帧 10 C A CS 16，变长帧 68 L L 68 C A ASDU CS 16。
// ASDU 头（类型标识、可变结构限定词、传送原因、公共地址、功能类型、信息序号）和常用类型的信息元素
// （双点信息、四字节时标、被测值、标识、时间同步、扫描序号、一般命令）。通用分类数据不细分，
// 按原文给出。

namespace arp {
namespace proto_debug {
namespace {

typedef FieldWriter W;

QString functionText(bool primary, int fc) {
    if (primary) {
        switch (fc) {
            case 0:
                return W::tr("%1 复位通信单元").arg(fc);
            case 3:
                return W::tr("%1 传送数据").arg(fc);
            case 4:
                return W::tr("%1 传送数据，不要求回答").arg(fc);
            case 7:
                return W::tr("%1 复位帧计数位").arg(fc);
            case 9:
                return W::tr("%1 召唤链路状态").arg(fc);
            case 10:
                return W::tr("%1 召唤一级用户数据").arg(fc);
            case 11:
                return W::tr("%1 召唤二级用户数据").arg(fc);
            default:
                return W::tr("%1 未定义").arg(fc);
        }
    }
    switch (fc) {
        case 0:
            return W::tr("%1 确认").arg(fc);
        case 1:
            return W::tr("%1 链路忙，未收到报文").arg(fc);
        case 8:
            return W::tr("%1 以数据响应请求").arg(fc);
        case 9:
            return W::tr("%1 无所召唤的数据").arg(fc);
        case 11:
            return W::tr("%1 以链路状态或访问请求回答").arg(fc);
        default:
            return W::tr("%1 未定义").arg(fc);
    }
}

QString typeText(int type) {
    switch (type) {
        case 1:
            return W::tr("1 带时标的报文");
        case 2:
            return W::tr("2 具有相对时间的带时标的报文");
        case 3:
            return W::tr("3 被测值 I");
        case 4:
            return W::tr("4 具有相对时间的带时标的被测值");
        case 5:
            return W::tr("5 标识");
        case 6:
            return W::tr("6 时间同步");
        case 7:
            return W::tr("7 总查询启动");
        case 8:
            return W::tr("8 总查询终止");
        case 9:
            return W::tr("9 被测值 II");
        case 10:
            return W::tr("10 通用分类数据");
        case 11:
            return W::tr("11 通用分类标识");
        case 20:
            return W::tr("20 一般命令");
        case 21:
            return W::tr("21 通用分类命令");
        case 23:
            return W::tr("23 被记录的扰动表");
        default:
            return W::tr("%1 未细分的类型").arg(type);
    }
}

QString causeText(int cause) {
    switch (cause) {
        case 1:
            return W::tr("1 自发");
        case 2:
            return W::tr("2 循环");
        case 3:
            return W::tr("3 复位帧计数位");
        case 4:
            return W::tr("4 复位通信单元");
        case 5:
            return W::tr("5 启动或重新启动");
        case 6:
            return W::tr("6 电源合上");
        case 7:
            return W::tr("7 测试模式");
        case 8:
            return W::tr("8 时间同步");
        case 9:
            return W::tr("9 总查询");
        case 10:
            return W::tr("10 总查询终止");
        case 11:
            return W::tr("11 当地操作");
        case 12:
            return W::tr("12 远方操作");
        case 20:
            return W::tr("20 命令的肯定认可");
        case 21:
            return W::tr("21 命令的否定认可");
        case 31:
            return W::tr("31 扰动数据的传送");
        case 40:
            return W::tr("40 通用分类写命令的肯定认可");
        case 41:
            return W::tr("41 通用分类写命令的否定认可");
        case 42:
            return W::tr("42 通用分类读命令的有效数据响应");
        case 43:
            return W::tr("43 通用分类读命令的无效数据响应");
        case 44:
            return W::tr("44 通用分类写确认");
        default:
            return W::tr("%1 未定义").arg(cause);
    }
}

QString dpiText(int dpi) {
    switch (dpi & 0x03) {
        case 1:
            return W::tr("1 分");
        case 2:
            return W::tr("2 合");
        default:
            return W::tr("%1 不确定").arg(dpi & 0x03);
    }
}

void writeCp32(W* w, int level, int at) {
    const int ms = w->u16le(at);
    QString text = QStringLiteral("%1:%2:%3.%4")
                       .arg(w->byteAt(at + 3) & 0x1F, 2, 10, QLatin1Char('0'))
                       .arg(w->byteAt(at + 2) & 0x3F, 2, 10, QLatin1Char('0'))
                       .arg(ms / 1000, 2, 10, QLatin1Char('0'))
                       .arg(ms % 1000, 3, 10, QLatin1Char('0'));
    if ((w->byteAt(at + 2) & 0x80) != 0) {
        text += W::tr("，IV 时标无效");
    }
    if ((w->byteAt(at + 3) & 0x80) != 0) {
        text += W::tr("，SU 夏令时");
    }
    w->add(level, at, 4, W::tr("四字节时标"), text);
}

void writeMeasurand(W* w, int level, int at, int index) {
    const int word = w->u16le(at);
    // 按无符号右移再对 13 位补码做符号扩展，避免有符号右移的实现定义行为。
    int value = (word >> 3) & 0x1FFF;
    if ((value & 0x1000) != 0) {
        value -= 0x2000;
    }
    QString text = W::tr("码值 %1").arg(value);
    if ((word & 0x01) != 0) {
        text += W::tr("，OV 溢出");
    }
    if ((word & 0x02) != 0) {
        text += W::tr("，ER 无效");
    }
    w->add(level, at, 2, W::tr("被测值 %1").arg(index), text);
}

// 信息元素：按类型标识。不细分的类型把剩下的字节作一项。
void parseElements(W* w, int type, int count, int at, int end) {
    switch (type) {
        case 1:
        case 2: {
            const int length = type == 1 ? 6 : 10;
            if (!w->needIn(at, length, end, W::tr("信息元素"))) {
                return;
            }
            w->add(1, at, 1, W::tr("双点信息 DPI"), dpiText(w->byteAt(at)));
            int pos = at + 1;
            if (type == 2) {
                w->add(1, pos, 2, W::tr("相对时间 RET"), W::tr("%1 毫秒").arg(w->u16le(pos)));
                w->add(1, pos + 2, 2, W::tr("故障序号 FAN"), QString::number(w->u16le(pos + 2)));
                pos += 4;
            }
            writeCp32(w, 1, pos);
            w->add(1, pos + 4, 1, W::tr("附加信息 SIN"), QString::number(w->byteAt(pos + 4)));
            at += length;
            break;
        }
        case 3:
        case 9: {
            const int available = qMax(0, end - at) / 2;
            const int required = (type == 3 && count <= 1) ? 1 : qMax(1, count);
            if (!w->needIn(at, required * 2, end, W::tr("被测值"))) {
                return;
            }
            const int n = (type == 3 && count <= 1) ? available : (count > 0 ? count : available);
            for (int i = 0; i < n; ++i) {
                writeMeasurand(w, 1, at, i + 1);
                at += 2;
            }
            break;
        }
        case 4:
            if (!w->needIn(at, 12, end, W::tr("信息元素"))) {
                return;
            }
            w->add(1, at, 4, W::tr("短路位置 SCL"), QString::number(w->f32le(at), 'g', 7));
            w->add(1, at + 4, 2, W::tr("相对时间 RET"), W::tr("%1 毫秒").arg(w->u16le(at + 4)));
            w->add(1, at + 6, 2, W::tr("故障序号 FAN"), QString::number(w->u16le(at + 6)));
            writeCp32(w, 1, at + 8);
            at += 12;
            break;
        case 5:
            if (!w->needIn(at, 13, end, W::tr("标识"))) {
                return;
            }
            w->add(1, at, 1, W::tr("兼容级别 COL"), QString::number(w->byteAt(at)));
            w->add(1, at + 1, 8, W::tr("制造厂"),
                   QString::fromLatin1(w->frame().mid(at + 1, 8)).trimmed());
            w->add(1, at + 9, 4, W::tr("软件标识"), W::hexBytes(w->frame().mid(at + 9, 4)));
            at += 13;
            break;
        case 6: {
            if (!w->needIn(at, 7, end, W::tr("七字节时标"))) {
                return;
            }
            const int ms = w->u16le(at);
            w->add(1, at, 7, W::tr("七字节时标"),
                   QStringLiteral("%1-%2-%3 %4:%5:%6.%7")
                       .arg(2000 + (w->byteAt(at + 6) & 0x7F))
                       .arg(w->byteAt(at + 5) & 0x0F, 2, 10, QLatin1Char('0'))
                       .arg(w->byteAt(at + 4) & 0x1F, 2, 10, QLatin1Char('0'))
                       .arg(w->byteAt(at + 3) & 0x1F, 2, 10, QLatin1Char('0'))
                       .arg(w->byteAt(at + 2) & 0x3F, 2, 10, QLatin1Char('0'))
                       .arg(ms / 1000, 2, 10, QLatin1Char('0'))
                       .arg(ms % 1000, 3, 10, QLatin1Char('0')));
            at += 7;
            break;
        }
        case 7:
        case 8:
            if (!w->needIn(at, 1, end, W::tr("扫描序号"))) {
                return;
            }
            w->add(1, at, 1, W::tr("扫描序号 SCN"), QString::number(w->byteAt(at)));
            at += 1;
            break;
        case 20:
            if (!w->needIn(at, 2, end, W::tr("一般命令"))) {
                return;
            }
            w->add(1, at, 1, W::tr("双命令 DCO"), dpiText(w->byteAt(at)));
            w->add(1, at + 1, 1, W::tr("返回信息标识符 RII"), QString::number(w->byteAt(at + 1)));
            at += 2;
            break;
        default:
            if (at < end) {
                w->add(1, at, end - at, W::tr("信息元素（不细分）"),
                       W::hexBytes(w->frame().mid(at, end - at)));
            }
            at = end;
            break;
    }
    if (at < end) {
        w->fail(at, W::tr("多出 %1 字节，与类型标识对不上").arg(end - at));
    }
}

void parseAsdu(W* w, int at, int end) {
    if (!w->needIn(at, 6, end, W::tr("ASDU 头"))) {
        return;
    }
    const int type = w->byteAt(at);
    w->add(0, at, end - at, W::tr("ASDU"), typeText(type));
    w->add(1, at, 1, W::tr("类型标识"), typeText(type));
    const int vsq = w->byteAt(at + 1);
    w->add(1, at + 1, 1, W::tr("可变结构限定词"),
           W::tr("SQ=%1，信息元素 %2 个").arg((vsq & 0x80) != 0 ? 1 : 0).arg(vsq & 0x7F));
    w->add(1, at + 2, 1, W::tr("传送原因"), causeText(w->byteAt(at + 2)));
    w->add(1, at + 3, 1, W::tr("公共地址"), QString::number(w->byteAt(at + 3)));
    w->add(1, at + 4, 1, W::tr("功能类型 FUN"), QString::number(w->byteAt(at + 4)));
    w->add(1, at + 5, 1, W::tr("信息序号 INF"), QString::number(w->byteAt(at + 5)));
    parseElements(w, type, vsq & 0x7F, at + 6, end);
}

void writeControl(W* w, int at) {
    const int c = w->byteAt(at);
    const bool primary = (c & 0x40) != 0;
    w->add(0, at, 1, W::tr("控制域"),
           W::tr("%1，%2").arg(primary ? W::tr("启动站") : W::tr("从动站"),
                               functionText(primary, c & 0x0F)));
    w->add(1, at, 1, W::tr("PRM"), primary ? W::tr("1 启动站发出") : W::tr("0 从动站发出"));
    if (primary) {
        w->add(1, at, 1, W::tr("FCB 帧计数位"), QString::number((c >> 5) & 0x01));
        w->add(1, at, 1, W::tr("FCV 帧计数有效位"), QString::number((c >> 4) & 0x01));
    } else {
        w->add(1, at, 1, W::tr("ACD 要求访问位"),
               (c & 0x20) != 0 ? W::tr("1 有一级数据") : W::tr("0 无一级数据"));
        w->add(1, at, 1, W::tr("DFC 数据流控制位"),
               (c & 0x10) != 0 ? W::tr("1 缓冲区已满") : W::tr("0 可以接收"));
    }
    w->add(1, at, 1, W::tr("功能码"), functionText(primary, c & 0x0F));
}

bool checkTail(W* w, int sumFrom, int sumTo) {
    int sum = 0;
    for (int i = sumFrom; i < sumTo; ++i) {
        sum += w->byteAt(i);
    }
    const int cs = w->byteAt(sumTo);
    w->add(0, sumTo, 1, W::tr("校验和"), W::hexByte(cs));
    if ((sum & 0xFF) != cs) {
        w->fail(sumTo,
                W::tr("校验和不对：报文里是 %1，算出 %2").arg(W::hexByte(cs), W::hexByte(sum)));
        return false;
    }
    w->add(0, sumTo + 1, 1, W::tr("结束字符"), W::hexByte(w->byteAt(sumTo + 1)));
    if (w->byteAt(sumTo + 1) != 0x16) {
        w->fail(sumTo + 1,
                W::tr("结束字符应为 16H，收到 %1").arg(W::hexByte(w->byteAt(sumTo + 1))));
        return false;
    }
    return true;
}

}  // namespace

void parseIec103Fields(FieldWriter* w, bool fromMaster) {
    Q_UNUSED(fromMaster);  // 启动站、从动站按控制域的 PRM 位定
    if (!w->need(0, 1, W::tr("帧"))) {
        return;
    }
    const int start = w->byteAt(0);
    if (start == 0xE5) {
        w->add(0, 0, 1, W::tr("单字符"), W::tr("E5H 确认"));
        if (w->size() != 1) {
            w->fail(1, W::tr("单字符之后不应有字节"));
        }
        return;
    }
    if (start == 0x10) {
        if (!w->need(0, 5, W::tr("定长帧"))) {
            return;
        }
        w->add(0, 0, 1, W::tr("启动字符"), W::tr("10H 定长帧"));
        writeControl(w, 1);
        w->add(0, 2, 1, W::tr("链路地址"), QString::number(w->byteAt(2)));
        if (checkTail(w, 1, 3) && w->size() != 5) {
            w->fail(5, W::tr("定长帧之后多出 %1 字节").arg(w->size() - 5));
        }
        return;
    }
    if (start != 0x68) {
        w->fail(0, W::tr("启动字符应为 E5H、10H 或 68H，收到 %1").arg(W::hexByte(start)));
        return;
    }
    if (!w->need(0, 4, W::tr("变长帧帧头"))) {
        return;
    }
    const int length = w->byteAt(1);
    w->add(0, 0, 4, W::tr("帧头"), W::tr("变长帧，长度 %1").arg(length));
    w->add(1, 0, 1, W::tr("启动字符"), W::hexByte(0x68));
    w->add(1, 1, 1, W::tr("长度 L"), QString::number(length));
    w->add(1, 2, 1, W::tr("长度 L（重复）"), QString::number(w->byteAt(2)));
    w->add(1, 3, 1, W::tr("启动字符"), W::hexByte(w->byteAt(3)));
    if (w->byteAt(2) != length) {
        w->fail(2, W::tr("两个长度字节不同：%1 和 %2").arg(length).arg(w->byteAt(2)));
        return;
    }
    if (w->byteAt(3) != 0x68) {
        w->fail(3, W::tr("第二个启动字符应为 68H，收到 %1").arg(W::hexByte(w->byteAt(3))));
        return;
    }
    if (length < 2 || w->size() != length + 6) {
        w->fail(1, W::tr("长度 %1 与实际的 %2 字节对不上").arg(length).arg(w->size()));
        return;
    }
    writeControl(w, 4);
    w->add(0, 5, 1, W::tr("链路地址"), QString::number(w->byteAt(5)));
    const int end = 4 + length;
    if (end > 6) {
        parseAsdu(w, 6, end);
    }
    if (!w->failed()) {
        checkTail(w, 4, end);
    }
}

}  // namespace proto_debug
}  // namespace arp
