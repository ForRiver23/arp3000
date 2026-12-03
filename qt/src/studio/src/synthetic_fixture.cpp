#include "synthetic_fixture.h"

#include "arp/db/database.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "studio_ui.h"

#include <QHash>
#include <QSet>

#include <initializer_list>
#include <utility>

namespace arp {
namespace studio {

namespace {

typedef std::pair<const char *, QString> Cell;

QString n(int value) {
    return QString::number(value);
}

QString num(double value) {
    return QString::number(value, 'g', 10);
}

/* 按列名填一行并放进缓存。列名不在结构里时报错，免得夹具和 oracle_structure.sql 走样。 */
bool put(StudioStore *store, const char *table, std::initializer_list<Cell> cells, QString *error) {
    const QString name = QLatin1String(table);
    const TableDef *def = findTable(name);
    if (def == nullptr) {
        *error = StudioUi::tr("示例数据与库结构不一致：表 %1 不存在").arg(name);
        return false;
    }
    RecordRow row = store->blankRow(name);
    for (std::initializer_list<Cell>::const_iterator it = cells.begin(); it != cells.end(); ++it) {
        const int column = def->indexOf(QLatin1String(it->first));
        if (column < 0) {
            *error = StudioUi::tr("示例数据与库结构不一致：%1 的列 %2 不存在")
                         .arg(name, QLatin1String(it->first));
            return false;
        }
        row[column] = it->second;
    }
    return store->appendFixture(name, row, error);
}

RecordRow modelPoint(const TableDef &def, std::initializer_list<Cell> cells) {
    RecordRow row(def.columns.size());
    for (std::initializer_list<Cell>::const_iterator it = cells.begin(); it != cells.end(); ++it) {
        const int column = def.indexOf(QLatin1String(it->first));
        if (column >= 0) {
            row[column] = it->second;
        }
    }
    return row;
}

/*
 * 示例光伏电站：与图形组态的合成主接线图同一套编号，属性窗里按点查得到厂站、间隔、设备和装置。
 * 110 kV 出线经 #1 主变接 35 kV 母线，母线下是 #1～#5 光伏集电线、#1 SVG、母线 PT 和站用变。
 * SITEID 为 1；一个间隔一台测控装置，UNITID 与 BAYID 同号；各点表的信号号从 1 连续编号，
 * POINTID 与信号号同值。设备、间隔、量测的顺序决定信号号，改动时要与主接线图样例一起改，
 * arp_studio --check-db 会逐点核对两边一致。名称都是合成的，不对应任何现场站。
 */

/* 设备类型：STDEQUIPTYPE.EQUIPTYPEID 取这里的值。 */
enum SampleKind {
    KindBreaker = 1,
    KindDisconnector = 2,
    KindEarthing = 3,
    KindArrester = 4,
    KindVoltageTransformer = 5,
    KindMainTransformer = 6,
    KindSvg = 7,
    KindStationTransformer = 8
};

const char *const kKindNames[] = {
    QT_TRANSLATE_NOOP("StudioUi", "断路器"),       QT_TRANSLATE_NOOP("StudioUi", "隔离开关"),
    QT_TRANSLATE_NOOP("StudioUi", "接地刀闸"),     QT_TRANSLATE_NOOP("StudioUi", "避雷器"),
    QT_TRANSLATE_NOOP("StudioUi", "电压互感器"),   QT_TRANSLATE_NOOP("StudioUi", "有载调压变压器"),
    QT_TRANSLATE_NOOP("StudioUi", "SVG"),          QT_TRANSLATE_NOOP("StudioUi", "站用变")};

/* 间隔 1～11，BAYID 是下标加一。 */
const char *const kBayNames[] = {
    QT_TRANSLATE_NOOP("StudioUi", "110kV 出线"),      QT_TRANSLATE_NOOP("StudioUi", "#1 主变"),
    QT_TRANSLATE_NOOP("StudioUi", "501 进线"),        QT_TRANSLATE_NOOP("StudioUi", "#1 光伏集电线"),
    QT_TRANSLATE_NOOP("StudioUi", "#2 光伏集电线"),   QT_TRANSLATE_NOOP("StudioUi", "#3 光伏集电线"),
    QT_TRANSLATE_NOOP("StudioUi", "#4 光伏集电线"),   QT_TRANSLATE_NOOP("StudioUi", "#5 光伏集电线"),
    QT_TRANSLATE_NOOP("StudioUi", "#1 SVG"),          QT_TRANSLATE_NOOP("StudioUi", "35kV 母线 PT"),
    QT_TRANSLATE_NOOP("StudioUi", "#1 接地站用变")};
const int kBayCount = int(sizeof(kBayNames) / sizeof(kBayNames[0]));

/* 第 8 间隔的装置通讯中断：该间隔的点品质无效（STATUS 带无效位 0x80，取值同
 * scada/include/arp/scada/quality.h 的 Invalid；1 是溢出位，不表示中断），装置离线。 */
const int kOfflineBay = 8;
// 前置机的逻辑节点：两台示例前置（主备）共用，板卡、端口、装置、点、调度与主机转发都挂在它下面。
const int kFrontAlias = 10;
const int kQualityInvalid = 0x80;

/* 位置遥信的取值（REALVALUE）：1 分，2 合，3 不定；没有位置的设备为 0。 */
const int kPosNone = 0;
const int kPosOpen = 1;
const int kPosClosed = 2;
const int kPosIndeterminate = 3;

/* 有编号的设备用编号作显示名，没有编号的用名称。 */
struct SampleDevice {
    const char *code;
    const char *name;
    int kind;
    int bayId;
    int position;
    bool control;
    bool maintenance;
};

/* EQUIPID 是下标加一。 */
const SampleDevice kDevices[] = {
    {"", QT_TRANSLATE_NOOP("StudioUi", "线路 PT"), KindVoltageTransformer, 1, kPosNone, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "线路侧避雷器"), KindArrester, 1, kPosNone, false, false},
    {"8440", "", KindEarthing, 1, kPosOpen, false, false},
    {"8442", "", KindDisconnector, 1, kPosClosed, false, false},
    {"844", "", KindBreaker, 1, kPosClosed, true, false},
    {"84420", "", KindEarthing, 1, kPosOpen, false, false},
    {"8441", "", KindDisconnector, 1, kPosClosed, false, false},
    {"84410", "", KindEarthing, 1, kPosOpen, false, false},
    {"84400", "", KindEarthing, 1, kPosOpen, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "#1 主变"), KindMainTransformer, 2, kPosNone, false, false},
    {"501", "", KindBreaker, 3, kPosClosed, true, false},
    {"503", "", KindBreaker, 4, kPosClosed, true, false},
    {"5030", "", KindEarthing, 4, kPosOpen, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "#1 光伏集电线避雷器"), KindArrester, 4, kPosNone, false, false},
    {"505", "", KindBreaker, 5, kPosClosed, true, false},
    {"5050", "", KindEarthing, 5, kPosOpen, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "#2 光伏集电线避雷器"), KindArrester, 5, kPosNone, false, false},
    {"507", "", KindBreaker, 6, kPosClosed, true, false},
    {"5070", "", KindEarthing, 6, kPosOpen, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "#3 光伏集电线避雷器"), KindArrester, 6, kPosNone, false, false},
    {"509", "", KindBreaker, 7, kPosClosed, true, false},
    {"5090", "", KindEarthing, 7, kPosOpen, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "#4 光伏集电线避雷器"), KindArrester, 7, kPosNone, false, false},
    {"511", "", KindBreaker, 8, kPosClosed, true, false},
    {"5110", "", KindEarthing, 8, kPosOpen, false, false},
    {"513", "", KindBreaker, 9, kPosClosed, true, false},
    {"5130", "", KindDisconnector, 9, kPosClosed, false, false},
    {"5133", "", KindDisconnector, 9, kPosIndeterminate, false, false},
    {"51330", "", KindEarthing, 9, kPosOpen, false, false},
    {"5135", "", KindBreaker, 9, kPosClosed, true, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "#1 SVG"), KindSvg, 9, kPosNone, false, false},
    {"5003", "", KindDisconnector, 10, kPosClosed, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "35kV 母线 PT"), KindVoltageTransformer, 10, kPosNone, false, false},
    {"", QT_TRANSLATE_NOOP("StudioUi", "35kV 母线避雷器"), KindArrester, 10, kPosNone, false, false},
    {"515", "", KindBreaker, 11, kPosOpen, true, false},
    {"5150", "", KindEarthing, 11, kPosClosed, false, true},
    {"", QT_TRANSLATE_NOOP("StudioUi", "#1 接地站用变"), KindStationTransformer, 11, kPosNone, false, false},
};
const int kDeviceCount = int(sizeof(kDevices) / sizeof(kDevices[0]));

/* 量测名称：中文的走翻译，Ua、Ia 之类的代号原样。 */
const char *const kMainMeasures[] = {QT_TRANSLATE_NOOP("StudioUi", "油面温度 1"),
                                     QT_TRANSLATE_NOOP("StudioUi", "油面温度 2"),
                                     QT_TRANSLATE_NOOP("StudioUi", "绕组温度"), QT_TRANSLATE_NOOP("StudioUi", "档位")};
const char *const kLineVoltages[] = {"Ua", "Ub", "Uc", "Uab"};
const char *const kBusVoltages[] = {"Ua", "Ub", "Uc", "Uab", "Fr"};
const char *const kBayPower[] = {"Ia", "P", "Q", "COS"};

/* 量纲（STDVALUNIT），VALUNITID 是下标加一。遥测的 SIGUNITNAMEID 按量测名称取（unitIdOf），
 * 遥脉取 7（MWh），8～11 供第 3 张画面新能源与气象点使用；画面与报表组态拖入信号时自动带出单位。 */
const char *const kUnitNames[] = {"kV", "A", "MW", "Mvar", "Hz", "℃", "MWh", "W/m²", "m/s", "%",
                                  "°"};
const int kUnitCount = int(sizeof(kUnitNames) / sizeof(kUnitNames[0]));
const int kUnitIdEnergyMwh = 7;

