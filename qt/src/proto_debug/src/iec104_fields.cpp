#include "field_writer.h"

#include <QDate>
#include <QStringList>
#include <QTime>

// IEC 60870-5-104：APCI（启动字符、长度、控制域）、ASDU 头（类型标识、可变结构限定词、传送原因、
// 源发地址、公共地址）和各信息体（信息体地址、值、品质、时标）。信息元素的格式按 IEC 60870-5-101
// 第 7.2.6 节。

namespace arp {
namespace proto_debug {
namespace {

typedef FieldWriter W;

// 信息元素。
enum Part {
    kSiq,   // 带品质描述词的单点信息
    kDiq,   // 带品质描述词的双点信息
    kVti,   // 带瞬变状态指示的值
    kQds,   // 品质描述词
    kBsi,   // 二进制状态信息（32 位位串）
    kNva,   // 归一化值
    kSva,   // 标度化值
    kR32,   // 短浮点数
    kBcr,   // 二进制计数器读数
    kCp24,  // CP24Time2a
    kCp56,  // CP56Time2a
    kCp16,  // CP16Time2a（继电保护的动作时间）
    kSep,   // 继电保护设备单个事件
    kSpe,   // 继电保护设备启动事件
    kOci,   // 继电保护设备输出电路信息
    kQdp,   // 继电保护设备事件的品质描述词
    kScd,   // 状态和状态变位检出
    kSco,   // 单命令
    kDco,   // 双命令
    kRco,   // 步调节命令
    kQos,   // 设定命令限定词
    kCoi,   // 初始化原因
    kQoi,   // 召唤限定词
    kQcc,   // 计数量召唤命令限定词
    kFbp,   // 固定测试图像
    kQrp,   // 复位进程命令限定词
    kTsc    // 测试顺序计数器
};

int partSize(Part part) {
    switch (part) {
        case kBsi:
        case kR32:
        case kScd:
            return 4;
        case kBcr:
            return 5;
        case kCp24:
            return 3;
        case kCp56:
            return 7;
        case kNva:
        case kSva:
        case kCp16:
        case kFbp:
        case kTsc:
            return 2;
        default:
            return 1;
    }
}

struct TypeInfo {
    int id;
    const char* mnemonic;
    const char* meaning;
    int partCount;
    Part parts[4];
};

const TypeInfo kTypes[] = {
    {1, "M_SP_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "单点信息"), 1, {kSiq}},
    {2,
     "M_SP_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的单点信息"),
     2,
     {kSiq, kCp24}},
    {3, "M_DP_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "双点信息"), 1, {kDiq}},
    {4,
     "M_DP_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的双点信息"),
     2,
     {kDiq, kCp24}},
    {5,
     "M_ST_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "步位置信息"),
     2,
     {kVti, kQds}},
    {6,
     "M_ST_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的步位置信息"),
     3,
     {kVti, kQds, kCp24}},
    {7,
     "M_BO_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "32 位位串"),
     2,
     {kBsi, kQds}},
    {8,
     "M_BO_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的 32 位位串"),
     3,
     {kBsi, kQds, kCp24}},
    {9,
     "M_ME_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "测量值，归一化值"),
     2,
     {kNva, kQds}},
    {10,
     "M_ME_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的测量值，归一化值"),
     3,
     {kNva, kQds, kCp24}},
    {11,
     "M_ME_NB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "测量值，标度化值"),
     2,
     {kSva, kQds}},
    {12,
     "M_ME_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的测量值，标度化值"),
     3,
     {kSva, kQds, kCp24}},
    {13,
     "M_ME_NC_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "测量值，短浮点数"),
     2,
     {kR32, kQds}},
    {14,
     "M_ME_TC_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的测量值，短浮点数"),
     3,
     {kR32, kQds, kCp24}},
    {15, "M_IT_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "累计量"), 1, {kBcr}},
    {16,
     "M_IT_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的累计量"),
     2,
     {kBcr, kCp24}},
    {17,
     "M_EP_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的继电保护设备事件"),
     3,
     {kSep, kCp16, kCp24}},
    {18,
     "M_EP_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的继电保护设备成组启动事件"),
     4,
     {kSpe, kQdp, kCp16, kCp24}},
    {19,
     "M_EP_TC_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带时标的继电保护设备成组输出电路信息"),
     4,
     {kOci, kQdp, kCp16, kCp24}},
    {20,
     "M_PS_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带变位检出的成组单点信息"),
     2,
     {kScd, kQds}},
    {21,
     "M_ME_ND_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "测量值，不带品质描述词的归一化值"),
     1,
     {kNva}},
    {30,
     "M_SP_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的单点信息"),
     2,
     {kSiq, kCp56}},
    {31,
     "M_DP_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的双点信息"),
     2,
     {kDiq, kCp56}},
    {32,
     "M_ST_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的步位置信息"),
     3,
     {kVti, kQds, kCp56}},
    {33,
     "M_BO_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的 32 位位串"),
     3,
     {kBsi, kQds, kCp56}},
    {34,
     "M_ME_TD_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的测量值，归一化值"),
     3,
     {kNva, kQds, kCp56}},
    {35,
     "M_ME_TE_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的测量值，标度化值"),
     3,
     {kSva, kQds, kCp56}},
    {36,
     "M_ME_TF_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的测量值，短浮点数"),
     3,
     {kR32, kQds, kCp56}},
    {37,
     "M_IT_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的累计量"),
     2,
     {kBcr, kCp56}},
    {38,
     "M_EP_TD_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的继电保护设备事件"),
     3,
     {kSep, kCp16, kCp56}},
    {39,
     "M_EP_TE_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields",
                       "带 CP56Time2a 时标的继电保护设备成组启动事件"),
     4,
     {kSpe, kQdp, kCp16, kCp56}},
    {40,
     "M_EP_TF_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields",
                       "带 CP56Time2a 时标的继电保护设备成组输出电路信息"),
     4,
     {kOci, kQdp, kCp16, kCp56}},
    {45, "C_SC_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "单命令"), 1, {kSco}},
    {46, "C_DC_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "双命令"), 1, {kDco}},
    {47, "C_RC_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "步调节命令"), 1, {kRco}},
    {48,
     "C_SE_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "设定值命令，归一化值"),
     2,
     {kNva, kQos}},
    {49,
     "C_SE_NB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "设定值命令，标度化值"),
     2,
     {kSva, kQos}},
    {50,
     "C_SE_NC_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "设定值命令，短浮点数"),
     2,
     {kR32, kQos}},
    {51,
     "C_BO_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "32 位位串命令"),
     1,
     {kBsi}},
    {58,
     "C_SC_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的单命令"),
     2,
     {kSco, kCp56}},
    {59,
     "C_DC_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的双命令"),
     2,
     {kDco, kCp56}},
    {60,
     "C_RC_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的步调节命令"),
     2,
     {kRco, kCp56}},
    {61,
     "C_SE_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的设定值命令，归一化值"),
     3,
     {kNva, kQos, kCp56}},
    {62,
     "C_SE_TB_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的设定值命令，标度化值"),
     3,
     {kSva, kQos, kCp56}},
    {63,
     "C_SE_TC_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的设定值命令，短浮点数"),
     3,
     {kR32, kQos, kCp56}},
    {64,
     "C_BO_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的 32 位位串命令"),
     2,
     {kBsi, kCp56}},
    {70, "M_EI_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "初始化结束"), 1, {kCoi}},
    {100, "C_IC_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "总召唤命令"), 1, {kQoi}},
    {101,
     "C_CI_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "计数量召唤命令"),
     1,
     {kQcc}},
    {102, "C_RD_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "读命令"), 0, {kSiq}},
    {103,
     "C_CS_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "时钟同步命令"),
     1,
     {kCp56}},
    {104, "C_TS_NA_1", QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "测试命令"), 1, {kFbp}},
    {105,
     "C_RP_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "复位进程命令"),
     1,
     {kQrp}},
    {106,
     "C_CD_NA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "延时获得命令"),
     1,
     {kCp16}},
    {107,
     "C_TS_TA_1",
     QT_TRANSLATE_NOOP("arp::proto_debug::FrameFields", "带 CP56Time2a 时标的测试命令"),
     2,
     {kTsc, kCp56}},
};

const TypeInfo* typeOf(int id) {
    for (const TypeInfo& type : kTypes) {
        if (type.id == id) {
            return &type;
        }
    }
    return nullptr;
}

QString causeText(int cause) {
    switch (cause) {
        case 1:
            return W::tr("周期、循环");
        case 2:
            return W::tr("背景扫描");
        case 3:
            return W::tr("突发");
        case 4:
            return W::tr("初始化");
        case 5:
            return W::tr("请求或被请求");
        case 6:
            return W::tr("激活");
        case 7:
            return W::tr("激活确认");
        case 8:
            return W::tr("停止激活");
        case 9:
            return W::tr("停止激活确认");
        case 10:
            return W::tr("激活终止");
        case 11:
            return W::tr("远方命令引起的返送信息");
        case 12:
            return W::tr("当地命令引起的返送信息");
        case 13:
            return W::tr("文件传输");
        case 20:
            return W::tr("响应站召唤");
        case 37:
            return W::tr("响应计数量站召唤");
        case 44:
            return W::tr("未知的类型标识");
        case 45:
            return W::tr("未知的传送原因");
        case 46:
            return W::tr("未知的公共地址");
        case 47:
            return W::tr("未知的信息体地址");
        default:
            break;
    }
    if (cause >= 21 && cause <= 36) {
        return W::tr("响应第 %1 组召唤").arg(cause - 20);
    }
    if (cause >= 38 && cause <= 41) {
        return W::tr("响应第 %1 组计数量召唤").arg(cause - 37);
    }
    return W::tr("未定义");
}

// 品质描述词各位：OV 溢出（只有 QDS 有）、EI、BL 被闭锁、SB 被取代、NT 非当前值、IV 无效。
QString qualityText(int value, bool overflowBit, bool eiBit) {
    QStringList flags;
    if (overflowBit && (value & 0x01) != 0) {
        flags << W::tr("OV 溢出");
    }
    if (eiBit && (value & 0x08) != 0) {
        flags << W::tr("EI 动作时间无效");
    }
    if ((value & 0x10) != 0) {
        flags << W::tr("BL 被闭锁");
    }
    if ((value & 0x20) != 0) {
        flags << W::tr("SB 被取代");
    }
    if ((value & 0x40) != 0) {
        flags << W::tr("NT 非当前值");
    }
    if ((value & 0x80) != 0) {
        flags << W::tr("IV 无效");
    }
    const QString text = flags.isEmpty() ? W::tr("正常") : flags.join(W::tr("、"));
    return W::tr("%1（%2）").arg(text, W::hexByte(value));
}

QString uFunctionText(int control) {
    switch (control) {
        case 0x07:
            return W::tr("STARTDT 生效");
        case 0x0B:
            return W::tr("STARTDT 确认");
        case 0x13:
            return W::tr("STOPDT 生效");
        case 0x23:
            return W::tr("STOPDT 确认");
        case 0x43:
            return W::tr("TESTFR 生效");
        case 0x83:
            return W::tr("TESTFR 确认");
        default:
            return W::tr("不认识的功能 %1").arg(W::hexByte(control));
    }
}

QString cp56Text(const W& w, int at) {
    const int ms = w.u16le(at);
    const int minute = w.byteAt(at + 2) & 0x3F;
    const int hour = w.byteAt(at + 3) & 0x1F;
    const int day = w.byteAt(at + 4) & 0x1F;
    const int month = w.byteAt(at + 5) & 0x0F;
    const int year = 2000 + (w.byteAt(at + 6) & 0x7F);
    QString text = QStringLiteral("%1-%2-%3 %4:%5:%6.%7")
                       .arg(year)
                       .arg(month, 2, 10, QLatin1Char('0'))
                       .arg(day, 2, 10, QLatin1Char('0'))
                       .arg(hour, 2, 10, QLatin1Char('0'))
                       .arg(minute, 2, 10, QLatin1Char('0'))
                       .arg(ms / 1000, 2, 10, QLatin1Char('0'))
                       .arg(ms % 1000, 3, 10, QLatin1Char('0'));
    if ((w.byteAt(at + 2) & 0x80) != 0) {
        text += W::tr("，IV 时标无效");
    }
    if ((w.byteAt(at + 3) & 0x80) != 0) {
        text += W::tr("，SU 夏令时");
    }
    if (!QDate(year, month, day).isValid() || !QTime(hour, minute, ms / 1000).isValid()) {
        text += W::tr("，日期或时间越界");
    }
    return text;
}

QString selectText(int value) { return (value & 0x80) != 0 ? W::tr("选择") : W::tr("执行"); }

// 一个信息元素记成一项或两项（值和品质同在一个字节时各记一项）。
void writePart(W* w, int level, int at, Part part) {
    const int v = w->byteAt(at);
    switch (part) {
        case kSiq:
            w->add(level, at, 1, W::tr("单点值 SPI"),
                   (v & 0x01) != 0 ? W::tr("1 合") : W::tr("0 分"));
            w->add(level, at, 1, W::tr("品质"), qualityText(v, false, false));
            return;
        case kDiq: {
            const int dpi = v & 0x03;
            const QString state = dpi == 1   ? W::tr("1 分")
                                  : dpi == 2 ? W::tr("2 合")
                                             : W::tr("%1 不确定或中间状态").arg(dpi);
            w->add(level, at, 1, W::tr("双点值 DPI"), state);
            w->add(level, at, 1, W::tr("品质"), qualityText(v, false, false));
            return;
        }
        case kVti: {
            const int value = (v & 0x40) != 0 ? (v & 0x7F) - 128 : (v & 0x7F);
            QString text = QString::number(value);
            if ((v & 0x80) != 0) {
                text += W::tr("，设备在瞬变状态");
            }
            w->add(level, at, 1, W::tr("步位置 VTI"), text);
            return;
        }
        case kQds:
            w->add(level, at, 1, W::tr("品质 QDS"), qualityText(v, true, false));
            return;
        case kBsi:
            w->add(level, at, 4, W::tr("位串 BSI"),
                   QStringLiteral("%1H").arg(w->u32le(at), 8, 16, QLatin1Char('0')).toUpper());
            return;
        case kNva: {
            const int raw = w->s16le(at);
            w->add(level, at, 2, W::tr("归一化值 NVA"),
                   W::tr("%1（码值 %2）").arg(raw / 32768.0, 0, 'g', 6).arg(raw));
            return;
        }
        case kSva:
            w->add(level, at, 2, W::tr("标度化值 SVA"), QString::number(w->s16le(at)));
            return;
        case kR32:
            w->add(level, at, 4, W::tr("短浮点数"), QString::number(w->f32le(at), 'g', 7));
            return;
        case kBcr: {
            w->add(level, at, 4, W::tr("计数值"), QString::number(w->s32le(at)));
            const int seq = w->byteAt(at + 4);
            QString text = W::tr("顺序号 %1").arg(seq & 0x1F);
            if ((seq & 0x20) != 0) {
                text += W::tr("，CY 溢出");
            }
            if ((seq & 0x40) != 0) {
                text += W::tr("，CA 被调整");
            }
            if ((seq & 0x80) != 0) {
                text += W::tr("，IV 无效");
            }
            w->add(level, at + 4, 1, W::tr("顺序号与品质"), text);
            return;
        }
        case kCp24: {
            const int ms = w->u16le(at);
            QString text = W::tr("%1 分 %2.%3 秒")
                               .arg(w->byteAt(at + 2) & 0x3F)
                               .arg(ms / 1000)
                               .arg(ms % 1000, 3, 10, QLatin1Char('0'));
            if ((w->byteAt(at + 2) & 0x80) != 0) {
                text += W::tr("，IV 时标无效");
            }
            w->add(level, at, 3, W::tr("时标 CP24Time2a"), text);
            return;
        }
        case kCp56:
            w->add(level, at, 7, W::tr("时标 CP56Time2a"), cp56Text(*w, at));
            return;
        case kCp16:
            w->add(level, at, 2, W::tr("动作时间 CP16Time2a"), W::tr("%1 毫秒").arg(w->u16le(at)));
            return;
        case kSep: {
            const int es = v & 0x03;
            const QString state = es == 1   ? W::tr("1 开")
                                  : es == 2 ? W::tr("2 合")
                                            : W::tr("%1 不确定").arg(es);
            w->add(level, at, 1, W::tr("事件状态 ES"), state);
            w->add(level, at, 1, W::tr("品质"), qualityText(v, false, true));
            return;
        }
        case kSpe: {
            QStringList flags;
            if ((v & 0x01) != 0) {
                flags << W::tr("GS 总启动");
            }
            if ((v & 0x02) != 0) {
                flags << W::tr("SL1 A 相");
            }
            if ((v & 0x04) != 0) {
                flags << W::tr("SL2 B 相");
            }
            if ((v & 0x08) != 0) {
                flags << W::tr("SL3 C 相");
            }
            if ((v & 0x10) != 0) {
                flags << W::tr("SIE 接地电流");
            }
            if ((v & 0x20) != 0) {
                flags << W::tr("SRD 反向");
            }
            w->add(level, at, 1, W::tr("启动事件 SPE"),
                   W::tr("%1（%2）")
                       .arg(flags.isEmpty() ? W::tr("无") : flags.join(W::tr("、")))
                       .arg(W::hexByte(v)));
            return;
        }
        case kOci: {
            QStringList flags;
            if ((v & 0x01) != 0) {
                flags << W::tr("GC 总命令");
            }
            if ((v & 0x02) != 0) {
                flags << W::tr("CL1 A 相");
            }
            if ((v & 0x04) != 0) {
                flags << W::tr("CL2 B 相");
            }
            if ((v & 0x08) != 0) {
                flags << W::tr("CL3 C 相");
            }
            w->add(level, at, 1, W::tr("输出电路信息 OCI"),
                   W::tr("%1（%2）")
                       .arg(flags.isEmpty() ? W::tr("无") : flags.join(W::tr("、")))
                       .arg(W::hexByte(v)));
            return;
        }
        case kQdp:
            w->add(level, at, 1, W::tr("品质 QDP"), qualityText(v, false, true));
            return;
        case kScd:
            w->add(level, at, 4, W::tr("状态与变位检出 SCD"),
                   W::tr("状态 %1，变位 %2")
                       .arg(W::hexWord(w->u16le(at)))
                       .arg(W::hexWord(w->u16le(at + 2))));
            return;
        case kSco:
            w->add(level, at, 1, W::tr("单命令 SCO"),
                   W::tr("%1，%2，QU=%3")
                       .arg((v & 0x01) != 0 ? W::tr("合") : W::tr("分"))
                       .arg(selectText(v))
                       .arg((v >> 2) & 0x1F));
            return;
        case kDco: {
            const int dcs = v & 0x03;
            const QString state = dcs == 1   ? W::tr("分")
                                  : dcs == 2 ? W::tr("合")
                                             : W::tr("%1 不允许").arg(dcs);
            w->add(level, at, 1, W::tr("双命令 DCO"),
                   W::tr("%1，%2，QU=%3").arg(state).arg(selectText(v)).arg((v >> 2) & 0x1F));
            return;
        }
        case kRco: {
            const int rcs = v & 0x03;
            const QString state = rcs == 1   ? W::tr("降一步")
                                  : rcs == 2 ? W::tr("升一步")
                                             : W::tr("%1 不允许").arg(rcs);
            w->add(level, at, 1, W::tr("步调节命令 RCO"),
                   W::tr("%1，%2，QU=%3").arg(state).arg(selectText(v)).arg((v >> 2) & 0x1F));
            return;
        }
        case kQos:
            w->add(level, at, 1, W::tr("设定命令限定词 QOS"),
                   W::tr("QL=%1，%2").arg(v & 0x7F).arg(selectText(v)));
            return;
        case kCoi: {
            const int cause = v & 0x7F;
            QString text = cause == 0   ? W::tr("0 当地电源合上")
                           : cause == 1 ? W::tr("1 当地手动复位")
                           : cause == 2 ? W::tr("2 远方复位")
                                        : QString::number(cause);
            if ((v & 0x80) != 0) {
                text += W::tr("，改变当地参数后的初始化");
            }
            w->add(level, at, 1, W::tr("初始化原因 COI"), text);
            return;
        }
        case kQoi: {
            const QString text = v == 20 ? W::tr("20 站召唤")
                                 : (v >= 21 && v <= 36)
                                     ? W::tr("%1 第 %2 组召唤").arg(v).arg(v - 20)
                                     : W::tr("%1 未定义").arg(v);
            w->add(level, at, 1, W::tr("召唤限定词 QOI"), text);
            return;
        }
        case kQcc: {
            const int rqt = v & 0x3F;
            const int frz = (v >> 6) & 0x03;
            const QString request = rqt == 5 ? W::tr("总请求计数量")
                                    : (rqt >= 1 && rqt <= 4) ? W::tr("请求第 %1 组计数量").arg(rqt)
                                                             : W::tr("请求 %1").arg(rqt);
            const QString freeze = frz == 0   ? W::tr("读")
                                   : frz == 1 ? W::tr("冻结不带复位")
                                   : frz == 2 ? W::tr("冻结带复位")
                                              : W::tr("复位");
            w->add(level, at, 1, W::tr("计数量召唤限定词 QCC"),
                   W::tr("%1，%2").arg(request, freeze));
            return;
        }
        case kFbp:
            w->add(level, at, 2, W::tr("固定测试图像 FBP"), W::hexWord(w->u16le(at)));
            return;
        case kQrp: {
            const QString text = v == 1   ? W::tr("1 进程总复位")
                                 : v == 2 ? W::tr("2 复位事件缓冲区")
                                          : W::tr("%1 未定义").arg(v);
            w->add(level, at, 1, W::tr("复位进程限定词 QRP"), text);
            return;
        }
        case kTsc:
            w->add(level, at, 2, W::tr("测试顺序计数器 TSC"), QString::number(w->u16le(at)));
            return;
    }
}

void parseAsdu(W* w) {
    if (!w->need(6, 6, W::tr("ASDU 头"))) {
        return;
    }
    const int typeId = w->byteAt(6);
    const TypeInfo* type = typeOf(typeId);
    const QString typeText = type == nullptr
                                 ? W::tr("%1 不认识").arg(typeId)
                                 : W::tr("%1 %2（%3）")
                                       .arg(typeId)
                                       .arg(QLatin1String(type->mnemonic), W::tr(type->meaning));
    w->add(0, 6, w->size() - 6, W::tr("ASDU"),
           type == nullptr ? typeText : QLatin1String(type->mnemonic));
    w->add(1, 6, 1, W::tr("类型标识"), typeText);
    const int vsq = w->byteAt(7);
    const bool sequence = (vsq & 0x80) != 0;
    const int count = vsq & 0x7F;
    w->add(1, 7, 1, W::tr("可变结构限定词"),
           W::tr("SQ=%1（%2），信息体 %3 个")
               .arg(sequence ? 1 : 0)
               .arg(sequence ? W::tr("地址连续，只带首个地址") : W::tr("每个信息体带地址"))
               .arg(count));
    const int cot = w->byteAt(8);
    QString cotText = W::tr("%1 %2").arg(cot & 0x3F).arg(causeText(cot & 0x3F));
    if ((cot & 0x40) != 0) {
        cotText += W::tr("，P/N=1 否定确认");
    }
    if ((cot & 0x80) != 0) {
        cotText += W::tr("，T=1 试验");
    }
    w->add(1, 8, 1, W::tr("传送原因"), cotText);
    w->add(1, 9, 1, W::tr("源发地址"), QString::number(w->byteAt(9)));
    w->add(1, 10, 2, W::tr("公共地址"), QString::number(w->u16le(10)));
    if (type == nullptr) {
        w->fail(6, W::tr("不认识的类型标识 %1，信息体不再细分").arg(typeId));
        return;
    }
    if (count == 0) {
        w->fail(7, W::tr("信息体个数为 0"));
        return;
    }
    int elementSize = 0;
    for (int p = 0; p < type->partCount; ++p) {
        elementSize += partSize(type->parts[p]);
    }
    int pos = 12;
    int firstAddress = 0;
    for (int i = 0; i < count; ++i) {
        const bool withAddress = !sequence || i == 0;
        const int length = (withAddress ? 3 : 0) + elementSize;
        if (!w->need(pos, length, W::tr("第 %1 个信息体").arg(i + 1))) {
            return;
        }
        const int address =
            withAddress ? (w->u16le(pos) | (w->byteAt(pos + 2) << 16)) : firstAddress + i;
        if (i == 0) {
            firstAddress = address;
        }
        w->add(1, pos, length, W::tr("信息体 %1").arg(i + 1), W::tr("地址 %1").arg(address));
        if (withAddress) {
            w->add(2, pos, 3, W::tr("信息体地址"), QString::number(address));
            pos += 3;
        }
        for (int p = 0; p < type->partCount; ++p) {
            writePart(w, 2, pos, type->parts[p]);
            pos += partSize(type->parts[p]);
        }
    }
    if (pos < w->size()) {
        w->fail(pos, W::tr("多出 %1 字节，与信息体个数对不上").arg(w->size() - pos));
    }
}

}  // namespace

