/*
 * arp_canvas_voltage_check：图元电压等级自动识别（docs/ui/studio-frame.md 4.2「电压等级」）。
 * 一、纯数据：VOLTAGENAME 解析；沿连线、端子重合、端子落在母线上传播，遇变压器为止，接变压器上端取
 *     高压、下端取低压；没接线的按在变压器上方、下方；手工指定优先；冲突；修改后自动识别与撤销；
 *     画面内容第 13 版的自动、手工标志往返，旧版按电压是否为 0 推出。
 * 二、组态工具：临时 SQLite 库里放 STDVOLTAGETYPE 和 CFGEQUIP.VOLTID，画面编辑页从库里取设备电压；
 *     属性窗电压下拉缺省「自动（按接线）」并显示识别结果，选具体等级是手工指定；冲突进关联检查和
 *     信息输出（带定位）；库里改了设备电压，打开的画面跟着重新识别。
 */
#include "element_dialog.h"
#include "equip_picker.h"
#include "store_point_catalog.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/picture_page.h"
#include "arp/canvas/picture_repository.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/voltage_inference.h"
#include "arp/core/version.h"
#include "arp/db/database.h"
#include "arp/studio/message_log.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QComboBox>
#include <QDataStream>
#include <QFile>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUndoStack>

#include <cmath>

namespace {

using namespace arp::canvas;
namespace sym = arp::symbols;

const char kProgram[] = "arp_canvas_voltage_check";

int g_failures = 0;
int g_passes = 0;

QTextStream &out() {
    static QTextStream stream(stdout);
    stream.setCodec("UTF-8");
    return stream;
}

QTextStream &err() {
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what) {
    if (condition) {
        ++g_passes;
        return;
    }
    ++g_failures;
    err() << kProgram << QStringLiteral(": 失败：") << what << QStringLiteral("\n");
    err().flush();
}

bool same(double a, double b) { return std::fabs(a - b) < 1e-6; }

CanvasElement symbol(const QString &id, const QString &label, qint64 graId, qreal x, qreal y) {
    CanvasElement e;
    e.id = id;
    e.layerId = QStringLiteral("layer-default");
    e.graId = graId;
    e.kind = label;
    e.label = label;
    e.x = x;
    e.y = y;
    return e;
}

CanvasWire wire(const QString &from, int fromPort, const QString &to, int toPort) {
    static int next = 0;
    CanvasWire w;
    w.id = QStringLiteral("w%1").arg(++next);
    w.layerId = QStringLiteral("layer-default");
    w.fromElementId = from;
    w.fromPort = fromPort;
    w.toElementId = to;
    w.toPort = toPort;
    return w;
}

CanvasElement *find(CanvasSceneData &data, const QString &id) {
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements()[i];
        }
    }
    return nullptr;
}

/*
 * 合成小站（坐标是场景单位）：
 *   LINE1（隔离开关，库里 110kV）连线接 BUS110（母线，库里 110kV）上侧分接；
 *   BUS110 下侧分接 → B1（断路器，自动，图元库里选的 35kV）→ T1（双绕组变压器，自动）上端；
 *   T1 下端 → B2（断路器，自动）→ BUS35（母线，库里 35kV）上侧分接；
 *   B3（断路器）上端子落在 BUS35 下沿（没连线），D1（隔离开关）上端子与 B3 下端子重合；
 *   LA1（避雷器）、PT1（电压互感器）都没接线，分别在 T1 的上方和下方。
 */
