#include "synthetic_fixture.h"

#include "arp/db/database.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "studio_ui.h"

#include <QHash>

#include <initializer_list>
#include <utility>

namespace arp {
namespace studio {

namespace {

typedef std::pair<const char *, QString> Cell;

QString n(int value) {
    return QString::number(value);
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
 * 画面上拖遥测进信号表格时带出单位（用户 2026-11-23）。 */
const char *const kUnitNames[] = {"kV", "A", "MW", "Mvar", "Hz", "℃"};
const int kUnitCount = int(sizeof(kUnitNames) / sizeof(kUnitNames[0]));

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

bool fillStation(StudioStore *store, QString *error) {
    if (!put(store, "CFGSITE",
             {{"SITEID", n(1)}, {"SITENAME", StudioUi::tr("示例光伏电站")}, {"SITETYPE", n(1)}}, error)) {
        return false;
    }
    for (int i = 0; i < kBayCount; ++i) {
        if (!put(store, "CFGBAY",
                 {{"BAYID", n(i + 1)}, {"BAYNAME", StudioUi::tr(kBayNames[i])}, {"SITEID", n(1)},
                  {"ABNORMALFLASHFLAG", n(0)}},
                 error)) {
            return false;
        }
    }
    const struct {
        int id;
        const char *name;
    } voltages[] = {{1, "110kV"}, {2, "35kV"}, {3, "10kV"}, {4, "0.4kV"}};
    for (size_t v = 0; v < sizeof(voltages) / sizeof(voltages[0]); ++v) {
        if (!put(store, "STDVOLTAGETYPE",
                 {{"VOLTAGEID", n(voltages[v].id)},
                  {"VOLTAGENAME", QLatin1String(voltages[v].name)}},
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
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &device = kDevices[i];
        if (!put(store, "CFGEQUIP",
                 {{"EQUIPID", n(i + 1)},
                  {"EQUIPNAME", equipName(device)},
                  {"BAYID", n(device.bayId)},
                  {"EQUIPTYPE", n(device.kind)},
                  {"LINKUNITID", n(device.bayId)},
                  {"ABNORMALFLASHFLAG", n(0)}},
                 error)) {
            return false;
        }
    }
    return true;
}

/* 一个间隔一台测控装置。第 1 台走示例串口，其余走示例网口。 */
bool fillUnits(StudioStore *store, QString *error) {
    if (!put(store, "CFGUNITMODEL", {{"UNITMODELID", n(1)}, {"UNITMODELNAME", syntheticModelName()}}, error)) {
        return false;
    }
    const TableDef &points = unitModelPointTable();
    QVector<RecordRow> rows;
    rows << modelPoint(points, {{"ID", n(1)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("Ia")}})
         << modelPoint(points, {{"ID", n(2)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("P")}})
         << modelPoint(points, {{"ID", n(3)}, {"YXTYPE", n(1)}})
         << modelPoint(points, {{"ID", n(4)}, {"YKTYPE", n(1)}});
    store->setFixtureModelPoints(syntheticModelName(), rows);
    for (int i = 0; i < kBayCount; ++i) {
        const int bayId = i + 1;
        if (!put(store, "RTUNITINFO",
                 {{"UNITID", n(bayId)},
                  {"UNITNAME", StudioUi::tr("%1 测控").arg(StudioUi::tr(kBayNames[i]))},
                  {"SITEID", n(1)},
                  {"BAYID", n(bayId)},
                  {"UNITMODELID", n(1)},
                  {"NODEALIAID", n(kFrontAlias)},
                  {"MAINPORTINSECTID", n(bayId == 1 ? 1 : 2)},
                  {"ONLINESTATUS", n(bayId == kOfflineBay ? 0 : 1)}},
                 error)) {
            return false;
        }
    }
    return true;
}

/* 遥信：1 号是全站事故总（站级，不挂间隔），其余按设备顺序先位置、再检修挂牌。 */
bool fillDigitals(StudioStore *store, QString *error) {
    if (!putPoint(store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", 1, StudioUi::tr("全站事故总"), nullptr,
                  {{"REALVALUE", n(0)}, {"STATUS", n(0)}}, error)) {
        return false;
    }
    int yxId = 1;
    for (int i = 0; i < kDeviceCount; ++i) {
        const SampleDevice &device = kDevices[i];
        const QString label = deviceLabel(device);
        if (device.position != kPosNone &&
            !putPoint(store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", ++yxId, StudioUi::tr("%1 位置").arg(label),
                      &device, {{"REALVALUE", n(device.position)}, {"STATUS", statusOf(device)}}, error)) {
            return false;
        }
        if (device.maintenance &&
            !putPoint(store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", ++yxId,
                      StudioUi::tr("%1 检修挂牌").arg(label), &device, {{"REALVALUE", n(1)}, {"STATUS", n(0)}},
                      error)) {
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
            if (!putPoint(store, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME", ++ycId,
                          StudioUi::tr("%1 %2").arg(deviceLabel(device), StudioUi::tr(group.items[i])), &device,
                          {{"STATUS", statusOf(device)}, {"SIGUNITNAMEID", n(unitIdOf(group.items[i]))}},
                          error)) {
                return false;
            }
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
                       {"CLOSEDESCRIPTION", StudioUi::tr("合闸")},
                       {"TRIPDESCRIPTION", StudioUi::tr("分闸")}},
                      error)) {
            return false;
        }
    }
    return putPoint(store, "RTPOWER", "YMSIGNALID", "YMSIGNALNAME", 1, StudioUi::tr("844 上网电量"),
                    &kDevices[kBreaker844 - 1], {}, error) &&
           putPoint(store, "ARPSET", "YSSIGNALID", "YSSIGNALNAME", 1, StudioUi::tr("#1 主变 档位设定"),
                    &kDevices[kMainTransformer - 1], {}, error);
}

bool fillPoints(StudioStore *store, QString *error) {
    return fillDigitals(store, error) && fillAnalogs(store, error) && fillControls(store, error);
}

bool fillComm(StudioStore *store, QString *error) {
    const char *protocolIds[] = {"103", "104", "3", "4"};
    const char *protocolNames[] = {"IEC 103", "IEC 104", "Modbus RTU", "Modbus TCP"};
    for (int i = 0; i < 4; ++i) {
        if (!put(store, "PROTOCOLS",
                 {{"ID", n(i + 1)}, {"PROTOCOLID", QLatin1String(protocolIds[i])},
                  {"PROTOCOLNAME", QLatin1String(protocolNames[i])}, {"REALPROTOCOLID", QLatin1String(protocolIds[i])}},
                 error)) {
            return false;
        }
    }
    /* 通讯组态树：一种板卡型号（两个缺省端口 COM1、ETH2），前置逻辑节点 10
     * 上一块板卡，两个示例端口挂在它上面。 */
    if (!put(store, "SECTMODEL",
             {{"ID", n(1)},
              {"SECTTYPE", n(1)},
              {"SECTTYPENAME", StudioUi::tr("示例通讯板")},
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
    const QString portNames[] = {QStringLiteral("COM1"), QStringLiteral("ETH2")};
    const char *portTypes[] = {"2", "6"};
    const char *portProtocols[] = {"103", "104"};
    for (int i = 0; i < 2; ++i) {
        if (!put(store, "CFGCOMMPORT",
                 {{"PORTID", n(i + 1)},
                  {"NODEALIAID", n(kFrontAlias)},
                  {"SITEID", n(1)},
                  {"PORTINSECTID", n(i + 1)},
                  {"SECTID", n(1)},
                  {"PORTLOGICID", n(i + 1)},
                  {"PORTNAME", portNames[i]},
                  {"PORTTYPE", QLatin1String(portTypes[i])},
                  {"PORTUSAGE", n(1)},
                  {"PORTPROTOCOLID", QLatin1String(portProtocols[i])},
                  {"IFOPENED", n(1)},
                  {"PARAASYNBAUD", i == 0 ? n(9600) : QString()},
                  {"PARAASYNDATABIT", i == 0 ? n(8) : QString()},
                  {"PARAASYNSTOPBIT", i == 0 ? n(0) : QString()}},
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
    return put(store, "CFGHOST",
               {{"ID", n(1)},
                {"SITEID", n(1)},
                {"NODEALIAID", n(kFrontAlias)},
                {"HOSTNO", n(1)},
                {"DDNO", n(1)},
                {"FULLSCALE", n(32767)},
                {"ISUSED", n(1)},
                {"PROTOCOLID", n(104)},
                {"HOSTPORTDESCRIPTION", StudioUi::tr("示例调度主站")}},
               error) &&
           put(store, "CFGDIAODU",
               {{"DIAODUID", n(1)},
                {"SITEID", n(1)},
                {"NODEALIAID", n(kFrontAlias)},
                {"DDNO", n(1)},
                {"ISUSED", n(1)},
                {"PROTOCOLID", n(104)},
                {"RES", StudioUi::tr("示例调度转发")}},
               error) &&
           put(store, "CFGDIAODUSIG",
               {{"ID", n(1)},
                {"SITEID", n(1)},
                {"NODEALIAID", n(kFrontAlias)},
                {"DDSEQID", n(1)},
                {"HTSEQID", n(1)},
                {"SIGTYPE", n(1)},
                {"DDNO", n(1)},
                {"UNITID", n(1)},
                {"CHANNELNAME", StudioUi::tr("844 Ia")},
                {"VALIDFLAG", n(1)}},
               error);
}

bool fillSystem(StudioStore *store, QString *error) {
    return put(store, "SYSINFOTABLE",
               {{"ID", n(1)},
                {"PROJECTNAME", StudioUi::tr("示例工程")},
                {"NORMALDAYS", n(100)},
                {"NETMODE", n(1)},
                {"SERVERMODE", n(1)},
                {"OPERTIMEOUT", n(60)},
                {"ALALMAGAINDELAYTIME", n(30)},
                {"CHECKCHANGELESS", n(300)},
                {"TIMEOFFAULTYXCOSKEEPALIVE", n(5)},
                {"HISTORYDATASTOREYEAR", n(3)}},
               error) &&
           put(store, "WFHOSTCFG", {{"ID", n(1)}, {"ISWFHOSTEXIST", n(0)}}, error) &&
           put(store, "CFGWFSYSPARAM", {{"ID", n(1)}, {"ISWFFORCEDINTO", n(0)}}, error);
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

/* 维护组是超级用户组，监视组只有监视位。合成数据里不写口令，用空口令登录。 */
bool fillUsers(StudioStore *store, QString *error) {
    return put(store, "CFGSYSUSERGROUP",
               {{"ID", n(1)}, {"USERGROUPNAME", StudioUi::tr("维护")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(1)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSERGROUP",
               {{"ID", n(2)}, {"USERGROUPNAME", StudioUi::tr("监视")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(0)}, {"ALLOWOPER", n(0)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(1)}, {"PERSONNAME", StudioUi::tr("维护")}, {"USERGROUPID", n(1)},
                {"USERAUTHORITY", n(0)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(2)}, {"PERSONNAME", StudioUi::tr("监视")}, {"USERGROUPID", n(2)},
                {"USERAUTHORITY", n(0)}, {"ALLOWOPER", n(0)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "STDUSERGROUPAUTHORITY",
               {{"USERGROUPID", n(2)}, {"USERGROUPNAME", StudioUi::tr("监视")}, {"GROUPAUTHORITY", n(1)}}, error);
}

}  // namespace

QString syntheticModelName() { return StudioUi::tr("示例保护测控"); }

bool fillSyntheticFixture(StudioStore *store, QString *error) {
    QString local;
    QString *out = error != nullptr ? error : &local;
    store->beginBatch();
    const bool ok = fillStation(store, out) && fillUnits(store, out) && fillPoints(store, out) && fillComm(store, out) &&
                    fillSystem(store, out) && fillSequence(store, out) && fillUsers(store, out);
    return store->endBatch(out) && ok;
}

bool ensureSyntheticUnits(StudioStore *store, QString *error) {
    QString local;
    QString *out = error != nullptr ? error : &local;
    if (store == nullptr || store->rowCount(QStringLiteral("STDVALUNIT")) > 0) {
        return true;
    }
    store->beginBatch();
    bool ok = true;
    for (int u = 0; u < kUnitCount && ok; ++u) {
        ok = put(store, "STDVALUNIT",
                 {{"VALUNITID", n(u + 1)}, {"VALUNITNAME", QString::fromUtf8(kUnitNames[u])}}, out);
    }
    if (!store->endBatch(out) || !ok) {
        return false;
    }
    if (!store->dbBacked() || store->database() == nullptr) {
        return true;
    }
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
    bool updatedAny = false;
    const QString analogTable = QStringLiteral("RTANALOG");
    for (int r = 0; r < store->rowCount(analogTable); ++r) {
        const QString current = store->cell(analogTable, r, QStringLiteral("SIGUNITNAMEID")).trimmed();
        if (!current.isEmpty() && current.toLongLong() != 0) {
            continue;
        }
        const qint64 id = store->cell(analogTable, r, QStringLiteral("YCSIGNALID")).toLongLong();
        const int unitId = expectedUnits.value(id, 0);
        if (unitId <= 0) {
            continue;
        }
        QList<arp::DbParam> params;
        params << arp::DbParam::integerParam(unitId) << arp::DbParam::integerParam(id);
        if (!store->database()->execParams(
                QStringLiteral("UPDATE \"RTANALOG\" SET \"SIGUNITNAMEID\" = ? "
                               "WHERE \"YCSIGNALID\" = ? AND (\"SIGUNITNAMEID\" IS NULL OR \"SIGUNITNAMEID\" = 0)"),
                params, out)) {
            return false;
        }
        updatedAny = true;
    }
    return !updatedAny || store->reload(out);
}

}  // namespace studio
}  // namespace arp