void parseIec104Fields(FieldWriter* w) {
    if (!w->need(0, 2, W::tr("APCI"))) {
        return;
    }
    if (w->byteAt(0) != 0x68) {
        w->fail(0, W::tr("启动字符应为 68H，收到 %1").arg(W::hexByte(w->byteAt(0))));
        return;
    }
    const int length = w->byteAt(1);
    if (w->size() < 6) {
        // 2..5 字节截断帧尚不足 6 字节 APCI，严禁预读缺失的控制域字节并误标为「I 格式」。
        w->add(0, 0, w->size(), W::tr("APCI"), W::tr("截断的 APCI（仅 %1 字节）").arg(w->size()));
        w->add(1, 0, 1, W::tr("启动字符"), W::hexByte(0x68));
        w->add(1, 1, 1, W::tr("APDU 长度"), W::tr("%1 字节").arg(length));
        if (length < 4) {
            w->fail(1, W::tr("APDU 长度 %1 小于最小控制域 4 字节").arg(length));
        } else if (2 + length != w->size()) {
            w->fail(1, W::tr("APDU 长度 %1 与实际的 %2 字节对不上").arg(length).arg(w->size() - 2));
        } else {
            w->need(2, 4, W::tr("控制域"));
        }
        return;
    }
    const int control = w->byteAt(2);
    QString kind;
    if ((control & 0x01) == 0) {
        kind = W::tr("I 格式 N(S)=%1 N(R)=%2").arg(w->u16le(2) >> 1).arg(w->u16le(4) >> 1);
    } else if ((control & 0x03) == 0x01) {
        kind = W::tr("S 格式 N(R)=%1").arg(w->u16le(4) >> 1);
    } else {
        kind = W::tr("U 格式 %1").arg(uFunctionText(control));
    }
    w->add(0, 0, qMin(6, w->size()), W::tr("APCI"), kind);
    w->add(1, 0, 1, W::tr("启动字符"), W::hexByte(0x68));
    w->add(1, 1, 1, W::tr("APDU 长度"), W::tr("%1 字节").arg(length));
    if (length < 4) {
        w->fail(1, W::tr("APDU 长度 %1 小于最小控制域 4 字节").arg(length));
        return;
    }
    if (2 + length != w->size()) {
        w->fail(1, W::tr("APDU 长度 %1 与实际的 %2 字节对不上").arg(length).arg(w->size() - 2));
        return;
    }
    if (!w->need(2, 4, W::tr("控制域"))) {
        return;
    }
    if ((control & 0x01) == 0) {
        w->add(1, 2, 4, W::tr("控制域"), W::tr("I 格式（信息传输）"));
        w->add(2, 2, 2, W::tr("发送序号 N(S)"), QString::number(w->u16le(2) >> 1));
        w->add(2, 4, 2, W::tr("接收序号 N(R)"), QString::number(w->u16le(4) >> 1));
        parseAsdu(w);
        return;
    }
    if ((control & 0x03) == 0x01) {
        w->add(1, 2, 4, W::tr("控制域"), W::tr("S 格式（编号的监视功能）"));
        w->add(2, 4, 2, W::tr("接收序号 N(R)"), QString::number(w->u16le(4) >> 1));
    } else {
        w->add(1, 2, 4, W::tr("控制域"), W::tr("U 格式（不编号的控制功能）"));
        w->add(2, 2, 1, W::tr("功能"), uFunctionText(control));
    }
    if (w->size() != 6) {
        w->fail(6, W::tr("S 格式、U 格式的帧不应带 ASDU"));
    }
}

}  // namespace proto_debug
}  // namespace arp