CanvasSceneData station() {
    CanvasSceneData d;
    d.ensureDefaultLayers();
    CanvasElement bus110 = symbol(QStringLiteral("BUS110"), QStringLiteral("110kV母线"),
                                  sym::SymbolKindBusbar, 0.0, 0.0);
    bus110.equipId = 1;
    bus110.length = 480.0;
    CanvasElement line = symbol(QStringLiteral("LINE1"), QStringLiteral("1011"),
                                sym::SymbolKindDisconnector, 400.0, -60.0);
    line.equipId = 3;
    CanvasElement b1 =
        symbol(QStringLiteral("B1"), QStringLiteral("101"), sym::SymbolKindBreaker, 24.0, 100.0);
    b1.voltageKv = 35.0;
    CanvasElement t1 = symbol(QStringLiteral("T1"), QStringLiteral("1#主变"),
                              sym::SymbolKindTransformer2, 24.0, 200.0);
    CanvasElement b2 =
        symbol(QStringLiteral("B2"), QStringLiteral("301"), sym::SymbolKindBreaker, 24.0, 300.0);
    CanvasElement bus35 = symbol(QStringLiteral("BUS35"), QStringLiteral("35kV母线"),
                                 sym::SymbolKindBusbar, 0.0, 400.0);
    bus35.equipId = 2;
    bus35.length = 480.0;
    CanvasElement b3 =
        symbol(QStringLiteral("B3"), QStringLiteral("311"), sym::SymbolKindBreaker, 120.0, 406.0);
    // 母线厚 6、断路器高 56：B3 的上端子落在母线下沿上，D1 的上端子与 B3 的下端子重合。
    CanvasElement d1 = symbol(QStringLiteral("D1"), QStringLiteral("3111"),
                              sym::SymbolKindDisconnector, 120.0, 462.0);
    CanvasElement la1 = symbol(QStringLiteral("LA1"), QStringLiteral("避雷器"),
                               sym::SymbolKindArrester, 300.0, 150.0);
    CanvasElement pt1 = symbol(QStringLiteral("PT1"), QStringLiteral("PT"),
                               sym::SymbolKindVoltageTransformer, 300.0, 250.0);
    // 信号灯没有端子，不参与识别。
    CanvasElement lamp = symbol(QStringLiteral("LAMP"), QStringLiteral("信号灯"),
                                sym::SymbolKindSignalLamp, 300.0, 600.0);
    d.elements() << bus110 << line << b1 << t1 << b2 << bus35 << b3 << d1 << la1 << pt1 << lamp;
    d.wires() << wire(QStringLiteral("LINE1"), 1, QStringLiteral("BUS110"), 6)
              << wire(QStringLiteral("BUS110"), 7, QStringLiteral("B1"), 0)
              << wire(QStringLiteral("B1"), 1, QStringLiteral("T1"), 0)
              << wire(QStringLiteral("T1"), 1, QStringLiteral("B2"), 0)
              << wire(QStringLiteral("B2"), 1, QStringLiteral("BUS35"), 2);
    return d;
}

EquipVoltageMap stationVoltages() {
    EquipVoltageMap map;
    map.insert(1, 110.0);
    map.insert(2, 35.0);
    map.insert(3, 110.0);
    return map;
}

bool side(const VoltageSide &s, double kv, VoltageSource source, const QString &from = QString()) {
    return same(s.kv, kv) && s.source == source && (from.isEmpty() || s.fromElementId == from);
}

void checkParse() {
    struct Case {
        const char *name;
        double kv;
    };
    const Case cases[] = {{"35kV", 35.0},       {"110KV", 110.0},  {"0.4kV", 0.4},
                          {"400V", 0.4},        {"35千伏", 35.0},  {"10", 10.0},
                          {"交流10.5kV", 10.5}, {"220 kV", 220.0}, {"无", 0.0}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const QString name = QString::fromUtf8(cases[i].name);
        const double kv = parseVoltageName(name);
        expect(
            same(kv, cases[i].kv),
            QStringLiteral("电压名称「%1」解析成 %2，实际 %3").arg(name).arg(cases[i].kv).arg(kv));
    }
}

