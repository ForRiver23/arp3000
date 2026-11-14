#include "arp/canvas/mock_canvas_data.h"

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/canvas/canvas_i18n.h"
#include "sample_layout.h"

#include <QDateTime>
#include <QHash>

namespace sym = arp::symbols;

namespace arp {
namespace canvas {

namespace {

// 合成样例：测试光伏电站。110 kV 进线经 #1 主变（两卷、有载调压）接 35 kV I 母，母线下方是光伏集电线、
// #1 SVG 和站用变，以及 35 kV 母线 PT。站名、间隔、设备编号、点号都是样例自拟的，合成样例，不对应任何现场站。
//
// 编号体系与 operate/tests/synthetic_fixture.sql 相同：SITEID 为 1；BAYID、EQUIPID 为样例内唯一的整数；
// RTDIGITAL、RTANALOG、RTCONTROL、RTPOWER、ARPSET 各表的信号号从 1 连续编号，POINTID 与信号号同值。
// 一个间隔配一台测控装置，UNITID 与 BAYID 同号。设备编号（如 8442）只在下面的设备表里出现一次。
//
// 坐标：按项目负责人的要求全部填 0，版面由视觉规范定，这里不算布局。
// 端口：竖向元件 0 为上、1 为下；母线 0 左端、1 右端、2 到 6 为上侧分接、7 到 11 为下侧分接。
// 一个端口可以接多条连线，表示 T 接，接地刀闸和避雷器从相邻的段上分出。

const int kSiteId = 1;
const qint64 kUnitModelId = 1;

const int kPortTop = 0;
const int kPortBottom = 1;
const int kBusLeftEnd = 0;
const int kBusRightEnd = 1;
const int kBusTopIncoming = 2;  // 501 进线接母线的上侧分接。
const int kBusTopStation = 3;   // 站用变接母线的上侧分接；下侧分接已由集电线和 SVG 等占满。
const int kBusBottomFirst = 7;  // 下侧分接 7 到 11 依次接 #1 到 #5 集电线。

// 双位遥信两位取值（写入 REALVALUE）：01 分，10 合，11 为不定，00 也按不定处理。
const int kPosNone = -1;
const int kPosOpen = 1;
const int kPosClosed = 2;
const int kPosIndeterminate = 3;

// 品质无效位（scada 的 quality.h 的 Invalid）：该间隔的装置通讯中断，前置把这些点
// 置无效、值保持，主接线图画通讯中断（开关、状态信号在白底块上，数值量显示 ***）。
const qint64 kStatusInvalid = 0x80;

// 合成样例设备表：一行一台设备，或一个只有量测的对象（避雷器、PT、主变、SVG、站用变）。
// key 是样例内查找键；code 是现场编号式的设备号，没有编号的为空串，此时用 name 作为显示名。
// bayId 为间隔号，同时作为测控装置 UNITID。
// position 为位置态（见上）；control 表示有遥控；maintenance 表示检修挂牌（单独的遥信点）；
// commBreak 表示所在装置通讯中断，该设备的遥信、量测品质无效。
struct SampleDevice {
    const char *key;
    const char *code;
    const char *name;
    sym::SymbolKind kind;
    qint64 equipId;
    qint64 bayId;
    int position;
    bool control;
    bool maintenance;
    bool commBreak;
};

// 设备清单（按间隔排列）。间隔：1 110 kV 出线；2 #1 主变；3 501 进线（已在母线的上侧接入，见 wireMainAndIncoming）；
// 4 到 8 为 #1 到 #5 光伏集电线；9 为 #1 SVG；10 为 35 kV 母线 PT；11 为 #1 接地站用变。
//
// 初始状态：大部分断路器合位；分位有 515 和各接地刀闸；不定态为 5133（双位 11）；
// 通讯中断为 511 和 5110（间隔 8 的装置离线）；检修挂牌为 5150。
const SampleDevice kDevices[] = {
    {"PT110", "", "线路 PT", sym::SymbolKindVoltageTransformer, 1, 1, kPosNone, false, false, false},
    {"LA110", "", "线路侧避雷器", sym::SymbolKindArrester, 2, 1, kPosNone, false, false, false},
    {"8440", "8440", "", sym::SymbolKindEarthingSwitch, 3, 1, kPosOpen, false, false, false},
    {"8442", "8442", "", sym::SymbolKindDisconnector, 4, 1, kPosClosed, false, false, false},
    {"844", "844", "", sym::SymbolKindBreaker, 5, 1, kPosClosed, true, false, false},
    {"84420", "84420", "", sym::SymbolKindEarthingSwitch, 6, 1, kPosOpen, false, false, false},
    {"8441", "8441", "", sym::SymbolKindDisconnector, 7, 1, kPosClosed, false, false, false},
    {"84410", "84410", "", sym::SymbolKindEarthingSwitch, 8, 1, kPosOpen, false, false, false},
    {"84400", "84400", "", sym::SymbolKindEarthingSwitch, 9, 1, kPosOpen, false, false, false},
    {"MAIN1", "", "#1 主变", sym::SymbolKindOltcTransformer, 10, 2, kPosNone, false, false, false},
    {"501", "501", "", sym::SymbolKindBreaker, 11, 3, kPosClosed, true, false, false},
    {"503", "503", "", sym::SymbolKindBreaker, 12, 4, kPosClosed, true, false, false},
    {"5030", "5030", "", sym::SymbolKindEarthingSwitch, 13, 4, kPosOpen, false, false, false},
    {"LA_C1", "", "#1 光伏集电线避雷器", sym::SymbolKindArrester, 14, 4, kPosNone, false, false, false},
    {"505", "505", "", sym::SymbolKindBreaker, 15, 5, kPosClosed, true, false, false},
    {"5050", "5050", "", sym::SymbolKindEarthingSwitch, 16, 5, kPosOpen, false, false, false},
    {"LA_C2", "", "#2 光伏集电线避雷器", sym::SymbolKindArrester, 17, 5, kPosNone, false, false, false},
    {"507", "507", "", sym::SymbolKindBreaker, 18, 6, kPosClosed, true, false, false},
    {"5070", "5070", "", sym::SymbolKindEarthingSwitch, 19, 6, kPosOpen, false, false, false},
    {"LA_C3", "", "#3 光伏集电线避雷器", sym::SymbolKindArrester, 20, 6, kPosNone, false, false, false},
    {"509", "509", "", sym::SymbolKindBreaker, 21, 7, kPosClosed, true, false, false},
    {"5090", "5090", "", sym::SymbolKindEarthingSwitch, 22, 7, kPosOpen, false, false, false},
    {"LA_C4", "", "#4 光伏集电线避雷器", sym::SymbolKindArrester, 23, 7, kPosNone, false, false, false},
    {"511", "511", "", sym::SymbolKindBreaker, 24, 8, kPosClosed, true, false, true},
    {"5110", "5110", "", sym::SymbolKindEarthingSwitch, 25, 8, kPosOpen, false, false, true},
    {"513", "513", "", sym::SymbolKindBreaker, 26, 9, kPosClosed, true, false, false},
    {"5130", "5130", "", sym::SymbolKindDisconnector, 27, 9, kPosClosed, false, false, false},
    {"5133", "5133", "", sym::SymbolKindDisconnector, 28, 9, kPosIndeterminate, false, false, false},
    {"51330", "51330", "", sym::SymbolKindEarthingSwitch, 29, 9, kPosOpen, false, false, false},
    {"5135", "5135", "", sym::SymbolKindBreaker, 30, 9, kPosClosed, true, false, false},
    {"SVG1", "", "#1 SVG", sym::SymbolKindSvg, 31, 9, kPosNone, false, false, false},
    {"5003", "5003", "", sym::SymbolKindDisconnector, 32, 10, kPosClosed, false, false, false},
    {"PT35", "", "35kV 母线 PT", sym::SymbolKindVoltageTransformer, 33, 10, kPosNone, false, false, false},
    {"LA35", "", "35kV 母线避雷器", sym::SymbolKindArrester, 34, 10, kPosNone, false, false, false},
    {"515", "515", "", sym::SymbolKindBreaker, 35, 11, kPosOpen, true, false, false},
    {"5150", "5150", "", sym::SymbolKindEarthingSwitch, 36, 11, kPosClosed, false, true, false},
    {"TR1", "", "#1 接地站用变", sym::SymbolKindStationTransformer, 37, 11, kPosNone, false, false, false},
};
const int kDeviceCount = int(sizeof(kDevices) / sizeof(kDevices[0]));

// 量测项：名称和单位。名称中文或 Ua 之类的代号，直接作为源串。
struct SampleMeasure {
    const char *name;
    const char *unit;
};

const SampleMeasure kMainXfmrMeasures[] = {
    {"油面温度 1", "℃"},
    {"油面温度 2", "℃"},
    {"绕组温度", "℃"},
    {"档位", ""},
};
const SampleMeasure kLineVoltageMeasures[] = {
    {"Ua", "kV"},
    {"Ub", "kV"},
    {"Uc", "kV"},
    {"Uab", "kV"},
};
const SampleMeasure kBusVoltageMeasures[] = {
    {"Ua", "kV"},
    {"Ub", "kV"},
    {"Uc", "kV"},
    {"Uab", "kV"},
    {"Fr", "Hz"},
};
// 集电线、501、SVG、站用变间隔的 Ia、P、Q、COS。
const SampleMeasure kBayPowerMeasures[] = {
    {"Ia", "A"},
    {"P", "kW"},
    {"Q", "kvar"},
    {"COS", ""},
};

struct SampleMeasureGroup {
    const char *hostKey;  // 量测对象（设备表的 key）。
    const SampleMeasure *items;
    int count;
};

// 量测分组：#1 主变；110 kV 侧电压挂线路 PT、电流功率挂 844；35 kV 母线挂母线 PT；各间隔挂本间隔断路器或本体。
const SampleMeasureGroup kMeasureGroups[] = {
    {"MAIN1", kMainXfmrMeasures, 4},
    {"PT110", kLineVoltageMeasures, 4},
    {"844", kBayPowerMeasures, 4},
    {"PT35", kBusVoltageMeasures, 5},
    {"503", kBayPowerMeasures, 4},
    {"505", kBayPowerMeasures, 4},
    {"507", kBayPowerMeasures, 4},
    {"509", kBayPowerMeasures, 4},
    {"511", kBayPowerMeasures, 4},
    {"501", kBayPowerMeasures, 4},
    {"SVG1", kBayPowerMeasures, 4},
    {"TR1", kBayPowerMeasures, 4},
};
const int kMeasureGroupCount = int(sizeof(kMeasureGroups) / sizeof(kMeasureGroups[0]));

// 光伏集电线：断路器、线路侧接地刀闸、避雷器、馈线箭头。#5 只有断路器和接地刀闸（按清单，无避雷器和馈线）。
struct CollectorBay {
    const char *breakerKey;
    const char *earthKey;
    const char *arresterKey;  // 空串表示没有。
    const char *feederKey;    // 空串表示没有。
    int tap;
};

const CollectorBay kCollectorBays[] = {
    {"503", "5030", "LA_C1", "FDR_C1", kBusBottomFirst},
    {"505", "5050", "LA_C2", "FDR_C2", kBusBottomFirst + 1},
    {"507", "5070", "LA_C3", "FDR_C3", kBusBottomFirst + 2},
    {"509", "5090", "LA_C4", "FDR_C4", kBusBottomFirst + 3},
    {"511", "5110", "", "", kBusBottomFirst + 4},
};
const int kCollectorBayCount = int(sizeof(kCollectorBays) / sizeof(kCollectorBays[0]));

// 样例跳转按钮名称，目标留空。
const char *const kJumpButtonNames[] = {
    "#1光伏集电线",
    "#1SVG",
    "35kV母线PT",
    "#1接地站用变",
    "110kV出线",
    "#1主变",
    "400V",
};

const SampleDevice *findDevice(const QString &key)
{
    for (int i = 0; i < kDeviceCount; ++i) {
        if (QString::fromLatin1(kDevices[i].key) == key) {
            return &kDevices[i];
        }
    }
    return 0;
}

const SampleDevice *deviceOfEquip(qint64 equipId)
{
    if (equipId == 0) {
        return 0;
    }
    for (int i = 0; i < kDeviceCount; ++i) {
        if (kDevices[i].equipId == equipId) {
            return &kDevices[i];
        }
    }
    return 0;
}

// 图元上显示的编号：有编号的显示设备号，没有的显示名称。
QString deviceLabel(const SampleDevice &d)
{
    if (d.code[0] != '\0') {
        return QString::fromLatin1(d.code);
    }
    return canvasTr(d.name);
}

QString kindText(sym::SymbolKind kind)
{
    switch (kind) {
    case sym::SymbolKindBreaker:
        return canvasTr("断路器");
    case sym::SymbolKindDisconnector:
        return canvasTr("隔离开关");
    case sym::SymbolKindEarthingSwitch:
        return canvasTr("接地刀闸");
    case sym::SymbolKindArrester:
        return canvasTr("避雷器");
    case sym::SymbolKindVoltageTransformer:
        return canvasTr("电压互感器");
    case sym::SymbolKindOltcTransformer:
        return canvasTr("有载调压变压器");
    case sym::SymbolKindStationTransformer:
        return canvasTr("站用变");
    case sym::SymbolKindSvg:
        return canvasTr("SVG");
    case sym::SymbolKindFeeder:
        return canvasTr("馈线");
    case sym::SymbolKindBusbar:
        return canvasTr("母线");
    default:
        return sym::SymbolKindTable::info(kind).name;
    }
}

sym::SymbolState stateOf(const SampleDevice &d)
{
    if (d.maintenance) {
        return sym::SymbolState::Maintenance;
    }
    if (d.commBreak) {
        return sym::SymbolState::CommBreak;
    }
    if (d.position == kPosOpen) {
        return sym::SymbolState::Open;
    }
    if (d.position == kPosClosed) {
        return sym::SymbolState::Closed;
    }
    if (d.position == kPosIndeterminate) {
        return sym::SymbolState::Indeterminate;
    }
    return sym::SymbolState::Normal;
}

class SampleBuilder {
public:
    explicit SampleBuilder(CanvasSceneData *data)
        : m_data(data), m_layerId(data->layers().first().id), m_serial(0)
    {
    }