/* 量测名称对应的量纲号；档位、功率因数没有单位，返回 0（SIGUNITNAMEID 非空，0 不对应量纲）。 */
int unitIdOf(const char *item) {
    const QString name = QString::fromUtf8(item);
    if (name.startsWith(QLatin1Char('U'))) {
        return 1;
    }
    if (name == QLatin1String("Ia")) {
        return 2;
    }
    if (name == QLatin1String("P")) {
        return 3;
    }
    if (name == QLatin1String("Q")) {
        return 4;
    }
    if (name == QLatin1String("Fr")) {
        return 5;
    }
    return name.contains(QStringLiteral("温度")) ? 6 : 0;
}

/* 量测挂在哪台设备上（EQUIPID），按这个顺序编遥测号。 */
struct SampleMeasureGroup {
    int equipId;
    const char *const *items;
    int count;
};

const SampleMeasureGroup kMeasureGroups[] = {
    {10, kMainMeasures, 4}, {1, kLineVoltages, 4}, {5, kBayPower, 4},  {33, kBusVoltages, 5},
    {12, kBayPower, 4},     {15, kBayPower, 4},    {18, kBayPower, 4}, {21, kBayPower, 4},
    {24, kBayPower, 4},     {11, kBayPower, 4},    {31, kBayPower, 4}, {37, kBayPower, 4}};
const int kMeasureGroupCount = int(sizeof(kMeasureGroups) / sizeof(kMeasureGroups[0]));

/* 844 断路器（遥脉和顺控操作票都挂在它上面）与 #1 主变（遥设）的 EQUIPID。 */
const int kBreaker844 = 5;
const int kMainTransformer = 10;

QString deviceLabel(const SampleDevice &device) {
    return device.code[0] != '\0' ? QLatin1String(device.code) : StudioUi::tr(device.name);
}

QString equipName(const SampleDevice &device) {
    if (device.code[0] == '\0') {
        return StudioUi::tr(device.name);
    }
    return StudioUi::tr("%1 %2").arg(QLatin1String(device.code), StudioUi::tr(kKindNames[device.kind - 1]));
}

QString statusOf(const SampleDevice &device) {
    return n(device.bayId == kOfflineBay ? kQualityInvalid : 0);
}

int voltageIdOfDevice(const SampleDevice &device) {
    return (device.bayId == 1 || device.bayId == 2) ? 1 : 2;
}

QString wfEquipSnOf(const SampleDevice &device) {
    if (device.code[0] == '\0') {
        return QString();
    }
    const QString code = QLatin1String(device.code);
    if (device.kind == KindBreaker) {
        return QStringLiteral("QF") + code;
    }
    if (device.kind == KindDisconnector) {
        return QStringLiteral("QS") + code;
    }
    if (device.kind == KindEarthing) {
        return QStringLiteral("QE") + code;
    }
    return code;
}

/* 与 fillDigitals() 严格一致：计算设备下标 index 对应的位置遥信 YXSIGNALID；无位置时返回 -1。 */
int positionYxIdOf(int deviceIndex) {
    int yxId = 1;  // 1 为全站事故总
    for (int i = 0; i < kDeviceCount; ++i) {
        int posId = -1;
        if (kDevices[i].position != kPosNone) {
            posId = ++yxId;
        }
        if (kDevices[i].maintenance) {
            ++yxId;
        }
        if (i == deviceIndex) {
            return posId;
        }
    }
    return -1;
}

/* 与 fillControls() 严格一致：计算设备下标 index 对应的遥控 CTRLSIGNALID；无遥控时返回 0。 */
int controlIdOf(int deviceIndex) {
    int ykId = 0;
    for (int i = 0; i < kDeviceCount; ++i) {
        if (kDevices[i].control) {
            ++ykId;
            if (i == deviceIndex) {
                return ykId;
            }
        }
    }
    return 0;
}

/* 遥测初始值与越限参数（严格满足 上上限 > 上限 > 下限 > 下下限 且死区不重叠）。 */
struct AnalogSpec {
    double value;
    int alarmMask;
    double hiTop;
    double top;
    double bottom;
    double lowBottom;
    double deadband;
    double maxScale;
};

/* 第 3 张画面「新能源与站控监视」使用的站级遥测点（50..55，与 MockCanvasData::fillMonitorPointTables 一致）。 */
struct MonitorAnalogDef {
    const char *name;
    int unitId;
    AnalogSpec spec;
};

const MonitorAnalogDef kMonitorAnalogs[] = {
    {"#1 储能 SOC", 10, {65.0, 0x0F, 95.0, 90.0, 20.0, 10.0, 1.0, 100.0}},
    {"#1 储能 充放电功率", 3, {-0.8, 0x0F, 9.0, 8.0, -8.0, -9.0, 0.2, 10.0}},
    {"#1 风机 有功", 3, {1.8, 0x0F, 3.2, 3.0, -0.1, -0.5, 0.1, 3.0}},
    {"测风塔 风向", 11, {225.0, 0x00, 365.0, 361.0, -1.0, -5.0, 1.0, 360.0}},
    {"测风塔 风速", 9, {5.6, 0x05, 25.0, 20.0, -0.5, -1.5, 0.2, 30.0}},
    {"光伏区 辐照度", 8, {820.0, 0x05, 1350.0, 1250.0, -5.0, -15.0, 5.0, 1200.0}},
};
const int kMonitorAnalogCount = int(sizeof(kMonitorAnalogs) / sizeof(kMonitorAnalogs[0]));
const int kBaseAnalogCount = 49;

/* 第 3 张画面「新能源与站控监视」使用的站级遥信点（29..45，与 MockCanvasData::fillMonitorPointTables 一致）。 */
struct MonitorDigitalDef {
    const char *name;
    int value;
    int alarmType;
    const char *openMsg;
    const char *closeMsg;
};

const MonitorDigitalDef kMonitorDigitals[] = {
    {"远方/就地", 1, 1, "就地", "远方"},
    {"五防闭锁", 1, 1, "解锁", "闭锁"},
    {"AVC 投入", 1, 1, "退出", "投入"},
    {"#1 主变 差动保护软压板", 1, 1, "退出", "投入"},
    {"844 重合闸软压板", 0, 1, "退出", "投入"},
    {"#1 主变 跳闸出口硬压板", 1, 1, "退出", "投入"},
    {"844 跳闸出口硬压板", 1, 1, "退出", "投入"},
    {"#1 监控主机 A网", 1, 1, "中断", "正常"},
    {"#1 监控主机 B网", 1, 1, "中断", "正常"},
    {"站控层交换机 A网", 1, 1, "中断", "正常"},
    {"站控层交换机 B网", 0, 1, "中断", "正常"},
    {"844 测控装置 A网", 1, 1, "中断", "正常"},
    {"844 测控装置 B网", 1, 1, "中断", "正常"},
    {"#1 主变 轻瓦斯告警", 0, 1, "复归", "动作"},
    {"#1 主变 油温高告警", 0, 1, "复归", "动作"},
    {"35kV I 母 接地告警", 1, 1, "复归", "动作"},
    {"844 保护动作", 0, 0, "复归", "动作"},
};
const int kMonitorDigitalCount = int(sizeof(kMonitorDigitals) / sizeof(kMonitorDigitals[0]));
const int kBaseDigitalCount = 28;

AnalogSpec analogSpecFor(const SampleDevice &device, const char *item) {
    const QString name = QString::fromUtf8(item);
    const bool is110 = device.bayId == 1 || device.bayId == 2;
    const bool offline = device.bayId == kOfflineBay;
    AnalogSpec s = {0.0, 0x0F, 120.0, 100.0, -10.0, -20.0, 0.5, 120.0};
    if (name == QLatin1String("Ua") || name == QLatin1String("Ub") || name == QLatin1String("Uc")) {
        if (is110) {
            s = AnalogSpec{64.1, 0x0F, 70.0, 67.5, 59.5, 57.0, 0.5, 80.0};
        } else {
            s = AnalogSpec{20.4, 0x0F, 22.5, 21.6, 18.8, 17.8, 0.2, 25.0};
        }
    } else if (name == QLatin1String("Uab")) {
        if (is110) {
            s = AnalogSpec{111.0, 0x0F, 121.0, 117.0, 103.0, 99.0, 1.0, 130.0};
        } else {
            s = AnalogSpec{35.3, 0x0F, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0};
        }
    } else if (name == QLatin1String("Fr")) {
        s = AnalogSpec{50.01, 0x0F, 50.5, 50.2, 49.8, 49.5, 0.02, 55.0};
    } else if (name.contains(QStringLiteral("油面温度"))) {
        s = AnalogSpec{name.endsWith(QLatin1Char('2')) ? 55.8 : 54.2, 0x0F, 85.0, 75.0, 5.0, -5.0,
                       1.0, 120.0};
    } else if (name.contains(QStringLiteral("绕组温度"))) {
        s = AnalogSpec{62.5, 0x0F, 95.0, 85.0, 5.0, -5.0, 1.0, 130.0};
    } else if (name.contains(QStringLiteral("档位"))) {
        s = AnalogSpec{9.0, 0x03, 19.0, 17.0, 1.0, 0.0, 0.0, 17.0};
    } else if (name == QLatin1String("Ia")) {
        if (device.bayId == 1 || device.bayId == 3) {
            s = AnalogSpec{182.5, 0x05, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0};
        } else if (device.bayId == 9) {
            s = AnalogSpec{74.2, 0x05, 220.0, 180.0, 0.0, -5.0, 1.0, 250.0};
        } else if (device.bayId == 11) {
            s = AnalogSpec{18.2, 0x05, 60.0, 48.0, 0.0, -2.0, 0.5, 80.0};
        } else {
            const double feederIa = 118.0 + (device.bayId - 4) * 6.5;
            s = AnalogSpec{feederIa, 0x05, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0};
        }
    } else if (name == QLatin1String("P")) {
        if (device.bayId == 1 || device.bayId == 3) {
            s = AnalogSpec{34.8, 0x0F, 55.0, 48.0, -2.0, -5.0, 0.5, 60.0};
        } else if (device.bayId == 9) {
            s = AnalogSpec{0.12, 0x0F, 5.0, 3.0, -3.0, -5.0, 0.1, 10.0};
        } else if (device.bayId == 11) {
            s = AnalogSpec{0.32, 0x0F, 1.2, 0.9, -0.2, -0.5, 0.05, 1.5};
        } else {
            const double feederP = 7.4 + (device.bayId - 4) * 0.45;
            s = AnalogSpec{feederP, 0x0F, 14.0, 12.0, -1.0, -2.0, 0.2, 15.0};
        }
    } else if (name == QLatin1String("Q")) {
        if (device.bayId == 9) {
            s = AnalogSpec{4.5, 0x0F, 12.0, 10.0, -10.0, -12.0, 0.2, 15.0};
        } else if (device.bayId == 1 || device.bayId == 3) {
            s = AnalogSpec{2.1, 0x0F, 20.0, 15.0, -15.0, -20.0, 0.2, 25.0};
        } else {
            s = AnalogSpec{0.35, 0x0F, 5.0, 3.5, -3.5, -5.0, 0.1, 6.0};
        }
    } else if (name == QLatin1String("COS")) {
        s = AnalogSpec{0.992, 0x02, 1.0, 0.999, 0.9, 0.85, 0.01, 1.0};
    }
    if (offline) {
        s.value = 0.0;
    }
    return s;
}