void checkInference() {
    const CanvasSceneData d = station();
    const VoltageReport report = inferVoltages(d, stationVoltages());
    const QHash<QString, VoltageResult> &r = report.results;
    expect(side(r.value("BUS110").high, 110.0, VoltageSource::Equipment),
           QStringLiteral("关联设备的母线取库里的 110kV"));
    expect(side(r.value("B1").high, 110.0, VoltageSource::Wiring, QStringLiteral("BUS110")),
           QStringLiteral("B1 沿连线从 110kV 母线取 110kV"));
    expect(side(r.value("T1").high, 110.0, VoltageSource::Wiring) &&
               side(r.value("T1").low, 35.0, VoltageSource::Wiring, QStringLiteral("BUS35")),
           QStringLiteral("主变上端接 110kV、下端接 35kV"));
    expect(side(r.value("B2").high, 35.0, VoltageSource::Wiring, QStringLiteral("BUS35")),
           QStringLiteral("主变低压侧开关取 35kV，不穿过主变"));
    expect(side(r.value("B3").high, 35.0, VoltageSource::Wiring),
           QStringLiteral("端子落在母线上算连着"));
    expect(side(r.value("D1").high, 35.0, VoltageSource::Wiring), QStringLiteral("端子重合算连着"));
    expect(side(r.value("LA1").high, 110.0, VoltageSource::Position, QStringLiteral("T1")) &&
               !r.value("LA1").high.fromLowSide,
           QStringLiteral("没接线、在主变上方的取高压侧"));
    expect(side(r.value("PT1").high, 35.0, VoltageSource::Position, QStringLiteral("T1")) &&
               r.value("PT1").high.fromLowSide,
           QStringLiteral("没接线、在主变下方的取低压侧"));
    expect(!r.contains(QStringLiteral("LAMP")), QStringLiteral("没有端子的图元不参与"));
    expect(report.issues.isEmpty(), QStringLiteral("接线一致时没有冲突"));

    // 低压侧没有电压来源：主变挡住，高压侧的 110kV 不传到低压侧。
    EquipVoltageMap highOnly = stationVoltages();
    highOnly.remove(2);
    const VoltageReport blocked = inferVoltages(d, highOnly);
    expect(blocked.results.value("B2").high.source == VoltageSource::None &&
               blocked.results.value("BUS35").high.source == VoltageSource::None &&
               blocked.results.value("T1").low.source == VoltageSource::None &&
               blocked.results.value("PT1").high.source == VoltageSource::None,
           QStringLiteral("低压侧没有来源时不取高压侧的电压"));

    // 主变低压侧手工指定：低压侧各段以它为来源。
    CanvasSceneData manualLow = d;
    find(manualLow, "T1")->lowVoltageAuto = false;
    find(manualLow, "T1")->lowVoltageKv = 35.0;
    const VoltageReport low = inferVoltages(manualLow, highOnly);
    expect(
        side(low.results.value("T1").low, 35.0, VoltageSource::Manual) &&
            side(low.results.value("B2").high, 35.0, VoltageSource::Wiring, QStringLiteral("T1")) &&
            low.results.value("B2").high.fromLowSide &&
            side(low.results.value("BUS35").high, 35.0, VoltageSource::Wiring),
        QStringLiteral("主变属性里手填的低压侧电压传给低压侧"));

    // 写回：自动的改成识别结果，再识别一遍没有改动。
    CanvasSceneData applied = d;
    const int changed = applyInferredVoltages(applied, stationVoltages());
    expect(changed == 10 && same(find(applied, "B1")->voltageKv, 110.0) &&
               same(find(applied, "T1")->voltageKv, 110.0) &&
               same(find(applied, "T1")->lowVoltageKv, 35.0) &&
               same(find(applied, "PT1")->voltageKv, 35.0),
           QStringLiteral("识别结果写进自动图元：改了 %1 个").arg(changed));
    expect(applyInferredVoltages(applied, stationVoltages()) == 0,
           QStringLiteral("再识别一遍没有改动"));
    // 没识别出来的保持原值（图元库里选的 35kV）。
    CanvasSceneData kept = d;
    find(kept, "BUS110")->equipId = 0;
    find(kept, "LINE1")->equipId = 0;
    applyInferredVoltages(kept, stationVoltages());
    expect(same(find(kept, "B1")->voltageKv, 35.0),
           QStringLiteral("没识别出来的保持图元库里选的电压"));
}

/* 双分裂、自耦变压器（2026-11-29）按变压器分侧：上端高压，下端（双分裂的两路）低压，电压不穿过
 * 变压器；熔断器、负荷这些新的一次设备照常沿接线传电压。
 *   BUS110（库里 110kV）→ ST（双分裂）上端；ST 下左 → BUS10A（库里 10kV），下右 → BUS10B（同）；
 *   BUS10A 下侧分接 → FU（熔断器）→ LD（负荷）；BUS220（库里 220kV）→ AT（自耦）上端，
 *   AT 下端 → B（断路器）→ BUS110。 */