    // 放一个图元，坐标填 0。key 是样例内查找键，连线用它找到图元 id。
    void place(const QString &key, sym::SymbolKind kind, const QString &label, qint64 equipId)
    {
        CanvasElement e;
        e.id = QString::fromLatin1("el-%1-%2").arg(static_cast<int>(kind)).arg(++m_serial);
        e.layerId = m_layerId;
        e.kind = kindText(kind);
        e.label = label;
        e.equipId = equipId;
        e.graId = static_cast<qint64>(kind);
        e.x = 0.0;
        e.y = 0.0;
        m_data->elements().append(e);
        m_ids.insert(key, e.id);
    }

    void wire(const QString &fromKey, int fromPort, const QString &toKey, int toPort)
    {
        CanvasWire w;
        w.id = QString::fromLatin1("wire-%1").arg(++m_serial);
        w.layerId = m_layerId;
        w.fromElementId = m_ids.value(fromKey);
        w.fromPort = fromPort;
        w.toElementId = m_ids.value(toKey);
        w.toPort = toPort;
        m_data->wires().append(w);
    }

    QString idOf(const QString &key) const
    {
        return m_ids.value(key);
    }

private:
    CanvasSceneData *m_data;
    QString m_layerId;
    int m_serial;
    QHash<QString, QString> m_ids;
};

void placeDevices(SampleBuilder *b)
{
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &d = kDevices[i];
        b->place(QString::fromLatin1(d.key), d.kind, deviceLabel(d), d.equipId);
    }
}

// 没有设备号、不属于设备表的图元：线路、母线、光伏集电线馈线、400V 出口。
void placeFrame(SampleBuilder *b)
{
    b->place(QStringLiteral("LINE110"), sym::SymbolKindFeeder, canvasTr("110kV 线路"), 0);
    b->place(QStringLiteral("BUS35"), sym::SymbolKindBusbar, canvasTr("35kV I 母"), 0);
    b->place(QStringLiteral("FDR_C1"), sym::SymbolKindFeeder, canvasTr("#1 光伏集电线"), 0);
    b->place(QStringLiteral("FDR_C2"), sym::SymbolKindFeeder, canvasTr("#2 光伏集电线"), 0);
    b->place(QStringLiteral("FDR_C3"), sym::SymbolKindFeeder, canvasTr("#3 光伏集电线"), 0);
    b->place(QStringLiteral("FDR_C4"), sym::SymbolKindFeeder, canvasTr("#4 光伏集电线"), 0);
    b->place(QStringLiteral("FDR_400V"), sym::SymbolKindFeeder, canvasTr("400V 出口 515-D0"), 0);
}

// 110 kV 出线：线路 → 8442 → 844 → 8441 → #1 主变高压侧。线路侧避雷器、线路 PT、各段接地刀闸从分支上接出。
void wireLine110(SampleBuilder *b)
{
    b->wire(QStringLiteral("LINE110"), kPortBottom, QStringLiteral("8442"), kPortTop);
    b->wire(QStringLiteral("8442"), kPortBottom, QStringLiteral("844"), kPortTop);
    b->wire(QStringLiteral("844"), kPortBottom, QStringLiteral("8441"), kPortTop);
    b->wire(QStringLiteral("8441"), kPortBottom, QStringLiteral("MAIN1"), kPortTop);
    b->wire(QStringLiteral("LINE110"), kPortBottom, QStringLiteral("LA110"), kPortTop);
    b->wire(QStringLiteral("LINE110"), kPortBottom, QStringLiteral("PT110"), kPortTop);
    b->wire(QStringLiteral("LINE110"), kPortBottom, QStringLiteral("8440"), kPortTop);
    b->wire(QStringLiteral("8442"), kPortBottom, QStringLiteral("84420"), kPortTop);
    b->wire(QStringLiteral("844"), kPortTop, QStringLiteral("84400"), kPortTop);
    b->wire(QStringLiteral("8441"), kPortTop, QStringLiteral("84410"), kPortTop);
}

// #1 主变低压侧经 501 进线断路器接 35 kV I 母。
void wireMainAndIncoming(SampleBuilder *b)
{
    b->wire(QStringLiteral("MAIN1"), kPortBottom, QStringLiteral("501"), kPortTop);
    b->wire(QStringLiteral("501"), kPortBottom, QStringLiteral("BUS35"), kBusTopIncoming);
}

// 光伏集电线：母线下侧分接 → 断路器 → 线路侧接地刀闸、避雷器、馈线箭头。
void wireCollectors(SampleBuilder *b)
{
    for (int i = 0; i < kCollectorBayCount; ++i) {
        const CollectorBay &c = kCollectorBays[i];
        const QString breaker = QString::fromLatin1(c.breakerKey);
        b->wire(QStringLiteral("BUS35"), c.tap, breaker, kPortTop);
        b->wire(breaker, kPortBottom, QString::fromLatin1(c.earthKey), kPortTop);
        if (c.arresterKey[0] != '\0') {
            b->wire(breaker, kPortBottom, QString::fromLatin1(c.arresterKey), kPortTop);
        }
        if (c.feederKey[0] != '\0') {
            b->wire(breaker, kPortBottom, QString::fromLatin1(c.feederKey), kPortTop);
        }
    }
}

// #1 SVG：513 → 5130 → 5133 → 5135 → SVG 本体，51330 接在 5133 段上。
void wireSvgBay(SampleBuilder *b)
{
    b->wire(QStringLiteral("BUS35"), kBusLeftEnd, QStringLiteral("513"), kPortTop);
    b->wire(QStringLiteral("513"), kPortBottom, QStringLiteral("5130"), kPortTop);
    b->wire(QStringLiteral("5130"), kPortBottom, QStringLiteral("5133"), kPortTop);
    b->wire(QStringLiteral("5133"), kPortBottom, QStringLiteral("5135"), kPortTop);
    b->wire(QStringLiteral("5135"), kPortBottom, QStringLiteral("SVG1"), kPortTop);
    b->wire(QStringLiteral("5133"), kPortBottom, QStringLiteral("51330"), kPortTop);
}

// 35 kV 母线 PT：5003 → 母线 PT，避雷器从 5003 段上分出。
void wirePtBay(SampleBuilder *b)
{
    b->wire(QStringLiteral("BUS35"), kBusRightEnd, QStringLiteral("5003"), kPortTop);
    b->wire(QStringLiteral("5003"), kPortBottom, QStringLiteral("PT35"), kPortTop);
    b->wire(QStringLiteral("5003"), kPortBottom, QStringLiteral("LA35"), kPortTop);
}

// #1 接地站用变：515 → 站用变 → 400V 出口 515-D0，5150 接在 515 下方的段上。
void wireStationServiceBay(SampleBuilder *b)
{
    b->wire(QStringLiteral("BUS35"), kBusTopStation, QStringLiteral("515"), kPortTop);
    b->wire(QStringLiteral("515"), kPortBottom, QStringLiteral("5150"), kPortTop);
    b->wire(QStringLiteral("515"), kPortBottom, QStringLiteral("TR1"), kPortTop);
    b->wire(QStringLiteral("TR1"), kPortBottom, QStringLiteral("FDR_400V"), kPortTop);
}

// 点表的一行公共字段：间隔、设备、装置、测点号。
void fillDigitalCommon(RtDigitalRow *row, qint64 signalId, const SampleDevice &d)
{
    row->YXSIGNALID = signalId;
    row->SITEID = kSiteId;
    row->BAYID = d.bayId;
    row->EQUIPID = d.equipId;
    row->UNITID = d.bayId;
    row->UNITMODELID = kUnitModelId;
    row->POINTID = signalId;
}

QList<RtAnalogRow> sampleAnalogRows()
{
    QList<RtAnalogRow> rows;
    qint64 ycId = 0;
    for (int g = 0; g < kMeasureGroupCount; ++g) {
        const SampleMeasureGroup &group = kMeasureGroups[g];
        const SampleDevice *host = findDevice(QString::fromLatin1(group.hostKey));
        if (host == 0) {
            continue;
        }
        for (int i = 0; i < group.count; ++i) {
            const SampleMeasure &item = group.items[i];
            RtAnalogRow row;
            row.YCSIGNALID = ++ycId;
            row.YCSIGNALNAME = canvasTr("%1 %2").arg(deviceLabel(*host)).arg(canvasTr(item.name));
            row.SITEID = kSiteId;
            row.BAYID = host->bayId;
            row.EQUIPID = host->equipId;
            row.UNITID = host->bayId;
            row.UNITMODELID = kUnitModelId;
            row.POINTID = ycId;
            row.STATUS = host->commBreak ? kStatusInvalid : 0;
            row.valueUnitName = QString::fromUtf8(item.unit);
            rows.append(row);
        }
    }
    return rows;
}

QList<RtDigitalRow> sampleDigitalRows()
{
    QList<RtDigitalRow> rows;
    // 全站事故总是站级信号，不挂间隔和设备，信号号 1。
    RtDigitalRow station;
    station.YXSIGNALID = 1;
    station.YXSIGNALNAME = canvasTr("全站事故总");
    station.SITEID = kSiteId;
    station.POINTID = 1;
    station.REALVALUE = 0;
    rows.append(station);

    qint64 yxId = 1;
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &d = kDevices[i];
        const QString label = deviceLabel(d);
        if (d.position != kPosNone) {
            RtDigitalRow row;
            fillDigitalCommon(&row, ++yxId, d);
            row.YXSIGNALNAME = canvasTr("%1 位置").arg(label);
            row.REALVALUE = d.position;
            row.STATUS = d.commBreak ? kStatusInvalid : 0;
            rows.append(row);
        }
        if (d.maintenance) {
            RtDigitalRow row;
            fillDigitalCommon(&row, ++yxId, d);
            row.YXSIGNALNAME = canvasTr("%1 检修挂牌").arg(label);
            row.REALVALUE = 1;
            rows.append(row);
        }
    }
    return rows;
}

QList<RtControlRow> sampleControlRows()
{
    QList<RtControlRow> rows;
    qint64 ykId = 0;
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &d = kDevices[i];
        if (!d.control) {
            continue;
        }
        RtControlRow row;
        row.CTRLSIGNALID = ++ykId;
        row.CTRLSIGNALNAME = canvasTr("%1 遥控").arg(deviceLabel(d));
        row.SITEID = kSiteId;
        row.BAYID = d.bayId;
        row.EQUIPID = d.equipId;
        row.UNITID = d.bayId;
        row.UNITMODELID = kUnitModelId;
        row.CLOSEPOINTID = ykId;
        row.CLOSEDESCRIPTION = canvasTr("合闸");
        row.TRIPDESCRIPTION = canvasTr("分闸");
        rows.append(row);
    }
    return rows;
}