/* 点表一行的公共列：厂站、间隔、设备、装置、模板、点号。 */
bool putPoint(StudioStore *store, const char *table, const char *idColumn, const char *nameColumn, int id,
              const QString &name, const SampleDevice *device, std::initializer_list<Cell> extra,
              QString *error) {
    const int equipId = device == nullptr ? 0 : int(device - kDevices) + 1;
    const int bayId = device == nullptr ? 0 : device->bayId;
    RecordRow row = store->blankRow(QLatin1String(table));
    const TableDef *def = findTable(QLatin1String(table));
    if (def == nullptr) {
        *error = StudioUi::tr("示例数据与库结构不一致：表 %1 不存在").arg(QLatin1String(table));
        return false;
    }
    const Cell common[] = {{idColumn, n(id)},       {nameColumn, name},
                           {"SITEID", n(1)},        {"BAYID", n(bayId)},
                           {"EQUIPID", n(equipId)}, {"UNITID", n(bayId)},
                           {"UNITMODELID", n(1)},   {"NODEALIAID", n(kFrontAlias)},
                           {"POINTID", n(id)}};
    for (const Cell &cell : common) {
        const int column = def->indexOf(QLatin1String(cell.first));
        if (column >= 0) {
            row[column] = cell.second;
        }
    }
    for (std::initializer_list<Cell>::const_iterator it = extra.begin(); it != extra.end(); ++it) {
        const int column = def->indexOf(QLatin1String(it->first));
        if (column < 0) {
            *error = StudioUi::tr("示例数据与库结构不一致：%1 的列 %2 不存在")
                         .arg(QLatin1String(table), QLatin1String(it->first));
            return false;
        }
        row[column] = it->second;
    }
    return store->appendFixture(QLatin1String(table), row, error);
}

struct StandardVoltage {
    int id;
    const char *name;
};

// 覆盖 GB/T 156、DL/T 1230 全部交直流标准电压等级及新能源逆变器/站用电常用电压；
// 1..4 保持既有编号不变，兼容已有示例库里的 CFGSITE.SITETYPE 与 CFGEQUIP.VOLTID。
const StandardVoltage kStandardVoltages[] = {
    {1, "110kV"},    {2, "35kV"},     {3, "10kV"},    {4, "0.4kV"},
    {5, "1000kV"},   {6, "±1100kV"},  {7, "±800kV"},  {8, "800kV"},
    {9, "750kV"},    {10, "±500kV"},  {11, "500kV"},  {12, "330kV"},
    {13, "220kV"},   {14, "66kV"},    {15, "60kV"},   {16, "20kV"},
    {17, "6kV"},     {18, "3kV"},     {19, "0.8kV"},  {20, "0.69kV"},
    {21, "0.22kV"},
};

bool fillStation(StudioStore *store, QString *error) {
    if (!put(store, "CFGSITE",
             {{"SITEID", n(1)}, {"SITENAME", StudioUi::tr("测试站")}, {"SITETYPE", n(1)}}, error)) {
        return false;
    }
    for (int i = 0; i < kBayCount; ++i) {
        const int bayId = i + 1;
        const int pt = (bayId == 1 || bayId == 2) ? 1100 : 350;
        const int ct = (bayId == 1 || bayId == 2) ? 300 : (bayId == 11 ? 50 : 200);
        if (!put(store, "CFGBAY",
                 {{"BAYID", n(bayId)},
                  {"BAYNAME", StudioUi::tr(kBayNames[i])},
                  {"SITEID", n(1)},
                  {"ABNORMALFLASHFLAG", n(0)},
                  {"PT", n(pt)},
                  {"CT", n(ct)}},
                 error)) {
            return false;
        }
    }
    for (size_t v = 0; v < sizeof(kStandardVoltages) / sizeof(kStandardVoltages[0]); ++v) {
        if (!put(store, "STDVOLTAGETYPE",
                 {{"VOLTAGEID", n(kStandardVoltages[v].id)},
                  {"VOLTAGENAME", QString::fromUtf8(kStandardVoltages[v].name)}},
                 error)) {
            return false;
        }
    }
    for (int kind = KindBreaker; kind <= KindStationTransformer; ++kind) {
        if (!put(store, "STDEQUIPTYPE",
                 {{"EQUIPTYPEID", n(kind)}, {"EQUIPTYPENAME", StudioUi::tr(kKindNames[kind - 1])}}, error)) {
            return false;
        }
    }
    QHash<int, int> seqInBay;
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &device = kDevices[i];
        const int seq = seqInBay.value(device.bayId, 0) + 1;
        seqInBay.insert(device.bayId, seq);
        const QString label = deviceLabel(device);
        if (!put(store, "CFGEQUIP",
                 {{"EQUIPID", n(i + 1)},
                  {"EQUIPNAME", equipName(device)},
                  {"BAYID", n(device.bayId)},
                  {"SEQINBAY", n(seq)},
                  {"EQUIPTYPE", n(device.kind)},
                  {"EQUIPMONLABEL", label},
                  {"EQUIPDISPLABEL", label},
                  {"VOLTID", n(voltageIdOfDevice(device))},
                  {"WFEQUIPSN", wfEquipSnOf(device)},
                  {"STATEYXID", n(positionYxIdOf(i))},
                  {"LINKUNITID", n(device.bayId)},
                  {"ABNORMALFLASHFLAG", n(0)}},
                 error)) {
            return false;
        }
    }
    return true;
}

/* 一个间隔一台测控装置。第 1 台走示例串口 COM1（IEC 103），其余走示例网口 ETH2（IEC 104）。 */
bool fillUnits(StudioStore *store, QString *error) {
    if (!put(store, "CFGUNITMODEL", {{"UNITMODELID", n(1)}, {"UNITMODELNAME", syntheticModelName()}}, error) ||
        !put(store, "CFGUNITMODEL",
             {{"UNITMODELID", n(2)}, {"UNITMODELNAME", StudioUi::tr("示例逆变器通讯管理机")}}, error) ||
        !put(store, "CFGUNITMODEL",
             {{"UNITMODELID", n(3)}, {"UNITMODELNAME", StudioUi::tr("示例关口电度表")}}, error)) {
        return false;
    }
    const TableDef &points = unitModelPointTable();
    QVector<RecordRow> rows;
    rows << modelPoint(points, {{"ID", n(1)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("Ia")}})
         << modelPoint(points, {{"ID", n(2)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("P")}})
         << modelPoint(points, {{"ID", n(3)}, {"YXTYPE", n(1)}})
         << modelPoint(points, {{"ID", n(4)}, {"YKTYPE", n(1)}});
    store->setFixtureModelPoints(syntheticModelName(), rows);

    QVector<RecordRow> invRows;
    invRows << modelPoint(points, {{"ID", n(1)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("Ia")}})
            << modelPoint(points, {{"ID", n(2)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("P")}})
            << modelPoint(points, {{"ID", n(3)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("Q")}})
            << modelPoint(points, {{"ID", n(4)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("COS")}})
            << modelPoint(points, {{"ID", n(5)}, {"YXTYPE", n(1)}})
            << modelPoint(points, {{"ID", n(6)}, {"YKTYPE", n(1)}});
    store->setFixtureModelPoints(StudioUi::tr("示例逆变器通讯管理机"), invRows);

    QVector<RecordRow> meterRows;
    meterRows << modelPoint(points, {{"ID", n(1)}, {"YMTYPE", n(1)}, {"YCPROPERTYNAME", StudioUi::tr("正向有功电度")}})
              << modelPoint(points, {{"ID", n(2)}, {"YMTYPE", n(1)}, {"YCPROPERTYNAME", StudioUi::tr("反向有功电度")}})
              << modelPoint(points, {{"ID", n(3)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("P")}});
    store->setFixtureModelPoints(StudioUi::tr("示例关口电度表"), meterRows);
    for (int i = 0; i < kBayCount; ++i) {
        const int bayId = i + 1;
        const bool isSerial = (bayId == 1);
        if (!put(store, "RTUNITINFO",
                 {{"UNITID", n(bayId)},
                  {"UNITNAME", StudioUi::tr("%1 测控").arg(StudioUi::tr(kBayNames[i]))},
                  {"SITEID", n(1)},
                  {"BAYID", n(bayId)},
                  {"UNITMODELID", n(1)},
                  {"NODEALIAID", n(kFrontAlias)},
                  {"SECTID", n(1)},
                  {"PORTLOGICID", n(isSerial ? 1 : 2)},
                  {"MAINPORTINSECTID", n(isSerial ? 1 : 2)},
                  {"PROTOCOL", n(isSerial ? 103 : 104)},
                  {"COMMADDR", n(bayId)},
                  {"UNITLOGICID", n(bayId)},
                  {"DOUBLENET", n(isSerial ? 0 : 1)},
                  {"PORTA", isSerial ? QString() : n(2404)},
                  {"ONLINESTATUS", n(bayId == kOfflineBay ? 0 : 1)}},
                 error)) {
            return false;
        }
    }
    return true;
}