void checkStationTransformers() {
    CanvasSceneData d;
    d.ensureDefaultLayers();
    CanvasElement bus220 = symbol(QStringLiteral("BUS220"), QStringLiteral("220kV母线"),
                                  sym::SymbolKindBusbar, 3000.0, 0.0);
    bus220.equipId = 6;
    bus220.length = 480.0;
    CanvasElement at = symbol(QStringLiteral("AT"), QStringLiteral("联变"),
                              sym::SymbolKindAutoTransformer, 3100.0, 100.0);
    CanvasElement b =
        symbol(QStringLiteral("B"), QStringLiteral("1101"), sym::SymbolKindBreaker, 3100.0, 200.0);
    CanvasElement bus110 = symbol(QStringLiteral("BUS110"), QStringLiteral("110kV母线"),
                                  sym::SymbolKindBusbar, 3000.0, 300.0);
    bus110.equipId = 1;
    bus110.length = 480.0;
    CanvasElement st = symbol(QStringLiteral("ST"), QStringLiteral("分裂变"),
                              sym::SymbolKindSplitTransformer, 3100.0, 400.0);
    CanvasElement bus10a = symbol(QStringLiteral("BUS10A"), QStringLiteral("10kV I 段"),
                                  sym::SymbolKindBusbar, 2600.0, 600.0);
    bus10a.equipId = 4;
    bus10a.length = 480.0;
    CanvasElement bus10b = symbol(QStringLiteral("BUS10B"), QStringLiteral("10kV II 段"),
                                  sym::SymbolKindBusbar, 3400.0, 600.0);
    bus10b.equipId = 5;
    bus10b.length = 480.0;
    CanvasElement fu =
        symbol(QStringLiteral("FU"), QStringLiteral("熔断器"), sym::SymbolKindFuse, 2700.0, 700.0);
    CanvasElement ld =
        symbol(QStringLiteral("LD"), QStringLiteral("负荷"), sym::SymbolKindLoad, 2700.0, 800.0);
    d.elements() << bus220 << at << b << bus110 << st << bus10a << bus10b << fu << ld;
    d.wires() << wire(QStringLiteral("BUS220"), 9, QStringLiteral("AT"), 0)
              << wire(QStringLiteral("AT"), 1, QStringLiteral("B"), 0)
              << wire(QStringLiteral("B"), 1, QStringLiteral("BUS110"), 4)
              << wire(QStringLiteral("BUS110"), 9, QStringLiteral("ST"), 0)
              << wire(QStringLiteral("ST"), 1, QStringLiteral("BUS10A"), 4)
              << wire(QStringLiteral("ST"), 2, QStringLiteral("BUS10B"), 4)
              << wire(QStringLiteral("BUS10A"), 9, QStringLiteral("FU"), 0)
              << wire(QStringLiteral("FU"), 1, QStringLiteral("LD"), 0);
    EquipVoltageMap kv;
    kv.insert(1, 110.0);
    kv.insert(4, 10.0);
    kv.insert(5, 10.0);
    kv.insert(6, 220.0);
    const VoltageReport report = inferVoltages(d, kv);
    const QHash<QString, VoltageResult> &r = report.results;
    expect(side(r.value("AT").high, 220.0, VoltageSource::Wiring) &&
               side(r.value("AT").low, 110.0, VoltageSource::Wiring),
           QStringLiteral("自耦变压器上端 220kV、下端 110kV"));
    expect(side(r.value("B").high, 110.0, VoltageSource::Wiring),
           QStringLiteral("自耦变压器低压侧的开关取 110kV，不穿过变压器"));
    expect(side(r.value("ST").high, 110.0, VoltageSource::Wiring) &&
               side(r.value("ST").low, 10.0, VoltageSource::Wiring),
           QStringLiteral("双分裂变压器上端 110kV、两路分裂低压 10kV"));
    expect(side(r.value("FU").high, 10.0, VoltageSource::Wiring) &&
               side(r.value("LD").high, 10.0, VoltageSource::Wiring),
           QStringLiteral("熔断器、负荷沿接线取 10kV"));
    expect(report.issues.isEmpty(), QStringLiteral("新设备接线一致时没有冲突"));
}

void checkManual() {
    CanvasSceneData d = station();
    CanvasElement *b1 = find(d, "B1");
    b1->voltageAuto = false;
    b1->voltageKv = 10.0;
    const VoltageReport report = inferVoltages(d, stationVoltages());
    expect(side(report.results.value("B1").high, 10.0, VoltageSource::Manual),
           QStringLiteral("手工指定的取手工的值"));
    expect(side(report.results.value("T1").high, 110.0, VoltageSource::Wiring),
           QStringLiteral("一个手工改错的开关不把整段带偏"));
    bool flagged = false;
    for (int i = 0; i < report.issues.size(); ++i) {
        flagged = flagged || (report.issues.at(i).elementId == QLatin1String("B1") &&
                              report.issues.at(i).problem == AssociationProblem::VoltageConflict &&
                              report.issues.at(i).detail.contains(QStringLiteral("10kV")) &&
                              report.issues.at(i).detail.contains(QStringLiteral("110kV")));
    }
    expect(flagged && report.issues.size() == 1,
           QStringLiteral("手工指定与接线不一致记为冲突，定位到该开关"));
    applyInferredVoltages(d, stationVoltages());
    expect(same(find(d, "B1")->voltageKv, 10.0), QStringLiteral("手工指定的不被识别结果改写"));

    // 只有手工、没有库里的：手工的值传给整段。
    CanvasSceneData plain = station();
    find(plain, "BUS110")->voltageAuto = false;
    find(plain, "BUS110")->voltageKv = 220.0;
    find(plain, "BUS110")->equipId = 0;
    find(plain, "LINE1")->equipId = 0;
    const VoltageReport manualOnly = inferVoltages(plain, stationVoltages());
    expect(side(manualOnly.results.value("B1").high, 220.0, VoltageSource::Wiring,
                QStringLiteral("BUS110")) &&
               side(manualOnly.results.value("LA1").high, 220.0, VoltageSource::Position),
           QStringLiteral("手工指定的母线电压沿接线传开"));

    // 手工指定与所关联设备在库里的电压不同。
    CanvasSceneData own = station();
    find(own, "BUS35")->voltageAuto = false;
    find(own, "BUS35")->voltageKv = 20.0;
    const VoltageReport ownReport = inferVoltages(own, stationVoltages());
    bool ownFlagged = false;
    for (int i = 0; i < ownReport.issues.size(); ++i) {
        ownFlagged = ownFlagged || (ownReport.issues.at(i).elementId == QLatin1String("BUS35") &&
                                    ownReport.issues.at(i).detail.contains(QStringLiteral("库里")));
    }
    expect(ownFlagged, QStringLiteral("手工指定与库里不同记为冲突"));
}