// 遥脉、遥设沿用原样例各一点，挂在 844 和 #1 主变上。
QList<RtPowerRow> samplePowerRows()
{
    QList<RtPowerRow> rows;
    const SampleDevice *breaker = findDevice(QStringLiteral("844"));
    if (breaker == 0) {
        return rows;
    }
    RtPowerRow row;
    row.YMSIGNALID = 1;
    row.YMSIGNALNAME = canvasTr("844 上网电量");
    row.SITEID = kSiteId;
    row.BAYID = breaker->bayId;
    row.EQUIPID = breaker->equipId;
    row.UNITID = breaker->bayId;
    row.UNITMODELID = kUnitModelId;
    row.POINTID = 1;
    rows.append(row);
    return rows;
}

QList<ArpSetRow> sampleSetRows()
{
    QList<ArpSetRow> rows;
    const SampleDevice *xfmr = findDevice(QStringLiteral("MAIN1"));
    if (xfmr == 0) {
        return rows;
    }
    ArpSetRow row;
    row.YSSIGNALID = 1;
    row.YSSIGNALNAME = canvasTr("#1 主变 档位设定");
    row.SITEID = kSiteId;
    row.BAYID = xfmr->bayId;
    row.EQUIPID = xfmr->equipId;
    row.UNITID = xfmr->bayId;
    row.UNITMODELID = kUnitModelId;
    row.POINTID = 1;
    rows.append(row);
    return rows;
}