bool putMonitorDigital(StudioStore *store, int yxId, const MonitorDigitalDef &def, QString *error) {
    return putPoint(store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", yxId,
                    StudioUi::tr(def.name), nullptr,
                    {{"REALVALUE", n(def.value)},
                     {"STATUS", n(0)},
                     {"POINTTYPE", n(0)},
                     {"PROPERTY", n(0x01)},
                     {"ALARMSIGNALTYPE", n(def.alarmType)},
                     {"ALARMFLAGOPEN", n(0x04)},
                     {"ALARMFLAGCLOSE", n(0x06)},
                     {"ALARMOPENMSG", StudioUi::tr(def.openMsg)},
                     {"ALARMCLOSEMSG", StudioUi::tr(def.closeMsg)},
                     {"SEQINNODE", n(yxId)}},
                    error);
}

bool putMonitorAnalog(StudioStore *store, int ycId, const MonitorAnalogDef &def, QString *error) {
    const AnalogSpec &spec = def.spec;
    return putPoint(store, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME", ycId,
                    StudioUi::tr(def.name), nullptr,
                    {{"REALVALUE", num(spec.value)},
                     {"STATUS", n(0)},
                     {"SIGUNITNAMEID", n(def.unitId)},
                     {"PROPERTY", n(0x11)},
                     {"ALARMAVAILBLE", n(spec.alarmMask)},
                     {"ALARMHITOP", num(spec.hiTop)},
                     {"ALARMHITOPDEATH", num(spec.deadband)},
                     {"ALARMTOP", num(spec.top)},
                     {"ALARMTOPDEATH", num(spec.deadband)},
                     {"ALARMBOTTOM", num(spec.bottom)},
                     {"ALARMBOTTOMDEATH", num(spec.deadband)},
                     {"ALARMLOWBOTTOM", num(spec.lowBottom)},
                     {"ALARMLOWBOTTOMDEATH", num(spec.deadband)},
                     {"YCMAXVALUE", num(spec.maxScale)},
                     {"SCOPE", num(spec.maxScale)},
                     {"PTORCT", n(1)},
                     {"TIMESPARA", n(1)},
                     {"ADDPARA", n(0)},
                     {"SCALE", n(0)},
                     {"STOREMODE", n(0)},
                     {"STOREPERIOD", n(0)},
                     {"SEQINNODE", n(ycId)}},
                    error);
}

/* 遥信：1 号是全站事故总（站级，不挂间隔），2..28 按设备顺序先位置、再检修挂牌，29..45 为画面 #3 站级点。 */
bool fillDigitals(StudioStore *store, QString *error) {
    if (!putPoint(store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", 1, StudioUi::tr("全站事故总"), nullptr,
                  {{"REALVALUE", n(0)},
                   {"STATUS", n(0)},
                   {"PROPERTY", n(0x01)},
                   {"ALARMSIGNALTYPE", n(0)},
                   {"ALARMFLAGOPEN", n(0x04)},
                   {"ALARMFLAGCLOSE", n(0x0E)},
                   {"ALARMOPENMSG", StudioUi::tr("复归")},
                   {"ALARMCLOSEMSG", StudioUi::tr("动作")},
                   {"SEQINNODE", n(1)}},
                  error)) {
        return false;
    }
    int yxId = 1;
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &device = kDevices[i];
        const QString label = deviceLabel(device);
        if (device.position != kPosNone) {
            ++yxId;
            const int ctrlId = controlIdOf(i);
            const int alarmType = (device.kind == KindBreaker) ? 0 : 1;
            // 单点遥信（POINTTYPE=0）：0 分、1 合，与实时库、sld_refresher、五防规则（yx(id)==0 为分）一致。
            const int realPos = (device.position == kPosClosed) ? 1 : 0;
            if (!putPoint(store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", yxId,
                          StudioUi::tr("%1 位置").arg(label), &device,
                          {{"REALVALUE", n(realPos)},
                           {"STATUS", statusOf(device)},
                           {"POINTTYPE", n(0)},
                           {"PROPERTY", n(0x03)},
                           {"LINKCTRLID", n(ctrlId)},
                           {"ALARMSIGNALTYPE", n(alarmType)},
                           {"ALARMFLAGOPEN", n(0x06)},
                           {"ALARMFLAGCLOSE", n(0x06)},
                           {"ALARMOPENMSG", StudioUi::tr("分闸")},
                           {"ALARMCLOSEMSG", StudioUi::tr("合闸")},
                           {"SEQINNODE", n(yxId)}},
                          error)) {
                return false;
            }
        }
        if (device.maintenance) {
            ++yxId;
            if (!putPoint(store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", yxId,
                          StudioUi::tr("%1 检修挂牌").arg(label), &device,
                          {{"REALVALUE", n(1)},
                           {"STATUS", n(0)},
                           {"PROPERTY", n(0x01)},
                           {"ALARMSIGNALTYPE", n(1)},
                           {"ALARMFLAGOPEN", n(0x04)},
                           {"ALARMFLAGCLOSE", n(0x06)},
                           {"ALARMOPENMSG", StudioUi::tr("复归")},
                           {"ALARMCLOSEMSG", StudioUi::tr("投入")},
                           {"SEQINNODE", n(yxId)}},
                          error)) {
                return false;
            }
        }
    }
    for (int i = 0; i < kMonitorDigitalCount; ++i) {
        ++yxId;
        if (!putMonitorDigital(store, yxId, kMonitorDigitals[i], error)) {
            return false;
        }
    }
    return true;
}

bool fillAnalogs(StudioStore *store, QString *error) {
    for (int u = 0; u < kUnitCount; ++u) {
        if (!put(store, "STDVALUNIT",
                 {{"VALUNITID", n(u + 1)}, {"VALUNITNAME", QString::fromUtf8(kUnitNames[u])}}, error)) {
            return false;
        }
    }
    int ycId = 0;
    for (int g = 0; g < kMeasureGroupCount; ++g) {
        const SampleMeasureGroup &group = kMeasureGroups[g];
        const SampleDevice &device = kDevices[group.equipId - 1];
        for (int i = 0; i < group.count; ++i) {
            ++ycId;
            const AnalogSpec spec = analogSpecFor(device, group.items[i]);
            if (!putPoint(store, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME", ycId,
                          StudioUi::tr("%1 %2").arg(deviceLabel(device), StudioUi::tr(group.items[i])), &device,
                          {{"REALVALUE", num(spec.value)},
                           {"STATUS", statusOf(device)},
                           {"SIGUNITNAMEID", n(unitIdOf(group.items[i]))},
                           {"PROPERTY", n(0x11)},
                           {"ALARMAVAILBLE", n(spec.alarmMask)},
                           {"ALARMHITOP", num(spec.hiTop)},
                           {"ALARMHITOPDEATH", num(spec.deadband)},
                           {"ALARMTOP", num(spec.top)},
                           {"ALARMTOPDEATH", num(spec.deadband)},
                           {"ALARMBOTTOM", num(spec.bottom)},
                           {"ALARMBOTTOMDEATH", num(spec.deadband)},
                           {"ALARMLOWBOTTOM", num(spec.lowBottom)},
                           {"ALARMLOWBOTTOMDEATH", num(spec.deadband)},
                           {"YCMAXVALUE", num(spec.maxScale)},
                           {"SCOPE", num(spec.maxScale)},
                           {"PTORCT", n(1)},
                           {"TIMESPARA", n(1)},
                           {"ADDPARA", n(0)},
                           // 104 短浮点等规约直接送工程值：SCALE 置 0 跳过 raw*SCALE/SCOPE 码值缩放，保留 SCOPE 作量程参考。
                           {"SCALE", n(0)},
                           {"STOREMODE", n(1)},
                           {"STOREPERIOD", n(5)},
                           {"SEQINNODE", n(ycId)}},
                          error)) {
                return false;
            }
        }
    }
    for (int i = 0; i < kMonitorAnalogCount; ++i) {
        ++ycId;
        if (!putMonitorAnalog(store, ycId, kMonitorAnalogs[i], error)) {
            return false;
        }
    }
    return true;
}

/* 遥控按设备顺序编号，合闸点号与遥控号同值；遥脉、遥设各一点。 */
bool fillControls(StudioStore *store, QString *error) {
    int ykId = 0;
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &device = kDevices[i];
        if (!device.control) {
            continue;
        }
        ++ykId;
        if (!putPoint(store, "RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME", ykId,
                      StudioUi::tr("%1 遥控").arg(deviceLabel(device)), &device,
                      {{"CLOSEPOINTID", n(ykId)},
                       {"TRIPPOINTID", n(ykId)},
                       {"CONTROLTYPE", n(1)},
                       {"NEEDCHECKSTATE", n(1)},
                       {"NEEDWFCHECK", n(1)},
                       {"CLOSESEQINNODE", n(ykId)},
                       {"TRIPSEQINNODE", n(ykId)},
                       {"CLOSERULEID", n(-1)},
                       {"TRIPRULEID", n(-1)},
                       {"CLOSEDESCRIPTION", StudioUi::tr("合闸")},
                       {"TRIPDESCRIPTION", StudioUi::tr("分闸")}},
                      error)) {
            return false;
        }
    }
    return putPoint(store, "RTPOWER", "YMSIGNALID", "YMSIGNALNAME", 1, StudioUi::tr("844 上网电量"),
                    &kDevices[kBreaker844 - 1],
                    {{"REALVALUE", num(12480.5)},
                     {"CUMULATEVALUE", num(12480.5)},
                     {"SIGUNITNAMEID", n(kUnitIdEnergyMwh)},
                     {"PROPERTY", n(0x11)},
                     {"PTORCT", n(1)},
                     {"TIMESPARA", n(1)},
                     {"ADDPARA", n(0)},
                     {"STOREMODE", n(1)},
                     {"STOREPERIOD", n(5)},
                     {"SEQINNODE", n(1)}},
                    error) &&
           putPoint(store, "ARPSET", "YSSIGNALID", "YSSIGNALNAME", 1, StudioUi::tr("#1 主变 档位设定"),
                    &kDevices[kMainTransformer - 1], {{"SEQINNODE", n(1)}}, error);
}

/* 历史存储登记（HTDAYSTORE）：把示例站全部遥测（1..49）与遥脉（1）登记为 5 分钟级存储，
 * 使报表组态、曲线查询、历史采样开箱即可选点与试算。 */