void checkConflict() {
    CanvasSceneData d = station();
    find(d, "B3")->equipId = 4;
    EquipVoltageMap map = stationVoltages();
    map.insert(4, 10.0);
    const VoltageReport report = inferVoltages(d, map);
    QStringList flagged;
    for (int i = 0; i < report.issues.size(); ++i) {
        flagged << report.issues.at(i).elementId;
    }
    expect(flagged == QStringList() << QStringLiteral("BUS35") << QStringLiteral("B3") &&
               report.issues.last().detail.contains(QStringLiteral("10kV")) &&
               report.issues.last().detail.contains(QStringLiteral("35kV母线")),
           QStringLiteral("一段里库里的电压一样多、不一致：两个都记为冲突：") +
               flagged.join(QLatin1Char(',')));
    expect(side(report.results.value("B3").high, 10.0, VoltageSource::Equipment) &&
               side(report.results.value("D1").high, 35.0, VoltageSource::Wiring),
           QStringLiteral("冲突时开关自己按库里的，别的按整段的"));
}

void checkEditor() {
    CanvasSceneData d;
    d.ensureDefaultLayers();
    CanvasElement bus =
        symbol(QStringLiteral("BUS"), QStringLiteral("母线"), sym::SymbolKindBusbar, 0.0, 0.0);
    bus.equipId = 1;
    CanvasElement breaker =
        symbol(QStringLiteral("CB"), QStringLiteral("101"), sym::SymbolKindBreaker, 300.0, 200.0);
    breaker.voltageKv = 35.0;
    d.elements() << bus << breaker;
    const EquipVoltageMap map = stationVoltages();
    SceneEditor editor(&d);
    editor.setAfterEdit([map](CanvasSceneData &data) { return applyInferredVoltages(data, map); });
    const bool added = editor.edit(QStringLiteral("连线"), [](CanvasSceneData &data) -> int {
        data.wires() << wire(QStringLiteral("BUS"), 7, QStringLiteral("CB"), 0);
        return 1;
    });
    expect(added && same(find(d, "CB")->voltageKv, 110.0) && same(find(d, "BUS")->voltageKv, 110.0),
           QStringLiteral("连线后开关按接线取 110kV"));
    editor.undoStack()->undo();
    expect(d.wires().isEmpty() && same(find(d, "CB")->voltageKv, 35.0),
           QStringLiteral("撤销连线，电压一起回到原来的"));
    editor.undoStack()->redo();
    expect(same(find(d, "CB")->voltageKv, 110.0), QStringLiteral("重做连线，电压一起回来"));
    expect(editor.undoStack()->count() == 1, QStringLiteral("识别与修改同在一条撤销记录里"));
}

/* 把单图元画面的内容改成第 12 版：去掉元素末尾第 13 版的两个标志和之后各版加的字段（第 16 版
 * 有没有图表配置一个字节、第 17 版控件连接两个 32 位整数、第 18 版绕组接线三个 32 位整数、
 * 第 19 版双网两个 64 位遥信号和一个空的型号字符串、第 20 版辅助遥测号和量程各 8 字节、
 * 第 21 版线条两端吸附的图元（空字符串）和端子号各 4 字节、第 23 版图片（空的，4 字节）），版本号
 * 改成 12。以后再加字段时这里跟着加。 */