// 取某设备的位置遥信行。站级的全站事故总不挂设备，不会被匹配到。
const RtDigitalRow *positionRowOf(const QList<RtDigitalRow> &rows, qint64 equipId)
{
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).EQUIPID == equipId) {
            return &rows.at(i);
        }
    }
    return 0;
}

} // namespace

void MockCanvasData::fillSamplePointTables(QList<RtAnalogRow> *analog,
                                           QList<RtDigitalRow> *digital,
                                           QList<RtControlRow> *control,
                                           QList<RtPowerRow> *power,
                                           QList<ArpSetRow> *set)
{
    if (analog != 0) {
        *analog = sampleAnalogRows();
    }
    if (digital != 0) {
        *digital = sampleDigitalRows();
    }
    if (control != 0) {
        *control = sampleControlRows();
    }
    if (power != 0) {
        *power = samplePowerRows();
    }
    if (set != 0) {
        *set = sampleSetRows();
    }
}

QString MockCanvasData::pictureFileName()
{
    return QString::fromLatin1("pv_station_sample.wir");
}

void MockCanvasData::fillSampleDocument(CanvasDocument *document)
{
    if (document == 0) {
        return;
    }

    PicFileInfo pic;
    pic.picId = 9001;
    pic.picFileName = MockCanvasData::pictureFileName();
    pic.picVersionInfo = QString::fromLatin1("v1");
    pic.lastSaveTime = QDateTime::currentDateTimeUtc();
    pic.siteId = kSiteId;
    pic.picType = 1;

    SceneFileInfo scene;
    scene.picId = pic.picId;
    scene.picName = canvasTr("示例光伏电站主接线图（示例数据，不对应任何现场站）");
    scene.remark = canvasTr("示例数据，不对应任何现场站");
    scene.fileId = 1;
    scene.picType = pic.picType;
    scene.siteId = pic.siteId;

    PicEngineerInfo engineer;
    engineer.picId = pic.picId;
    engineer.picFileName = pic.picFileName;
    engineer.picVersionInfo = pic.picVersionInfo;
    engineer.lastSaveTime = pic.lastSaveTime.toString(Qt::ISODate);

    CanvasSceneData &data = document->sceneData();
    data.layers().clear();
    data.elements().clear();
    data.wires().clear();
    data.bindings().clear();
    data.ensureDefaultLayers();

    SampleBuilder b(&data);
    placeDevices(&b);
    placeFrame(&b);
    wireLine110(&b);
    wireMainAndIncoming(&b);
    wireCollectors(&b);
    wireSvgBay(&b);
    wirePtBay(&b);
    wireStationServiceBay(&b);
    // 版面与显示属性（坐标、电压、手车、母线分接）由 Opus 维护，见 sample_layout.cpp。
    applySampleLayout(&data, [&b](const QString &key) { return b.idOf(key); });

    // 每个开关绑定它的位置遥信。5133 是双点：这里绑定 YX 22，合位点 29 与分位点 30 在库里（见 tests/station_fixture.sql）。
    const QList<RtDigitalRow> digital = sampleDigitalRows();
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &d = kDevices[i];
        const bool isSwitch = d.kind == sym::SymbolKindBreaker
            || d.kind == sym::SymbolKindDisconnector || d.kind == sym::SymbolKindEarthingSwitch;
        const RtDigitalRow *position = isSwitch ? positionRowOf(digital, d.equipId) : 0;
        if (position == 0) {
            continue;
        }
        PointBinding binding;
        binding.elementId = b.idOf(QString::fromLatin1(d.key));
        binding.tableKind = PointTableKind::RtDigital;
        binding.signalId = position->YXSIGNALID;
        binding.signalName = position->YXSIGNALNAME;
        binding.pointId = position->POINTID;
        binding.equipId = position->EQUIPID;
        binding.unitId = position->UNITID;
        binding.unitModelId = position->UNITMODELID;
        data.setBinding(binding);
    }

    // 遥测显示：#1 主变油面温度 1、110 kV 线路 PT Ua、35 kV 母线 Ua、站用变 Ia（遥测 1、5、13、46）。
    struct TelemetryBinding {
        const char *key;
        qint64 ycId;
    };
    const TelemetryBinding telemetry[] = {
        {"MAIN1", 1}, {"PT110", 5}, {"PT35", 13}, {"TR1", 46},
    };
    QHash<qint64, QString> analogNames;
    const QList<RtAnalogRow> analog = sampleAnalogRows();
    for (int i = 0; i < analog.size(); ++i) {
        analogNames.insert(analog.at(i).YCSIGNALID, analog.at(i).YCSIGNALNAME);
    }
    for (int i = 0; i < int(sizeof(telemetry) / sizeof(telemetry[0])); ++i) {
        const SampleDevice *device = findDevice(QString::fromLatin1(telemetry[i].key));
        if (device == 0) {
            continue;
        }
        PointBinding binding;
        binding.elementId = b.idOf(QString::fromLatin1(telemetry[i].key));
        binding.tableKind = PointTableKind::RtAnalog;
        binding.signalId = telemetry[i].ycId;
        binding.signalName = analogNames.value(telemetry[i].ycId);
        binding.pointId = telemetry[i].ycId;
        binding.equipId = device->equipId;
        data.setBinding(binding);
    }

    pic.qtContent = data.toQtContent();

    QString error;
    document->loadFromRecords(pic, scene, engineer, &error);
}

QMap<QString, sym::SymbolState> MockCanvasData::sampleElementStates(const CanvasSceneData &data)
{
    QMap<QString, sym::SymbolState> states;
    const QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        const SampleDevice *d = deviceOfEquip(elements.at(i).equipId);
        if (d != 0) {
            states.insert(elements.at(i).id, stateOf(*d));
        }
    }
    return states;
}

QList<SampleJumpButton> MockCanvasData::sampleJumpButtons()
{
    QList<SampleJumpButton> buttons;
    const int count = int(sizeof(kJumpButtonNames) / sizeof(kJumpButtonNames[0]));
    for (int i = 0; i < count; ++i) {
        SampleJumpButton button;
        button.buttonName = canvasTr(kJumpButtonNames[i]);
        button.targetId = 0;
        buttons.append(button);
    }
    return buttons;
}

} // namespace canvas
} // namespace arp