bool fillHistoryRegistrations(StudioStore *store, QString *error) {
    const QString siteName = StudioUi::tr("测试站");
    int regId = 0;
    int ycId = 0;
    for (int g = 0; g < kMeasureGroupCount; ++g) {
        const SampleMeasureGroup &group = kMeasureGroups[g];
        const SampleDevice &device = kDevices[group.equipId - 1];
        const QString bayName = StudioUi::tr(kBayNames[device.bayId - 1]);
        const QString eqName = equipName(device);
        for (int i = 0; i < group.count; ++i) {
            ++ycId;
            ++regId;
            if (!put(store, "HTDAYSTORE",
                     {{"ID", n(regId)},
                      {"SIGTYPE", n(1)},
                      {"SIGID", n(ycId)},
                      {"SIGNAME",
                       StudioUi::tr("%1 %2").arg(deviceLabel(device), StudioUi::tr(group.items[i]))},
                      {"STOREMODE", n(1)},
                      {"STOREPERIOD", n(5)},
                      {"SITENAME", siteName},
                      {"BAYNAME", bayName},
                      {"EQUIPNAME", eqName}},
                     error)) {
                return false;
            }
        }
    }
    const SampleDevice &breaker844 = kDevices[kBreaker844 - 1];
    return put(store, "HTDAYSTORE",
               {{"ID", n(++regId)},
                {"SIGTYPE", n(3)},
                {"SIGID", n(1)},
                {"SIGNAME", StudioUi::tr("844 上网电量")},
                {"STOREMODE", n(1)},
                {"STOREPERIOD", n(5)},
                {"SITENAME", siteName},
                {"BAYNAME", StudioUi::tr(kBayNames[breaker844.bayId - 1])},
                {"EQUIPNAME", equipName(breaker844)}},
               error);
}

bool fillPoints(StudioStore *store, QString *error) {
    return fillDigitals(store, error) && fillAnalogs(store, error) && fillControls(store, error) &&
           fillHistoryRegistrations(store, error);
}

bool fillComm(StudioStore *store, QString *error) {
    const char *protocolIds[] = {"103", "104", "3", "4", "101", "61850"};
    const char *protocolNames[] = {"IEC 103", "IEC 104", "Modbus RTU",
                                   "Modbus TCP", "IEC 101", "IEC 61850"};
    for (int i = 0; i < 6; ++i) {
        if (!put(store, "PROTOCOLS",
                 {{"ID", n(i + 1)},
                  {"PROTOCOLID", QLatin1String(protocolIds[i])},
                  {"PROTOCOLNAME", QLatin1String(protocolNames[i])},
                  {"REALPROTOCOLID", QLatin1String(protocolIds[i])}},
                 error)) {
            return false;
        }
    }
    /* 通讯组态树：提供通用通讯板（COM1/ETH2）、串口扩展板、网口扩展板；前置逻辑节点 10 上一块板卡，
     * 含 COM1（IEC 103 采集）、ETH2（IEC 104 采集）、ETH3（IEC 104 监控，挂调度与主机转发）。 */
    if (!put(store, "SECTMODEL",
             {{"ID", n(1)},
              {"SECTTYPE", n(1)},
              {"SECTTYPENAME", StudioUi::tr("示例通讯板")},
              {"SECTPARA", n(0)}},
             error) ||
        !put(store, "SECTMODEL",
             {{"ID", n(2)},
              {"SECTTYPE", n(2)},
              {"SECTTYPENAME", StudioUi::tr("示例网口板")},
              {"SECTPARA", n(0)}},
             error) ||
        !put(store, "PORTMODEL",
             {{"ID", n(1)},
              {"SECTTYPE", n(1)},
              {"PORTINSECTID", n(1)},
              {"PORTNAME", QStringLiteral("COM1")},
              {"PORTTYPE", n(2)},
              {"PORTPROTOCOLID", n(103)},
              {"PARAASYNBAUD", n(9600)},
              {"PARAASYNDATABIT", n(8)},
              {"PARAASYNSTOPBIT", n(0)},
              {"PARAASYNCHECKBIT", n(0)}},
             error) ||
        !put(store, "PORTMODEL",
             {{"ID", n(2)},
              {"SECTTYPE", n(1)},
              {"PORTINSECTID", n(2)},
              {"PORTNAME", QStringLiteral("ETH2")},
              {"PORTTYPE", n(6)},
              {"PORTPROTOCOLID", n(104)},
              {"PARANETPORT", n(2404)}},
             error) ||
        !put(store, "PORTMODEL",
             {{"ID", n(3)},
              {"SECTTYPE", n(2)},
              {"PORTINSECTID", n(1)},
              {"PORTNAME", QStringLiteral("ETH1")},
              {"PORTTYPE", n(6)},
              {"PORTPROTOCOLID", n(104)},
              {"PARANETPORT", n(2404)}},
             error) ||
        !put(store, "CFGSECTION",
             {{"SECTID", n(1)},
              {"SECTALIAID", n(1)},
              {"SECTMODELID", n(1)},
              {"SECTNAME", StudioUi::tr("示例通讯板 1")},
              {"SITEID", n(1)},
              {"NODEALIAID", n(kFrontAlias)},
              {"SEQINNODE", n(1)},
              {"SECTTYPE", n(1)}},
             error)) {
        return false;
    }
    const struct {
        const char *name;
        const char *type;
        const char *usage;
        const char *proto;
        bool isSerial;
        int netPort;
    } ports[] = {
        {"COM1", "2", "1", "103", true, 0},
        {"ETH2", "6", "1", "104", false, 2404},
        {"ETH3", "6", "0", "104", false, 2405},
    };
    for (int i = 0; i < 3; ++i) {
        if (!put(store, "CFGCOMMPORT",
                 {{"PORTID", n(i + 1)},
                  {"NODEALIAID", n(kFrontAlias)},
                  {"SITEID", n(1)},
                  {"PORTINSECTID", n(i + 1)},
                  {"SECTID", n(1)},
                  {"PORTLOGICID", n(i + 1)},
                  {"PORTNAME", QLatin1String(ports[i].name)},
                  {"PORTTYPE", QLatin1String(ports[i].type)},
                  {"PORTUSAGE", QLatin1String(ports[i].usage)},
                  {"PORTPROTOCOLID", QLatin1String(ports[i].proto)},
                  {"IFOPENED", n(1)},
                  {"PARAASYNBAUD", ports[i].isSerial ? n(9600) : QString()},
                  {"PARAASYNDATABIT", ports[i].isSerial ? n(8) : QString()},
                  {"PARAASYNSTOPBIT", ports[i].isSerial ? n(0) : QString()},
                  {"PARANETPORT", ports[i].isSerial ? QString() : n(ports[i].netPort)}},
                 error)) {
            return false;
        }
    }
    /* 站控层设备：两台服务器（主备）和一台操作员站只在网络配置里；两台前置机（主备，共用逻辑节点
     * 10） 在网络配置里是两台，在通讯组态里合成一个通讯节点。 */
    for (int i = 1; i <= 2; ++i) {
        if (!put(store, "RTNODEINFO",
                 {{"NODEID", n(i)},
                  {"NODENAME", StudioUi::tr("示例服务器 %1").arg(i)},
                  {"NODEALIAID", n(i)},
                  {"NODEALIANAME", StudioUi::tr("服务器")},
                  {"SITEID", n(1)},
                  {"NODETYPE", n(2)},
                  {"CARD1YXID", n(-1)},
                  {"CARD2YXID", n(-1)},
                  {"CARD3YXID", n(-1)},
                  {"HOSTSLAVEPROP", n(i == 1 ? 1 : 0)},
                  {"BDOUBLENET", n(1)}},
                 error)) {
            return false;
        }
    }
    if (!put(store, "RTNODEINFO",
             {{"NODEID", n(3)},
              {"NODENAME", StudioUi::tr("示例操作员站")},
              {"NODEALIAID", n(3)},
              {"NODEALIANAME", StudioUi::tr("操作员站")},
              {"SITEID", n(1)},
              {"NODETYPE", n(3)},
              {"CARD1YXID", n(-1)},
              {"CARD2YXID", n(-1)},
              {"CARD3YXID", n(-1)},
              {"HOSTSLAVEPROP", n(1)},
              {"BDOUBLENET", n(1)}},
             error)) {
        return false;
    }
    for (int i = 1; i <= 2; ++i) {
        if (!put(store, "RTNODEINFO",
                 {{"NODEID", n(3 + i)},
                  {"NODENAME", StudioUi::tr("示例前置 %1").arg(i)},
                  {"NODEALIAID", n(kFrontAlias)},
                  {"NODEALIANAME", StudioUi::tr("示例前置")},
                  {"SITEID", n(1)},
                  {"NODETYPE", n(1)},
                  {"CARD1YXID", n(-1)},
                  {"CARD2YXID", n(-1)},
                  {"CARD3YXID", n(-1)},
                  {"HOSTSLAVEPROP", n(i == 1 ? 1 : 0)},
                  {"BDOUBLENET", n(1)},
                  {"SERVERLINKYD", n(1)},
                  {"DOUBLEMAINORMAINSLAVE", n(0)}},
                 error)) {
            return false;
        }
    }
    if (!put(store, "CFGHOST",
             {{"ID", n(1)},
              {"SITEID", n(1)},
              {"NODEALIAID", n(kFrontAlias)},
              {"SECTID", n(1)},
              {"MASTERPORTINSECTID", n(3)},
              {"HOSTNO", n(1)},
              {"DDNO", n(1)},
              {"FULLSCALE", n(32767)},
              {"ISUSED", n(1)},
              {"PROTOCOLID", n(104)},
              {"HOSTPORTDESCRIPTION", StudioUi::tr("示例调度主站")}},
             error) ||
        !put(store, "CFGDIAODU",
             {{"DIAODUID", n(1)},
              {"SITEID", n(1)},
              {"NODEALIAID", n(kFrontAlias)},
              {"SECTALIAID", n(1)},
              {"SLAVEPORTINSECTID", n(3)},
              {"DDNO", n(1)},
              {"ISUSED", n(1)},
              {"PROTOCOLID", n(104)},
              {"NUMYC_A", n(7)},
              {"NUMYX_SP", n(2)},
              {"NUMYX_DP", n(0)},
              {"RES", StudioUi::tr("示例调度转发")}},
             error)) {
        return false;
    }
    /* 转发表：与点表的 (UNITID, SEQINNODE) 对齐，含遥测、遥信、遥脉三类典型转发点。 */
    const struct {
        int sigType;
        int unitId;
        int channelId;
        const char *name;
    } forwards[] = {
        {1, 1, 9, "844 Ia"},
        {1, 1, 10, "844 P"},
        {1, 1, 11, "844 Q"},
        {1, 10, 16, "35kV 母线 PT Uab"},
        {1, 10, 17, "35kV 母线 PT Fr"},
        {1, 4, 19, "503 P"},
        {1, 5, 23, "505 P"},
        {2, 0, 1, "全站事故总"},
        {2, 1, 4, "844 位置"},
        {3, 1, 1, "844 上网电量"},
    };
    for (int i = 0; i < int(sizeof(forwards) / sizeof(forwards[0])); ++i) {
        const QString unitName =
            (forwards[i].unitId >= 1 && forwards[i].unitId <= kBayCount)
                ? StudioUi::tr("%1 测控").arg(StudioUi::tr(kBayNames[forwards[i].unitId - 1]))
                : QString();
        if (!put(store, "CFGDIAODUSIG",
                 {{"ID", n(i + 1)},
                  {"SITEID", n(1)},
                  {"NODEALIAID", n(kFrontAlias)},
                  {"DDSEQID", n(i + 1)},
                  {"HTSEQID", n(i + 1)},
                  {"SIGTYPE", n(forwards[i].sigType)},
                  {"DDNO", n(1)},
                  {"UNITID", n(forwards[i].unitId)},
                  {"UNITNAME", unitName},
                  {"CHANNELID", n(forwards[i].channelId)},
                  {"CHANNELNAME", QString::fromUtf8(forwards[i].name)},
                  {"VALIDFLAG", n(1)}},
                 error)) {
            return false;
        }
    }
    return true;
}