QByteArray asVersion12(const CanvasElement &element) {
    CanvasSceneData empty;
    const int tail = empty.toQtContent().size() - 16;  // 魔数、版本、图层数、图元数之后的部分
    const int after13 = 1 + 4 + 4 + 4 * 3 + 8 + 8 + 4 + 8 + 8 + 4 * 4 + 4;
    CanvasSceneData one;
    one.elements() << element;
    QByteArray bytes = one.toQtContent();
    bytes.remove(bytes.size() - tail - after13 - 2, after13 + 2);
    QDataStream stream(&bytes, QIODevice::ReadWrite);
    stream.setVersion(QDataStream::Qt_5_0);
    stream.device()->seek(4);
    stream << quint32(12);
    return bytes;
}

void checkFormat() {
    CanvasSceneData d;
    CanvasElement t =
        symbol(QStringLiteral("T"), QStringLiteral("主变"), sym::SymbolKindTransformer2, 0.0, 0.0);
    t.voltageKv = 110.0;
    t.voltageAuto = false;
    t.lowVoltageKv = 35.0;
    t.lowVoltageAuto = true;
    d.elements() << t;
    CanvasSceneData back;
    QString error;
    expect(back.loadFromQtContent(d.toQtContent(), &error) && back.elements().size() == 1 &&
               !back.elements().first().voltageAuto && back.elements().first().lowVoltageAuto,
           QStringLiteral("第 13 版的自动、手工标志读回：") + error);

    CanvasElement set = t;
    set.lowVoltageKv = 0.0;
    CanvasSceneData old;
    expect(old.loadFromQtContent(asVersion12(set), &error) && old.elements().size() == 1 &&
               !old.elements().first().voltageAuto && old.elements().first().lowVoltageAuto &&
               same(old.elements().first().voltageKv, 110.0),
           QStringLiteral("第 12 版：设过电压的按手工，没设的按自动：") + error);
    CanvasElement unset =
        symbol(QStringLiteral("CB"), QStringLiteral("101"), sym::SymbolKindBreaker, 0.0, 0.0);
    unset.voltageAuto = false;
    expect(old.loadFromQtContent(asVersion12(unset), &error) && old.elements().first().voltageAuto,
           QStringLiteral("第 12 版没设电压的按自动"));
}

/* ---- 组态工具 ---- */

bool buildDatabase(const QString &driver, const QString &schema, const QString &dir,
                   arp::db::Database *db, QString *error) {
    const QString ini = dir + QStringLiteral("/voltage.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/voltage.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    if (!db->loadFromIni(ini, error) || !db->open(error) ||
        !db->execScript(schema, &statements, error)) {
        return false;
    }
    const char *const rows[] = {
        "INSERT INTO \"STDVOLTAGETYPE\" (\"VOLTAGEID\", \"VOLTAGENAME\") VALUES (1, '110kV')",
        "INSERT INTO \"STDVOLTAGETYPE\" (\"VOLTAGEID\", \"VOLTAGENAME\") VALUES (2, '35kV')",
        "INSERT INTO \"CFGSITE\" (\"SITEID\", \"SITENAME\", \"SITETYPE\") VALUES (1, '合成站', 1)",
        "INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", \"ABNORMALFLASHFLAG\") "
        "VALUES (1, '主变间隔', 1, 0)",
        "INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\", \"EQUIPTYPE\", "
        "\"VOLTID\") "
        "VALUES (1, '110kV母线', 1, 6, 1)",
        "INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\", \"EQUIPTYPE\", "
        "\"VOLTID\") "
        "VALUES (2, '35kV母线', 1, 6, 2)",
        "INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\", \"EQUIPTYPE\") "
        "VALUES (3, '无电压设备', 1, 1)"};
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        if (!db->exec(QString::fromUtf8(rows[i]), error)) {
            return false;
        }
    }
    return true;
}

const CanvasElement *element(PicturePage *page, const QString &id) {
    return find(page->document()->sceneData(), id);
}

bool loggedWithLocation(const arp::studio::MessageLog &log, const QString &pageKey,
                        const QString &objectKey, const QString &text) {
    for (int i = 0; i < log.rowCount(); ++i) {
        const arp::studio::MessageEntry &entry = log.entry(i);
        if (entry.pageKey == pageKey && entry.objectKey == objectKey && entry.text.contains(text)) {
            return true;
        }
    }
    return false;
}

