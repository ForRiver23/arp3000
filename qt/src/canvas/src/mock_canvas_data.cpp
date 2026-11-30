#include "arp/canvas/mock_canvas_data.h"

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/canvas/canvas_i18n.h"
#include "sample_layout.h"

#include "arp/canvas/chart_style.h"
#include "arp/canvas/measure_color.h"
#include "arp/canvas/table_style.h"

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
// 单位同配置库的量纲（STDVALUNIT：MW、Mvar），数值量级同 synthetic_fixture 的初值（844 P 34.8 MW、
// 集电线 7.4 MW 起）。
const SampleMeasure kBayPowerMeasures[] = {
    {"Ia", "A"},
    {"P", "MW"},
    {"Q", "Mvar"},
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

// 光伏集电线：断路器、线路侧接地刀闸、避雷器、馈线箭头。#5 的避雷器、馈线只画在画面上（没有设备号，
// 不进设备表和点表），#5 的装置通讯中断时整个间隔照样看得出。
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
    {"511", "5110", "LA_C5", "FDR_C5", kBusBottomFirst + 4},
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

    CanvasElement *element(const QString &key)
    {
        return m_data->findElement(m_ids.value(key));
    }

    // 放一个基本图形（文字、按钮、数值量），坐标、尺寸直接给。
    CanvasElement *shape(const QString &key, const char *shapeKind, const QString &label, qreal x,
                         qreal y, qreal w, qreal h)
    {
        CanvasElement e;
        e.id = QString::fromLatin1("el-shape-%1").arg(++m_serial);
        e.layerId = m_layerId;
        e.kind = QString::fromLatin1(kShapeKindPrefix) + QString::fromLatin1(shapeKind);
        e.label = label;
        e.x = x;
        e.y = y;
        e.width = w;
        e.height = h;
        m_data->elements().append(e);
        m_ids.insert(key, e.id);
        return &m_data->elements().last();
    }

    void bind(const QString &key, PointTableKind table, qint64 signalId, const QString &name,
              qint64 equipId)
    {
        PointBinding binding;
        binding.elementId = m_ids.value(key);
        binding.tableKind = table;
        binding.signalId = signalId;
        binding.signalName = name;
        binding.pointId = signalId;
        binding.equipId = equipId;
        m_data->setBinding(binding);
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
    b->place(QStringLiteral("FDR_C5"), sym::SymbolKindFeeder, canvasTr("#5 光伏集电线"), 0);
    b->place(QStringLiteral("LA_C5"), sym::SymbolKindArrester, canvasTr("#5 光伏集电线避雷器"), 0);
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

// 离线的间隔（#5 光伏集电线，511 的测控装置通讯中断），量测初值为 0。
const qint64 kOfflineBay = 8;

/* 量测的初值，同 studio 的 synthetic_fixture（analogSpecFor）：110 kV 相电压 64.1 kV、线电压 111 kV，
 * 35 kV 相电压 20.4、线电压 35.3，频率 50.01，主变油温 54.2 / 55.8、绕温 62.5、档位 9；844 与 501
 * 的 Ia 182.5 A、P 34.8 MW、Q 2.1 Mvar；集电线 Ia 118 A、P 7.4 MW 起逐路加；SVG Q 4.5 Mvar；功率因数
 * 0.992。离线间隔为 0。 */
double sampleValue(const SampleDevice &device, const char *item)
{
    const QString name = QString::fromUtf8(item);
    const bool is110 = device.bayId == 1 || device.bayId == 2;
    const bool feeder = device.bayId >= 4 && device.bayId <= 8;
    if (device.bayId == kOfflineBay) {
        return 0.0;
    }
    if (name == QLatin1String("Ua") || name == QLatin1String("Ub") || name == QLatin1String("Uc")) {
        return is110 ? 64.1 : 20.4;
    }
    if (name == QLatin1String("Uab")) {
        return is110 ? 111.0 : 35.3;
    }
    if (name == QLatin1String("Fr")) {
        return 50.01;
    }
    if (name.contains(QStringLiteral("油面温度"))) {
        return name.endsWith(QLatin1Char('2')) ? 55.8 : 54.2;
    }
    if (name.contains(QStringLiteral("绕组温度"))) {
        return 62.5;
    }
    if (name.contains(QStringLiteral("档位"))) {
        return 9.0;
    }
    if (name == QLatin1String("Ia")) {
        if (device.bayId == 1 || device.bayId == 3) {
            return 182.5;
        }
        if (device.bayId == 9) {
            return 74.2;
        }
        if (device.bayId == 11) {
            return 18.2;
        }
        return feeder ? 118.0 + (device.bayId - 4) * 6.5 : 0.0;
    }
    if (name == QLatin1String("P")) {
        if (device.bayId == 1 || device.bayId == 3) {
            return 34.8;
        }
        if (device.bayId == 9) {
            return 0.12;
        }
        if (device.bayId == 11) {
            return 0.32;
        }
        return feeder ? 7.4 + (device.bayId - 4) * 0.45 : 0.0;
    }
    if (name == QLatin1String("Q")) {
        if (device.bayId == 9) {
            return 4.5;
        }
        if (device.bayId == 1 || device.bayId == 3) {
            return 2.1;
        }
        return 0.35;
    }
    if (name == QLatin1String("COS")) {
        return 0.992;
    }
    return 0.0;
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
            row.REALVALUE = sampleValue(*host, item.name);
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


// 量测组在遥测点表里的第一个信号号（点表按 kMeasureGroups 的次序从 1 连续编号）。
qint64 firstYcOf(const char *hostKey)
{
    qint64 next = 1;
    for (int g = 0; g < kMeasureGroupCount; ++g) {
        if (QString::fromLatin1(kMeasureGroups[g].hostKey) == QLatin1String(hostKey)) {
            return next;
        }
        next += kMeasureGroups[g].count;
    }
    return 0;
}

const SampleMeasureGroup *groupOf(const char *hostKey)
{
    for (int g = 0; g < kMeasureGroupCount; ++g) {
        if (QString::fromLatin1(kMeasureGroups[g].hostKey) == QLatin1String(hostKey)) {
            return &kMeasureGroups[g];
        }
    }
    return 0;
}

/* 量测的显示格式：电压、频率、功率两位小数，电流、温度一位，档位整数，功率因数三位。 */
QString measureFormat(const QString &name)
{
    if (name == QLatin1String("COS")) {
        return QStringLiteral("#.###");
    }
    if (name == QLatin1String("Ia") || name.contains(QStringLiteral("温度"))) {
        return QStringLiteral("##.#");
    }
    if (name.contains(QStringLiteral("档位"))) {
        return QStringLiteral("##");
    }
    return QStringLiteral("##.##");
}

/* 量测显示的短名：「油面温度 1」写「油温1」，其余照名称。 */
QString measureCaption(const QString &name)
{
    if (name.contains(QStringLiteral("油面温度"))) {
        return canvasTr("油温%1").arg(name.right(1));
    }
    if (name.contains(QStringLiteral("绕组温度"))) {
        return canvasTr("绕温");
    }
    return canvasTr(name.toUtf8().constData());
}

// 量测显示：宽 132、高 22 一行，11 磅字（1920 × 1000 铺满时约 15 像素），左对齐「名 值 单位」。
const qreal kMeasureWidth = 132.0;
const qreal kMeasureLine = 22.0;

/* 一组量测竖着排：左上角 (x, y)，从组里第 from 项起排 count 项（count 为 -1 时排到组尾）。 */
void placeMeasures(SampleBuilder *b, const char *hostKey, qreal x, qreal y, int from = 0,
                   int count = -1)
{
    const SampleMeasureGroup *group = groupOf(hostKey);
    const SampleDevice *host = findDevice(QString::fromLatin1(hostKey));
    if (group == 0 || host == 0) {
        return;
    }
    const qint64 first = firstYcOf(hostKey);
    const int last = count < 0 ? group->count : qMin(group->count, from + count);
    for (int i = from; i < last; ++i) {
        const SampleMeasure &item = group->items[i];
        const QString name = QString::fromUtf8(item.name);
        const QString key = QString::fromLatin1("%1.yc%2").arg(QLatin1String(hostKey)).arg(i);
        // 名称不画在画面上（数值量只写前缀、值、单位），给组态工具的预览点表、属性窗认它是哪个量。
        const QString pointName =
            canvasTr("%1 %2").arg(deviceLabel(*host)).arg(canvasTr(item.name));
        CanvasElement *e = b->shape(key, "analog", pointName, x, y + (i - from) * kMeasureLine,
                                    kMeasureWidth, kMeasureLine);
        e->style.valueFormat = measureFormat(name);
        e->style.prefix = measureCaption(name) + QLatin1Char(' ');
        e->style.suffix = item.unit[0] != '\0'
                              ? QLatin1Char(' ') + QString::fromUtf8(item.unit)
                              : QString();
        e->style.fontPointSize = 11;
        e->style.textAlign = int(Qt::AlignLeft | Qt::AlignVCenter);
        // 一列量测不画框：几十个小框挤在一起反而难认，越限时照样换告警红底。
        e->style.lineWidth = 0.0;
        // 相别色（Ua、Ia 黄，Ub 绿，Uc 红，线电压按头一个相），其他量测白（sld-style 第 7 节）。
        e->style.textColor = measureTextColor(pointName);
        b->bind(key, PointTableKind::RtAnalog, first + i, pointName, host->equipId);
    }
}

/* 主接线图上的站控元素（sld-style 第 2、7、8、9 节）：
 *  - 顶部居中标题条「示例光伏电站」，右侧「全站监视总览」跳转按钮（画面 2）；左上角全站事故总信号灯；
 *  - 110 kV 线路名，线路 PT 的 Ua/Ub/Uc/Uab，844 的 Ia/P/Q/COS，#1 主变的油温、绕温和主变档位图元，
 *    501 的 Ia/P/Q/COS，都排在 110 kV 链右侧一列；
 *  - 35 kV 母线下方各间隔（503～511、#1 SVG、#1 接地站用变）的 Ia/P/Q/COS 对齐间隔中线，
 *    35 kV 母线 PT 的 Ua/Ub/Uc/Uab/Fr 在它下面。 */
void placeStationDisplays(SampleBuilder *b)
{
    CanvasElement *title = b->shape(QStringLiteral("TITLE"), "text", canvasTr("示例光伏电站"), 760.0,
                                    6.0, 400.0, 40.0);
    title->style.fontPointSize = 20;
    title->style.bold = true;
    title->style.textAlign = int(Qt::AlignCenter);
    CanvasElement *jump = b->shape(QStringLiteral("JUMP_OVERVIEW"), "button", canvasTr("全站监视总览"),
                                   1720.0, 10.0, 168.0, 32.0);
    jump->style.linkType = 1;
    jump->style.targetPicId = MockCanvasData::kOverviewPictureId;
    jump->style.fontPointSize = 12;
    b->place(QStringLiteral("ACCIDENT"), sym::SymbolKindSignalLamp, canvasTr("全站事故总"), 0);
    CanvasElement *lamp = b->element(QStringLiteral("ACCIDENT"));
    lamp->x = 32.0;
    lamp->y = 10.0;
    b->bind(QStringLiteral("ACCIDENT"), PointTableKind::RtDigital, 1, canvasTr("全站事故总"), 0);
    CanvasElement *line = b->shape(QStringLiteral("LINE110_NAME"), "text", canvasTr("110kV 光伏送出线"),
                                   882.0, 64.0, 160.0, 24.0);
    line->style.fontPointSize = 12;

    // 110 kV 链右侧一列（x 1150）：线路 PT、844、#1 主变；主变档位图元在它右边。501 在链右侧。
    placeMeasures(b, "PT110", 1150.0, 104.0);
    placeMeasures(b, "844", 1150.0, 212.0);
    placeMeasures(b, "MAIN1", 1150.0, 364.0, 0, 3);
    b->place(QStringLiteral("TAP1"), sym::SymbolKindTapChanger, QString(), 0);
    CanvasElement *tap = b->element(QStringLiteral("TAP1"));
    tap->x = 1300.0;
    tap->y = 352.0;
    tap->fullScale = 17.0;
    tap->style.valueFormat = QStringLiteral("##");
    const SampleDevice *xfmr = findDevice(QStringLiteral("MAIN1"));
    b->bind(QStringLiteral("TAP1"), PointTableKind::RtAnalog, firstYcOf("MAIN1") + 3,
            canvasTr("#1 主变 档位"), xfmr != 0 ? xfmr->equipId : 0);
    placeMeasures(b, "501", 940.0, 440.0);

    // 母线下方各间隔：对齐间隔中线，排在馈线名称（或本体）下面。
    static const char *const collectors[] = {"503", "505", "507", "509", "511"};
    for (int i = 0; i < 5; ++i) {
        placeMeasures(b, collectors[i], sampleBayCenterX(i) - kMeasureWidth / 2.0, 816.0);
    }
    // #1 SVG 的链最长，量测放在本体左边空着的地方。
    placeMeasures(b, "SVG1", sampleBayCenterX(5) - 140.0, 840.0);
    // 母线 PT 的五项从 PT 中线起往右写，和左边 51330 的编号隔开。
    placeMeasures(b, "PT35", sampleBayCenterX(6), 716.0);
    placeMeasures(b, "TR1", sampleBayCenterX(7) - kMeasureWidth / 2.0, 856.0);
}

/* 总览画面的一张信号表格：rows 是 (信号号, 名称, 单位)。 */
void fillTable(CanvasElement *e, qint64 graId, const QList<TableRow> &rows)
{
    e->table = defaultTableStyle(graId);
    e->table.rowCount = rows.size();
    e->table.rows = rows;
    e->table.fontPixelSize = 14;
}

TableRow tableRow(qint64 signalId, const QString &name, const QString &unit = QString())
{
    TableRow row;
    row.signalId = signalId;
    row.name = name;
    row.unit = unit;
    return row;
}

/* 总览画面的一张单元：图元摆在 (x, y) 起、w × h 的框里，名称写在框的左上方（不写在右边，免得
 * 压到右边相邻的元件），返回它。图元按缺省尺寸的中心缩放（element_geometry.cpp），存的 x、y 是
 * 缺省尺寸框的左上角，所以要从画面上的框倒推；表格和曲线按画面宽高画，不缩放，两者相同。 */
CanvasElement *placeAt(SampleBuilder *b, const QString &key, sym::SymbolKind kind,
                       const QString &label, qreal x, qreal y, qreal w, qreal h)
{
    b->place(key, kind, label, 0);
    CanvasElement *e = b->element(key);
    const bool framed = kind == sym::SymbolKindTelemetryTable ||
                        kind == sym::SymbolKindDigitalTable || kind == sym::SymbolKindHistCurve;
    const QSizeF base = framed ? QSizeF(w, h) : sym::SymbolKindTable::info(kind).size;
    const qreal shiftX = (w - base.width()) / 2.0;
    const qreal shiftY = (h - base.height()) / 2.0;
    e->x = x + shiftX;
    e->y = y + shiftY;
    e->width = w;
    e->height = h;
    e->nameLabel.placed = true;
    e->nameLabel.dx = -shiftX;
    e->nameLabel.dy = -shiftY - 30.0;
    return e;
}

void fillOverview(SampleBuilder *b)
{
    CanvasElement *title = b->shape(QStringLiteral("TITLE"), "text", canvasTr("全站运行监视总览"),
                                    660.0, 6.0, 600.0, 40.0);
    title->style.fontPointSize = 20;
    title->style.bold = true;
    title->style.textAlign = int(Qt::AlignCenter);
    CanvasElement *back = b->shape(QStringLiteral("JUMP_MAIN"), "button", canvasTr("返回主接线图"),
                                   1720.0, 10.0, 168.0, 32.0);
    back->style.linkType = 1;
    back->style.targetPicId = MockCanvasData::kMainPictureId;
    back->style.fontPointSize = 12;

    // 左：主要运行遥测（24 高一行）。信号号见 sampleAnalogRows 的次序。
    QList<TableRow> analog;
    analog << tableRow(firstYcOf("PT110") + 3, canvasTr("110kV 线路 Uab"), QStringLiteral("kV"))
           << tableRow(firstYcOf("844") + 0, canvasTr("844 Ia"), QStringLiteral("A"))
           << tableRow(firstYcOf("844") + 1, canvasTr("844 P"), QStringLiteral("MW"))
           << tableRow(firstYcOf("844") + 2, canvasTr("844 Q"), QStringLiteral("Mvar"))
           << tableRow(firstYcOf("844") + 3, canvasTr("844 COS"))
           << tableRow(firstYcOf("MAIN1") + 0, canvasTr("#1 主变 油温1"), canvasTr("℃"))
           << tableRow(firstYcOf("MAIN1") + 2, canvasTr("#1 主变 绕温"), canvasTr("℃"))
           << tableRow(firstYcOf("MAIN1") + 3, canvasTr("#1 主变 档位"))
           << tableRow(firstYcOf("PT35") + 3, canvasTr("35kV I 母 Uab"), QStringLiteral("kV"))
           << tableRow(firstYcOf("PT35") + 4, canvasTr("35kV I 母 Fr"), QStringLiteral("Hz"))
           << tableRow(firstYcOf("501") + 1, canvasTr("501 P"), QStringLiteral("MW"));
    static const char *const collectors[] = {"503", "505", "507", "509", "511"};
    for (int i = 0; i < 5; ++i) {
        analog << tableRow(firstYcOf(collectors[i]) + 1,
                           canvasTr("#%1 光伏集电线 P").arg(i + 1), QStringLiteral("MW"));
    }
    analog << tableRow(firstYcOf("SVG1") + 2, canvasTr("#1 SVG Q"), QStringLiteral("Mvar"))
           << tableRow(firstYcOf("TR1") + 1, canvasTr("#1 接地站用变 P"), QStringLiteral("MW"));
    CanvasElement *analogTable =
        placeAt(b, QStringLiteral("TABLE_YC"), sym::SymbolKindTelemetryTable,
                canvasTr("主要运行遥测"), 40.0, 72.0, 440.0, 24.0 * (analog.size() + 1));
    fillTable(analogTable, sym::SymbolKindTelemetryTable, analog);

    // 中：关键开关位置与全站事故总。遥信号见 sampleDigitalRows 的次序。
    QList<TableRow> digital;
    digital << tableRow(1, canvasTr("全站事故总")) << tableRow(3, canvasTr("8442 位置"))
            << tableRow(4, canvasTr("844 位置")) << tableRow(6, canvasTr("8441 位置"))
            << tableRow(9, canvasTr("501 位置")) << tableRow(10, canvasTr("503 位置"))
            << tableRow(12, canvasTr("505 位置")) << tableRow(14, canvasTr("507 位置"))
            << tableRow(16, canvasTr("509 位置")) << tableRow(18, canvasTr("511 位置"))
            << tableRow(20, canvasTr("513 位置")) << tableRow(26, canvasTr("515 位置"))
            << tableRow(28, canvasTr("5150 检修挂牌"));
    CanvasElement *digitalTable =
        placeAt(b, QStringLiteral("TABLE_YX"), sym::SymbolKindDigitalTable,
                canvasTr("关键开关位置"), 520.0, 72.0, 360.0, 24.0 * (digital.size() + 1));
    fillTable(digitalTable, sym::SymbolKindDigitalTable, digital);

    // 右：光伏出力（844 P，量程 50 MW）、潮流方向、主变档位、35 kV 母线电压表盘。
    const SampleDevice *breaker = findDevice(QStringLiteral("844"));
    const qint64 breakerEquip = breaker != 0 ? breaker->equipId : 0;
    CanvasElement *pv = placeAt(b, QStringLiteral("PV_OUT"), sym::SymbolKindPvOutput,
                                canvasTr("全站光伏出力"), 940.0, 100.0, 320.0, 200.0);
    pv->fullScale = 50.0;
    pv->style.valueFormat = QStringLiteral("##.##");
    b->bind(QStringLiteral("PV_OUT"), PointTableKind::RtAnalog, firstYcOf("844") + 1,
            canvasTr("844 P"), breakerEquip);
    CanvasElement *flow = placeAt(b, QStringLiteral("FLOW"), sym::SymbolKindPowerFlow,
                                  canvasTr("844 送出潮流"), 940.0, 360.0, 224.0, 84.0);
    flow->fullScale = 50.0;
    flow->style.valueFormat = QStringLiteral("##.##");
    b->bind(QStringLiteral("FLOW"), PointTableKind::RtAnalog, firstYcOf("844") + 1,
            canvasTr("844 P"), breakerEquip);
    const SampleDevice *xfmr = findDevice(QStringLiteral("MAIN1"));
    CanvasElement *tap = placeAt(b, QStringLiteral("TAP"), sym::SymbolKindTapChanger,
                                 canvasTr("#1 主变档位"), 1320.0, 100.0, 224.0, 168.0);
    tap->fullScale = 17.0;
    tap->style.valueFormat = QStringLiteral("##");
    b->bind(QStringLiteral("TAP"), PointTableKind::RtAnalog, firstYcOf("MAIN1") + 3,
            canvasTr("#1 主变 档位"), xfmr != 0 ? xfmr->equipId : 0);
    const SampleDevice *pt = findDevice(QStringLiteral("PT35"));
    CanvasElement *dial = placeAt(b, QStringLiteral("DIAL"), sym::SymbolKindDialGauge,
                                  canvasTr("35kV I 母 Uab"), 1620.0, 100.0, 220.0, 220.0);
    dial->fullScale = 40.0;
    dial->style.valueFormat = QStringLiteral("##.##");
    b->bind(QStringLiteral("DIAL"), PointTableKind::RtAnalog, firstYcOf("PT35") + 3,
            canvasTr("35kV 母线 PT Uab"), pt != 0 ? pt->equipId : 0);

    // 下：历史曲线（844 P、503 P、35 kV Uab），日曲线 0～24 时。
    CanvasElement *curve = placeAt(b, QStringLiteral("CURVE"), sym::SymbolKindHistCurve,
                                   canvasTr("今日出力与母线电压"), 940.0, 470.0, 940.0, 480.0);
    ChartStyle style = defaultChartStyle(sym::SymbolKindHistCurve);
    style.title = canvasTr("今日出力与母线电压");
    style.yMin = 0.0;
    style.yMax = 60.0;
    style.yTick = 10.0;
    resizeCurves(&style, 3);
    const qint64 ids[] = {firstYcOf("844") + 1, firstYcOf("503") + 1, firstYcOf("PT35") + 3};
    const QString names[] = {canvasTr("844 P"), canvasTr("503 P"), canvasTr("35kV Uab")};
    for (int i = 0; i < 3; ++i) {
        style.curves[i].signalId = ids[i];
        style.curves[i].signalName = names[i];
        style.curves[i].name = names[i];
    }
    // 曲线自己有标题，名称不再另写。
    curve->nameLabel.hidden = true;
    curve->chart.kind = ChartElementKind::HistoryCurve;
    curve->chart.analogSignalId = ids[0];
    curve->chart.style = style;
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
    pic.picId = MockCanvasData::kMainPictureId;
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

    // 站控画面的元素（sld-style 第 2、7、8 节）：标题条、跳到总览的按钮、全站事故总灯、各处的量测显示。
    placeStationDisplays(&b);

    pic.qtContent = data.toQtContent();

    QString error;
    document->loadFromRecords(pic, scene, engineer, &error);
}

QString MockCanvasData::overviewPictureFileName()
{
    return QString::fromLatin1("pv_station_overview.wir");
}

void MockCanvasData::fillSampleOverviewDocument(CanvasDocument *document)
{
    if (document == 0) {
        return;
    }
    PicFileInfo pic;
    pic.picId = kOverviewPictureId;
    pic.picFileName = overviewPictureFileName();
    pic.picVersionInfo = QString::fromLatin1("v1");
    pic.lastSaveTime = QDateTime::currentDateTimeUtc();
    pic.siteId = kSiteId;
    pic.picType = 1;

    SceneFileInfo scene;
    scene.picId = pic.picId;
    scene.picName = canvasTr("全站运行监视总览（示例数据，不对应任何现场站）");
    scene.remark = canvasTr("示例数据，不对应任何现场站");
    scene.fileId = 2;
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
    fillOverview(&b);
    data.props().width = 1920.0;
    data.props().height = 1000.0;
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