bool fillSystem(StudioStore *store, QString *error) {
    return put(store, "SYSINFOTABLE",
               {{"ID", n(1)},
                {"PROJECTNAME", StudioUi::tr("示例工程")},
                {"NORMALDAYS", n(100)},
                {"NETMODE", n(1)},
                {"SERVERMODE", n(1)},
                {"CONTROLSTATE", n(1)},
                {"ISWFEXIST", n(1)},
                {"WFTYPE", n(1)},
                {"WFLOCK", n(1)},
                {"OPERTIMEOUT", n(60)},
                {"ALALMAGAINDELAYTIME", n(30)},
                {"CHECKCHANGELESS", n(300)},
                {"TIMEOFFAULTYXCOSKEEPALIVE", n(5)},
                {"HISTORYDATASTOREYEAR", n(3)}},
               error) &&
           put(store, "WFHOSTCFG", {{"ID", n(1)}, {"ISWFHOSTEXIST", n(0)}}, error) &&
           put(store, "CFGWFSYSPARAM",
               {{"ID", n(1)},
                {"WFINITIALSTATE", n(0)},
                {"ISWFFORCEDINTO", n(0)},
                {"ISNEEDREHEARSEBEFOREEXE", n(1)},
                {"ISNEEDCHECKAFTERTICKET", n(1)}},
               error);
}

bool fillSequence(StudioStore *store, QString *error) {
    return put(store, "SEQDEVSTATUSGROUP",
               {{"DEVSTATUSGROUPID", n(1)},
                {"DEVSTATUSGROUPNAME", StudioUi::tr("844 断路器状态")},
                {"LINKUNITID", n(1)},
                {"SITEID", n(1)},
                {"BAYID", n(1)}},
               error) &&
           put(store, "SEQDEVSTATUS",
               {{"DEVSTATUSID", n(1)},
                {"DEVSTATUSNAME", StudioUi::tr("运行")},
                {"DEVSTATUSGROUPID", n(1)},
                {"DEVSTATUSINGROUPNO", n(1)}},
               error) &&
           put(store, "SEQDEVSTATUS",
               {{"DEVSTATUSID", n(2)},
                {"DEVSTATUSNAME", StudioUi::tr("热备用")},
                {"DEVSTATUSGROUPID", n(1)},
                {"DEVSTATUSINGROUPNO", n(2)}},
               error) &&
           put(store, "SEQCTRLTICKET",
               {{"SEQCTRLTICKETID", n(1)},
                {"SEQCTRLTICKETNAME", StudioUi::tr("844 运行转热备用")},
                {"DEVSTATUSGROUPID", n(1)},
                {"SOURCEDEVSTATEID", n(1)},
                {"TARGETDEVSTATEID", n(2)},
                {"TICKETTYPE", n(0)},
                {"SITEID", n(1)},
                {"BAYID", n(1)}},
               error) &&
           put(store, "SEQCTRLTICKETITEM",
               {{"SEQCTRLTICKETITEMID", n(1)},
                {"SEQCTRLTICKETITEMDESC", StudioUi::tr("断开 844 断路器")},
                {"SEQCTRLTICKETID", n(1)},
                {"SEQCTRLTICKETITEMNO", n(1)},
                {"DEVICEID", n(kBreaker844)}},
               error) &&
           put(store, "SEQCTRLTICKETITEM",
               {{"SEQCTRLTICKETITEMID", n(2)},
                {"SEQCTRLTICKETITEMDESC", StudioUi::tr("检查 844 断路器在分位")},
                {"SEQCTRLTICKETID", n(1)},
                {"SEQCTRLTICKETITEMNO", n(2)},
                {"DEVICEID", n(kBreaker844)}},
               error);
}

bool fillAgvc(StudioStore *store, QString *error) {
    return put(store, "AGVCADJUSTOBJ",
               {{"AGVCADJUSTOBJID", n(1)},
                {"AGVCADJUSTOBJNAME", StudioUi::tr("光伏电站 AGVC")},
                {"AGVCADJUSTOBJTYPE", n(1)},
                {"AGCISON", n(1)},
                {"AVCISON", n(1)},
                {"AGVCISDEBUG", n(0)},
                {"AGVCSITEID", n(1)}},
               error) &&
           put(store, "CFGAGVCPARAM",
               {{"AGVCADJUSTOBJID", n(1)},
                {"SITENAME", StudioUi::tr("测试站")},
                {"REMOTEMODE", n(1)},
                {"GRIDPYCID", n(1)},
                {"GRIDQYCID", n(2)},
                {"GRIDVYCID", n(3)},
                {"GRIDFREQYCID", n(4)},
                {"GRIDBREAKERYXID", n(1)},
                {"EMERGENCYSTOPYXID", n(0)},
                {"BAYWFLOCKYXID", n(0)},
                {"DATABEATTIMEOUTMS", n(2500)},
                {"SAMPLEMAXAGEMS", n(5000)},
                {"SETPOINTTTLMS", n(3000)},
                {"AGCTARGETSOURCE", n(1)},
                {"AGCALLOCPOLICY", n(0)},
                {"AGCSCHEDULETARGETMW", QStringLiteral("20")},
                {"AGCPMINSTATIONMW", QStringLiteral("0")},
                {"AGCPMAXSTATIONMW", QStringLiteral("50")},
                {"AGCDEADBANDMW", QStringLiteral("0.2")},
                {"AGCRAMPMWPERMIN", QStringLiteral("60")},
                {"AGCKP", QStringLiteral("0.25")},
                {"AGCKI", QStringLiteral("0.08")},
                {"AGCINTEGRALLIMITMW", QStringLiteral("20")},
                {"AGCPERIODMS", n(1000)},
                {"AVCMODE", n(0)},
                {"AVCPQPOLICY", n(0)},
                {"AVCTARGETVOLTAGEKV", QStringLiteral("35")},
                {"AVCTARGETREACTIVEMVAR", QStringLiteral("0")},
                {"AVCTARGETPOWERFACTOR", QStringLiteral("0.98")},
                {"AVCVMINKV", QStringLiteral("32")},
                {"AVCVMAXKV", QStringLiteral("38")},
                {"AVCVEMERGLOWKV", QStringLiteral("33")},
                {"AVCVEMERGHIGHKV", QStringLiteral("37.2")},
                {"AVCQMINSTATIONMVAR", QStringLiteral("-30")},
                {"AVCQMAXSTATIONMVAR", QStringLiteral("30")},
                {"AVCVDEADBANDKV", QStringLiteral("0.15")},
                {"AVCQDEADBANDMVAR", QStringLiteral("0.2")},
                {"AVCPFDEADBAND", QStringLiteral("0.005")},
                {"AVCVGAINMVARPERKV", QStringLiteral("20")},
                {"AVCKP", QStringLiteral("0.6")},
                {"AVCKI", QStringLiteral("0.12")},
                {"AVCINTEGRALLIMITMVAR", QStringLiteral("15")},
                {"AVCSVGRESERVERATIO", QStringLiteral("0.75")},
                {"AVCSVGTRANSFERSTEPMVAR", QStringLiteral("1")},
                {"AVCPERIODMS", n(2000)},
                {"PFRMODE", n(1)},
                {"PFRNOMINALFREQHZ", QStringLiteral("50")},
                {"PFRDEADBANDHZ", QStringLiteral("0.03")},
                {"PFRDROOPRATIO", QStringLiteral("0.03")},
                {"PFRMAXDELTAPMW", QStringLiteral("10")},
                {"PFREXTERNALACTIVEYXID", n(0)},
                {"PFRSOFTWAREPERIODMS", n(50)}},
               error) &&
           put(store, "CFGAGVCVIRTUAL",
               {{"AGVCADJUSTOBJID", n(1)},
                {"VIRTUALUNITID", n(0)},
                {"AGCTARGETKIND", n(1)},
                {"AGCTARGETCMDID", n(0)},
                {"AVCTARGETKIND", n(1)},
                {"AVCTARGETCMDID", n(0)},
                {"AGCENABLECMDID", n(0)},
                {"AVCENABLECMDID", n(0)},
                {"DEBUGMODECMDID", n(0)},
                {"REMOTEMODECMDID", n(0)},
                {"ACTIVEPTARGETYCID", n(0)},
                {"ACTIVEQTARGETYCID", n(0)},
                {"PCAPMAXYCID", n(0)},
                {"PCAPMINYCID", n(0)},
                {"QCAPMAXYCID", n(0)},
                {"QCAPMINYCID", n(0)},
                {"AGCINTEGRALYCID", n(0)},
                {"AVCINTEGRALYCID", n(0)},
                {"AGCRAMPEDYCID", n(0)},
                {"LOCKMASKYCID", n(0)},
                {"PACKAGECRCYCID", n(0)},
                {"AGCONYXID", n(0)},
                {"AVCONYXID", n(0)},
                {"REMOTEYXID", n(0)},
                {"DEBUGYXID", n(0)},
                {"LOCKEDYXID", n(0)}},
               error) &&
           put(store, "CFGAGVCUNIT",
               {{"ID", n(1)},
                {"AGVCADJUSTOBJID", n(1)},
                {"SEQNO", n(0)},
                {"UNITID", n(1)},
                {"EQUIPID", n(1)},
                {"BAYID", n(1)},
                {"SITEID", n(1)},
                {"UNITNAME", StudioUi::tr("1号逆变器")},
                {"UNITKIND", n(1)},
                {"PRIORITY", n(10)},
                {"ENABLED", n(1)},
                {"FASTETHERNETPCS", n(0)},
                {"PMEASYCID", n(5)},
                {"QMEASYCID", n(6)},
                {"ONLINEYXID", n(2)},
                {"COMMFAULTYXID", n(0)},
                {"LOCALLOCKYXID", n(0)},
                {"PSETTARGETKIND", n(1)},
                {"PSETTARGETID", n(1)},
                {"PSETCONTROLTYPE", n(-1)},
                {"QSETTARGETKIND", n(1)},
                {"QSETTARGETID", n(0)},
                {"QSETCONTROLTYPE", n(-1)},
                {"PRATED", QStringLiteral("25")},
                {"PMIN", QStringLiteral("0")},
                {"PMAX", QStringLiteral("25")},
                {"QMIN", QStringLiteral("-10")},
                {"QMAX", QStringLiteral("10")},
                {"SRATED", QStringLiteral("27")},
                {"PDEADBAND", QStringLiteral("0.05")},
                {"QDEADBAND", QStringLiteral("0.05")}},
               error);
}