void checkStudio(const QString &driver, const QString &schema) {
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!dir.isValid() || !buildDatabase(driver, schema, dir.path(), &db, &error)) {
        expect(false, QStringLiteral("建临时库：") + error);
        return;
    }
    arp::studio::StudioStore store;
    arp::studio::MessageLog log;
    expect(store.attach(&db, &error), QStringLiteral("组态缓存接库：") + error);
    arp::studio::StudioContext context(&store, &log);

    const EquipVoltageMap voltages = StorePointCatalog(&store).equipVoltages();
    expect(voltages.size() == 2 && same(voltages.value(1), 110.0) && same(voltages.value(2), 35.0),
           QStringLiteral("设备电压从库里取：%1 台").arg(voltages.size()));

    qint64 picId = 0;
    expect(PictureRepository::of(&context)->create(QStringLiteral("电压识别"), 1, &picId, &error),
           QStringLiteral("新建画面：") + error);
    PicturePage page(picId, &context);
    page.setEditable(true);
    expect(page.isLoaded() && !page.isModified(), QStringLiteral("新画面打开时没有改动"));

    // 放一段母线并关联设备「110kV母线」（同属性窗里选设备）；从图元库拖断路器（选的 35kV），
    // 再连到母线下侧分接。
    const QString busId =
        page.insertSymbol(sym::SymbolKindBusbar, QStringLiteral("110kV母线"), QPointF(0.0, 0.0));
    const auto linkBus = [busId](CanvasSceneData &d) -> int {
        CanvasElement *bus = find(d, busId);
        if (bus == nullptr) {
            return 0;
        }
        bus->equipId = 1;
        return 1;
    };
    expect(!busId.isEmpty() && page.editor()->edit(QStringLiteral("关联设备"), linkBus),
           QStringLiteral("母线关联设备「110kV母线」"));
    expect(same(element(&page, busId)->voltageKv, 110.0) && element(&page, busId)->voltageAuto,
           QStringLiteral("母线按库里取 110kV"));
    const QString breakerId = page.insertSymbol(sym::SymbolKindBreaker, QStringLiteral("101"),
                                                QPointF(300.0, 200.0), 35.0);
    expect(!breakerId.isEmpty() && same(element(&page, breakerId)->voltageKv, 35.0),
           QStringLiteral("图元库拖来的断路器先按选的 35kV"));
    const int before = page.undoStack()->count();
    expect(page.editor()->edit(QStringLiteral("连线"),
                               [busId, breakerId](CanvasSceneData &d) -> int {
                                   d.wires() << wire(busId, 7, breakerId, 0);
                                   return 1;
                               }),
           QStringLiteral("连线"));
    expect(same(element(&page, breakerId)->voltageKv, 110.0) &&
               page.undoStack()->count() == before + 1,
           QStringLiteral("连到 110kV 母线后断路器按接线取 110kV"));

    // 属性窗：缺省「自动（按接线）」并显示识别结果。
    expect(page.showElementProperties(breakerId), QStringLiteral("打开断路器属性窗"));
    ElementDialog *dialog = page.findChild<ElementDialog *>();
    QComboBox *combo = dialog == nullptr
                           ? nullptr
                           : dialog->findChild<QComboBox *>(QStringLiteral("device.voltage"));
    QLabel *hint = dialog == nullptr
                       ? nullptr
                       : dialog->findChild<QLabel *>(QStringLiteral("device.voltageHint"));
    expect(combo != nullptr && hint != nullptr && combo->currentIndex() == 0 &&
               combo->currentText() == QStringLiteral("自动（按接线）：110kV") &&
               hint->text().contains(QStringLiteral("110kV母线")),
           QStringLiteral("电压下拉缺省自动并显示 110kV：") +
               (combo == nullptr ? QString() : combo->currentText()) + QStringLiteral(" / ") +
               (hint == nullptr ? QString() : hint->text()));
    if (combo == nullptr || dialog == nullptr) {
        return;
    }

    // 手工指定 10kV：手工优先，冲突进关联检查和信息输出，带定位。
    combo->setCurrentIndex(combo->findData(10.0));
    expect(dialog->apply() && !element(&page, breakerId)->voltageAuto &&
               same(element(&page, breakerId)->voltageKv, 10.0),
           QStringLiteral("选 10kV 是手工指定"));
    expect(combo->itemText(0) == QStringLiteral("自动（按接线）：110kV") &&
               hint->text().contains(QStringLiteral("手工指定")) &&
               hint->text().contains(QStringLiteral("与接线不一致")),
           QStringLiteral("手工指定后仍显示按接线的结果和冲突：") + hint->text());
    expect(page.checkAssociations(true) >= 1 &&
               loggedWithLocation(log, page.pageKey(), breakerId, QStringLiteral("电压等级不一致")),
           QStringLiteral("电压冲突写进信息输出，双击定位到断路器"));
    // 画布按修改重建图元是排队进行的，先让事件循环转一圈。
    QApplication::processEvents();
    page.focusObject(breakerId);
    expect(page.selectedElements() == QStringList() << breakerId, QStringLiteral("定位选中断路器"));

    combo->setCurrentIndex(0);
    expect(dialog->apply() && element(&page, breakerId)->voltageAuto &&
               same(element(&page, breakerId)->voltageKv, 110.0),
           QStringLiteral("改回自动，按接线取 110kV"));

    // 关联设备在属性窗「设备」一栏选（导航设备页签只放图元库）：「选择…」按厂站、间隔列出设备，
    // 选「35kV母线」后名称和间隔显示出来，应用后写进图元；「清除」去掉关联。
    QLineEdit *equip = dialog->findChild<QLineEdit *>(QStringLiteral("device.equip"));
    QPushButton *pick = dialog->findChild<QPushButton *>(QStringLiteral("device.equip.pick"));
    QPushButton *clear = dialog->findChild<QPushButton *>(QStringLiteral("device.equip.clear"));
    expect(equip != nullptr && pick != nullptr && clear != nullptr && equip->text().isEmpty(),
           QStringLiteral("属性窗有关联设备一栏，断路器还没关联"));
    if (equip != nullptr && pick != nullptr && clear != nullptr) {
        pick->click();
        QApplication::processEvents();
        EquipPickerDialog *picker = dialog->findChild<EquipPickerDialog *>();
        expect(picker != nullptr && picker->isVisible() && picker->selectEquip(2) &&
                   picker->selectedEquip() == 2,
               QStringLiteral("选设备窗列出库里的设备，能选中 35kV 母线"));
        if (picker != nullptr) {
            picker->accept();
            QApplication::processEvents();
        }
        expect(!equip->text().isEmpty() && dialog->apply() &&
                   element(&page, breakerId)->equipId == 2,
               QStringLiteral("选好的设备显示名称，应用后写进图元：") + equip->text());
        clear->click();
        expect(equip->text().isEmpty() && dialog->apply() &&
                   element(&page, breakerId)->equipId == 0,
               QStringLiteral("清除后图元不再关联设备"));
    }
    dialog->close();

    // 库里把母线改成 35kV：打开的画面跟着重新识别，作为一条修改等保存。
    const int row =
        store.findRow(QStringLiteral("CFGEQUIP"), QStringLiteral("EQUIPID"), QStringLiteral("1"));
    QHash<QString, QString> cells;
    cells.insert(QStringLiteral("VOLTID"), QStringLiteral("2"));
    expect(row >= 0 && store.updateCells(QStringLiteral("CFGEQUIP"), row, cells, &error),
           QStringLiteral("改设备电压：") + error);
    expect(same(element(&page, busId)->voltageKv, 35.0) &&
               same(element(&page, breakerId)->voltageKv, 35.0) && page.isModified() &&
               loggedWithLocation(log, page.pageKey(), QString(), QStringLiteral("重新识别")),
           QStringLiteral("库里改了设备电压，画面跟着重新识别"));
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);
    const QStringList args = app.arguments();
    if (args.size() == 2 && args.at(1) == QLatin1String("--help")) {
        out() << QStringLiteral(
            "用法：arp_canvas_voltage_check <SQLite 驱动库> <建库脚本>\n"
            "核对图元电压等级自动识别：名称解析、按接线传播、遇变压器为止、按位置、手工优先、冲突、"
            "\n"
            "撤销；组态工具里从库取设备电压、属性窗的「自动（按接线）」、关联检查和库里改了电压。"
            "\n");
        return 0;
    }
    if (args.size() == 2 && args.at(1) == QLatin1String("--version")) {
        out() << kProgram << QStringLiteral(" ") << QString::fromLatin1(ARP_CORE_VERSION_STRING)
              << QStringLiteral("\n");
        return 0;
    }
    if (args.size() != 3) {
        err() << kProgram
              << QStringLiteral(": 要两个参数：SQLite 驱动库和建库脚本（用 --help 查看用法）\n");
        return 2;
    }
    checkParse();
    checkInference();
    checkStationTransformers();
    checkManual();
    checkConflict();
    checkEditor();
    checkFormat();
    checkStudio(args.at(1), args.at(2));
    out() << kProgram << QStringLiteral(": %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}