/* 角色齐全（维护、监视、值长、运行），合成数据不写口令（空口令登录），便于测试挂摘牌代摘与操作票审核。 */
bool fillUsers(StudioStore *store, QString *error) {
    return put(store, "CFGSYSUSERGROUP",
               {{"ID", n(1)}, {"USERGROUPNAME", StudioUi::tr("维护")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(1)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSERGROUP",
               {{"ID", n(2)}, {"USERGROUPNAME", StudioUi::tr("监视")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(0)}, {"ALLOWOPER", n(0)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSERGROUP",
               {{"ID", n(3)}, {"USERGROUPNAME", StudioUi::tr("值长")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(0)}, {"WFAUTHORITY", n(1)},
                {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSERGROUP",
               {{"ID", n(4)}, {"USERGROUPNAME", StudioUi::tr("运行")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(0)}, {"WFAUTHORITY", n(1)},
                {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(1)}, {"PERSONNAME", StudioUi::tr("维护")}, {"USERGROUPID", n(1)},
                {"USERAUTHORITY", n(0)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(2)}, {"PERSONNAME", StudioUi::tr("监视")}, {"USERGROUPID", n(2)},
                {"USERAUTHORITY", n(0)}, {"ALLOWOPER", n(0)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(3)}, {"PERSONNAME", StudioUi::tr("值长")}, {"USERGROUPID", n(3)},
                {"USERAUTHORITY", n(0)}, {"WFAUTHORITY", n(1)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(4)}, {"PERSONNAME", StudioUi::tr("值班甲")}, {"USERGROUPID", n(4)},
                {"USERAUTHORITY", n(0)}, {"WFAUTHORITY", n(1)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(5)}, {"PERSONNAME", StudioUi::tr("值班乙")}, {"USERGROUPID", n(4)},
                {"USERAUTHORITY", n(0)}, {"WFAUTHORITY", n(1)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "STDUSERGROUPAUTHORITY",
               {{"USERGROUPID", n(2)}, {"USERGROUPNAME", StudioUi::tr("监视")}, {"GROUPAUTHORITY", n(1)}},
               error);
}

}  // namespace

QString syntheticModelName() { return StudioUi::tr("示例保护测控"); }

bool fillSyntheticFixture(StudioStore *store, QString *error) {
    QString local;
    QString *out = error != nullptr ? error : &local;
    store->beginBatch();
    const bool ok = fillStation(store, out) && fillUnits(store, out) && fillPoints(store, out) &&
                    fillComm(store, out) && fillSystem(store, out) && fillSequence(store, out) &&
                    fillAgvc(store, out) && fillUsers(store, out);
    return store->endBatch(out) && ok;
}

bool ensureSyntheticUnits(StudioStore *store, QString *error) {
    QString local;
    QString *out = error != nullptr ? error : &local;
    if (store == nullptr) {
        return true;
    }
    bool needReload = false;
    // 1. 补齐量纲 STDVALUNIT（含 7=MWh）及 RTANALOG / RTPOWER 的 SIGUNITNAMEID。
    bool missingUnit = false;
    for (int u = 0; u < kUnitCount; ++u) {
        if (store->findRow(QStringLiteral("STDVALUNIT"), QStringLiteral("VALUNITID"), n(u + 1)) < 0) {
            missingUnit = true;
            break;
        }
    }
    if (missingUnit) {
        store->beginBatch();
        bool ok = true;
        for (int u = 0; u < kUnitCount && ok; ++u) {
            if (store->findRow(QStringLiteral("STDVALUNIT"), QStringLiteral("VALUNITID"), n(u + 1)) < 0) {
                ok = put(store, "STDVALUNIT",
                         {{"VALUNITID", n(u + 1)}, {"VALUNITNAME", QString::fromUtf8(kUnitNames[u])}},
                         out);
            }
        }
        if (!store->endBatch(out) || !ok) {
            return false;
        }
        needReload = true;
    }
    if (store->dbBacked() && store->database() != nullptr) {
        QHash<qint64, int> expectedUnits;
        int ycId = 0;
        for (int g = 0; g < kMeasureGroupCount; ++g) {
            const SampleMeasureGroup &group = kMeasureGroups[g];
            for (int i = 0; i < group.count; ++i) {
                ++ycId;
                const int unitId = unitIdOf(group.items[i]);
                if (unitId > 0) {
                    expectedUnits.insert(ycId, unitId);
                }
            }
        }
        for (int i = 0; i < kMonitorAnalogCount; ++i) {
            ++ycId;
            if (kMonitorAnalogs[i].unitId > 0) {
                expectedUnits.insert(ycId, kMonitorAnalogs[i].unitId);
            }
        }
        const QString analogTable = QStringLiteral("RTANALOG");
        for (int r = 0; r < store->rowCount(analogTable); ++r) {
            const QString current =
                store->cell(analogTable, r, QStringLiteral("SIGUNITNAMEID")).trimmed();
            if (!current.isEmpty() && current.toLongLong() != 0) {
                continue;
            }
            const qint64 id =
                store->cell(analogTable, r, QStringLiteral("YCSIGNALID")).toLongLong();
            const int unitId = expectedUnits.value(id, 0);
            if (unitId <= 0) {
                continue;
            }
            QList<arp::DbParam> params;
            params << arp::DbParam::integerParam(unitId) << arp::DbParam::integerParam(id);
            if (!store->database()->execParams(
                    QStringLiteral("UPDATE \"RTANALOG\" SET \"SIGUNITNAMEID\" = ? "
                                   "WHERE \"YCSIGNALID\" = ? AND (\"SIGUNITNAMEID\" IS NULL OR "
                                   "\"SIGUNITNAMEID\" = 0)"),
                    params, out)) {
                return false;
            }
            needReload = true;
        }
        const int ymRow =
            store->findRow(QStringLiteral("RTPOWER"), QStringLiteral("YMSIGNALID"), QStringLiteral("1"));
        if (ymRow >= 0 &&
            store->cell(QStringLiteral("RTPOWER"), ymRow, QStringLiteral("SIGUNITNAMEID")).toLongLong() == 0) {
            QList<arp::DbParam> params;
            params << arp::DbParam::integerParam(kUnitIdEnergyMwh);
            if (!store->database()->execParams(
                    QStringLiteral("UPDATE \"RTPOWER\" SET \"SIGUNITNAMEID\" = ? "
                                   "WHERE \"YMSIGNALID\" = 1 AND (\"SIGUNITNAMEID\" IS NULL OR "
                                   "\"SIGUNITNAMEID\" = 0)"),
                    params, out)) {
                return false;
            }
            needReload = true;
        }
        // 老版示例库曾将单点位置遥信写成 1=分、2=合、3=不定，检测存在 REALVALUE=2 时迁移为单点 0=分、1=合。
        bool hasLegacyPosEncoding = false;
        const QString digitalTable = QStringLiteral("RTDIGITAL");
        for (int r = 0; r < store->rowCount(digitalTable); ++r) {
            if (store->cell(digitalTable, r, QStringLiteral("REALVALUE")).toLongLong() == 2) {
                hasLegacyPosEncoding = true;
                break;
            }
        }
        if (hasLegacyPosEncoding) {
            if (!store->database()->exec(
                    QStringLiteral("UPDATE \"RTDIGITAL\" SET \"REALVALUE\" = CASE "
                                   "WHEN \"YXSIGNALID\" = 28 THEN 1 "
                                   "WHEN \"REALVALUE\" = 2 THEN 1 "
                                   "ELSE 0 END WHERE \"YXSIGNALID\" BETWEEN 2 AND 28"),
                    out)) {
                return false;
            }
            needReload = true;
        }
    }
    // 2. 老版示例库升级：若 HTDAYSTORE 为空，自动补齐全部 50 条历史存储登记，并回填遥测/遥脉存储周期。
    if (store->rowCount(QStringLiteral("HTDAYSTORE")) == 0 &&
        store->rowCount(QStringLiteral("RTANALOG")) >= 49) {
        store->beginBatch();
        const bool ok = fillHistoryRegistrations(store, out);
        if (!store->endBatch(out) || !ok) {
            return false;
        }
        if (store->dbBacked() && store->database() != nullptr) {
            if (!store->database()->exec(
                    QStringLiteral("UPDATE \"RTANALOG\" SET \"STOREMODE\" = 1, \"STOREPERIOD\" = 5 "
                                   "WHERE \"STOREMODE\" IS NULL OR \"STOREMODE\" = 0"),
                    out) ||
                !store->database()->exec(
                    QStringLiteral("UPDATE \"RTPOWER\" SET \"STOREMODE\" = 1, \"STOREPERIOD\" = 5 "
                                   "WHERE \"STOREMODE\" IS NULL OR \"STOREMODE\" = 0"),
                    out)) {
                return false;
            }
            needReload = true;
        }
    }
    // 3. 老版示例库升级：若 CFGEQUIP 缺少五防编号或状态遥信绑定，回填示例设备元数据与系统五防开关。
    if (store->dbBacked() && store->database() != nullptr &&
        store->rowCount(QStringLiteral("CFGEQUIP")) >= kDeviceCount) {
        const int eq5 =
            store->findRow(QStringLiteral("CFGEQUIP"), QStringLiteral("EQUIPID"), QStringLiteral("5"));
        if (eq5 >= 0 &&
            store->cell(QStringLiteral("CFGEQUIP"), eq5, QStringLiteral("WFEQUIPSN")).trimmed().isEmpty()) {
            for (int i = 0; i < kDeviceCount; ++i) {
                const SampleDevice &device = kDevices[i];
                QList<arp::DbParam> params;
                params << arp::DbParam::integerParam(voltageIdOfDevice(device))
                       << arp::DbParam::text(wfEquipSnOf(device))
                       << arp::DbParam::integerParam(positionYxIdOf(i))
                       << arp::DbParam::integerParam(i + 1);
                if (!store->database()->execParams(
                        QStringLiteral("UPDATE \"CFGEQUIP\" SET \"VOLTID\" = ?, \"WFEQUIPSN\" = ?, "
                                       "\"STATEYXID\" = ? WHERE \"EQUIPID\" = ?"),
                        params, out)) {
                    return false;
                }
            }
            // 同时为装置补齐 PORTLOGICID/SECTID/PROTOCOL/COMMADDR，避免老库装置页挂载下拉显示空。
            for (int bayId = 1; bayId <= kBayCount; ++bayId) {
                const bool isSerial = (bayId == 1);
                QList<arp::DbParam> up;
                up << arp::DbParam::integerParam(isSerial ? 1 : 2)
                   << arp::DbParam::integerParam(1)
                   << arp::DbParam::integerParam(isSerial ? 103 : 104)
                   << arp::DbParam::integerParam(bayId)
                   << arp::DbParam::integerParam(bayId);
                if (!store->database()->execParams(
                        QStringLiteral("UPDATE \"RTUNITINFO\" SET \"PORTLOGICID\" = ?, \"SECTID\" = ?, "
                                       "\"PROTOCOL\" = ?, \"COMMADDR\" = ? "
                                       "WHERE \"UNITID\" = ? AND (\"PORTLOGICID\" IS NULL OR \"PORTLOGICID\" = 0)"),
                        up, out)) {
                    return false;
                }
            }
            // 为老库补齐五防开关与值班运行角色（保留用户可能修改过的 PROJECTNAME 等字段）。
            if (!store->database()->exec(
                    QStringLiteral("UPDATE \"SYSINFOTABLE\" SET \"ISWFEXIST\" = 1, \"WFTYPE\" = 1, "
                                   "\"WFLOCK\" = 1, \"CONTROLSTATE\" = 1 "
                                   "WHERE \"ID\" = 1 AND (\"ISWFEXIST\" IS NULL OR \"ISWFEXIST\" = 0)"),
                    out) ||
                !store->database()->exec(
                    QStringLiteral("UPDATE \"CFGWFSYSPARAM\" SET \"ISNEEDREHEARSEBEFOREEXE\" = 1, "
                                   "\"ISNEEDCHECKAFTERTICKET\" = 1 WHERE \"ID\" = 1"),
                    out)) {
                return false;
            }
            needReload = true;
        }
        // 老库只有 2 个默认用户时补齐值长、值班甲、值班乙。
        if (store->findRow(QStringLiteral("CFGSYSUSER"), QStringLiteral("PERSONID"),
                           QStringLiteral("3")) < 0) {
            store->beginBatch();
            bool ok = true;
            if (store->findRow(QStringLiteral("CFGSYSUSERGROUP"), QStringLiteral("ID"),
                               QStringLiteral("3")) < 0) {
                ok = ok && put(store, "CFGSYSUSERGROUP",
                               {{"ID", n(3)}, {"USERGROUPNAME", StudioUi::tr("值长")},
                                {"USERGROUPAUTHORITY", n(0)}, {"SAMEAUTHORITY", n(0)},
                                {"SUPERUSERGROUP", n(0)}, {"WFAUTHORITY", n(1)},
                                {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
                               out);
            }
            if (store->findRow(QStringLiteral("CFGSYSUSERGROUP"), QStringLiteral("ID"),
                               QStringLiteral("4")) < 0) {
                ok = ok && put(store, "CFGSYSUSERGROUP",
                               {{"ID", n(4)}, {"USERGROUPNAME", StudioUi::tr("运行")},
                                {"USERGROUPAUTHORITY", n(0)}, {"SAMEAUTHORITY", n(0)},
                                {"SUPERUSERGROUP", n(0)}, {"WFAUTHORITY", n(1)},
                                {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
                               out);
            }
            ok = ok &&
                 put(store, "CFGSYSUSER",
                     {{"PERSONID", n(3)}, {"PERSONNAME", StudioUi::tr("值长")},
                      {"USERGROUPID", n(3)}, {"USERAUTHORITY", n(0)}, {"WFAUTHORITY", n(1)},
                      {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
                     out) &&
                 put(store, "CFGSYSUSER",
                     {{"PERSONID", n(4)}, {"PERSONNAME", StudioUi::tr("值班甲")},
                      {"USERGROUPID", n(4)}, {"USERAUTHORITY", n(0)}, {"WFAUTHORITY", n(1)},
                      {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
                     out) &&
                 put(store, "CFGSYSUSER",
                     {{"PERSONID", n(5)}, {"PERSONNAME", StudioUi::tr("值班乙")},
                      {"USERGROUPID", n(4)}, {"USERAUTHORITY", n(0)}, {"WFAUTHORITY", n(1)},
                      {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
                     out);
            if (!store->endBatch(out) || !ok) {
                return false;
            }
            needReload = true;
        }
    }
    // 4. 老版示例库升级：补齐标准电压等级表（STDVOLTAGETYPE），避免厂站类型和设备电压下拉缺项。
    if (store->rowCount(QStringLiteral("STDVOLTAGETYPE")) <
        static_cast<int>(sizeof(kStandardVoltages) / sizeof(kStandardVoltages[0]))) {
        QSet<QString> existingNames;
        const QString vt = QStringLiteral("STDVOLTAGETYPE");
        for (int r = 0; r < store->rowCount(vt); ++r) {
            existingNames.insert(store->cell(vt, r, QStringLiteral("VOLTAGENAME")).trimmed().toLower());
        }
        bool addedAny = false;
        store->beginBatch();
        bool ok = true;
        for (size_t v = 0; v < sizeof(kStandardVoltages) / sizeof(kStandardVoltages[0]); ++v) {
            const QString idText = n(kStandardVoltages[v].id);
            const QString name = QString::fromUtf8(kStandardVoltages[v].name);
            if (store->findRow(vt, QStringLiteral("VOLTAGEID"), idText) >= 0 ||
                existingNames.contains(name.toLower())) {
                continue;
            }
            ok = ok && put(store, "STDVOLTAGETYPE",
                           {{"VOLTAGEID", idText}, {"VOLTAGENAME", name}}, out);
            existingNames.insert(name.toLower());
            addedAny = true;
        }
        if (!store->endBatch(out) || !ok) {
            return false;
        }
        if (addedAny) {
            needReload = true;
        }
    }
    // 5. 老版示例库升级：补齐第 3 张画面「新能源与站控监视」使用的站级遥测（50..55）与遥信（29..45）。
    const bool needMonitorYc =
        store->rowCount(QStringLiteral("RTANALOG")) == kBaseAnalogCount &&
        store->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"),
                       n(kBaseAnalogCount + 1)) < 0;
    const bool needMonitorYx =
        store->rowCount(QStringLiteral("RTDIGITAL")) == kBaseDigitalCount &&
        store->findRow(QStringLiteral("RTDIGITAL"), QStringLiteral("YXSIGNALID"),
                       n(kBaseDigitalCount + 1)) < 0;
    if (needMonitorYc || needMonitorYx) {
        store->beginBatch();
        bool ok = true;
        if (needMonitorYc) {
            for (int i = 0; i < kMonitorAnalogCount && ok; ++i) {
                ok = putMonitorAnalog(store, kBaseAnalogCount + 1 + i, kMonitorAnalogs[i], out);
            }
        }
        if (needMonitorYx) {
            for (int i = 0; i < kMonitorDigitalCount && ok; ++i) {
                ok = putMonitorDigital(store, kBaseDigitalCount + 1 + i, kMonitorDigitals[i], out);
            }
        }
        if (!store->endBatch(out) || !ok) {
            return false;
        }
        needReload = true;
    }
    // 6. 老版示例库升级：若 AGVCADJUSTOBJ 为空，补齐 1 个示例 AGVC 调节对象及其关系配置行。
    if (store->rowCount(QStringLiteral("AGVCADJUSTOBJ")) == 0 &&
        store->rowCount(QStringLiteral("CFGSITE")) > 0 &&
        store->rowCount(QStringLiteral("RTANALOG")) >= 6 &&
        store->rowCount(QStringLiteral("RTDIGITAL")) >= 2 &&
        store->rowCount(QStringLiteral("ARPSET")) >= 1) {
        store->beginBatch();
        const bool ok = fillAgvc(store, out);
        if (!store->endBatch(out) || !ok) {
            return false;
        }
        needReload = true;
    }
    return !needReload || store->reload(out);
}

}  // namespace studio
}  // namespace arp
