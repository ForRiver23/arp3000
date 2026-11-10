#include "arp_canvas/mock_canvas_data.h"

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp_canvas/canvas_i18n.h"

#include <QStringList>
#include <QUuid>

namespace sym = arp::symbols;

namespace arp {
namespace canvas {

namespace {

// 合成样例：一座 110/10 kV 变电站的示意，只为演示图元与连线，不对应任何现场站。
// 布局：母线长 480（图元默认长度），两段母线各占一侧，中间留 120 作为分段联络的走线位置。
// 竖向元件的端口：0 为上，1 为下。母线端口：0 左端，1 右端，2 到 6 为上侧分接，7 到 11 为下侧分接，
// 分接点依次取 0.1、0.3、0.5、0.7、0.9 处。

const qreal kBus110Top = 240.0;
const qreal kBus10Top = 624.0;
const qreal kBusHeight = 12.0;
const qreal kBusILeft = -540.0;
const qreal kBusIILeft = 60.0;
const qreal kColumnLeft = -300.0;
const qreal kColumnRight = 300.0;
const qreal kColumnTie = 0.0;
const qreal kGap = 12.0;
// 110 kV 分段的走线从母线下方起排，离开母线一段距离，避免与母线端口的伸出段挤在一起。
const qreal kTieOffset = 22.0;

const int kPortTop = 0;
const int kPortBottom = 1;
const int kBusRightPort = 1;
const int kBusTopMid = 4;
const int kBusBottomFirst = 7;
const int kBusBottomMid = 9;

struct ChainItem {
    sym::SymbolKind kind;
    QString kindName;
    QString label;
};

ChainItem item(sym::SymbolKind kind, const QString &kindName, const QString &label)
{
    ChainItem c;
    c.kind = kind;
    c.kindName = kindName;
    c.label = label;
    return c;
}

class SampleBuilder {
public:
    explicit SampleBuilder(CanvasSceneData *data)
        : m_data(data), m_layerId(data->layers().first().id), m_serial(0)
    {
    }

    // 竖向元件，cx 为中心横坐标，top 为顶边。返回元素 id。
    QString vertical(sym::SymbolKind kind, const QString &kindName, const QString &label, qreal cx, qreal top)
    {
        const sym::SymbolKindInfo info = sym::SymbolKindTable::info(kind);
        return add(kind, kindName, label, cx - info.size.width() / 2.0, top);
    }

    // 母线，left 为左端，top 为顶边。
    QString bus(const QString &kindName, const QString &label, qreal left, qreal top)
    {
        return add(sym::SymbolKindBusbar, kindName, label, left, top);
    }

    // 竖向串联：相邻元件留 12 的间隔，自上而下排列，把元素 id 依次放进 ids。
    void chain(qreal cx, qreal top, const QList<ChainItem> &items, QStringList *ids)
    {
        qreal y = top;
        for (int i = 0; i < items.size(); ++i) {
            const ChainItem &c = items.at(i);
            ids->append(vertical(c.kind, c.kindName, c.label, cx, y));
            y += sym::SymbolKindTable::info(c.kind).size.height() + kGap;
        }
    }

    void wire(const QString &fromId, int fromPort, const QString &toId, int toPort)
    {
        CanvasWire w;
        w.id = QString::fromLatin1("wire-%1").arg(++m_serial);
        w.layerId = m_layerId;
        w.fromElementId = fromId;
        w.fromPort = fromPort;
        w.toElementId = toId;
        w.toPort = toPort;
        m_data->wires().append(w);
    }

    // 按顺序把相邻元件连起来。
    void wireChain(const QStringList &ids)
    {
        for (int i = 0; i + 1 < ids.size(); ++i) {
            wire(ids.at(i), kPortBottom, ids.at(i + 1), kPortTop);
        }
    }

private:
    QString add(sym::SymbolKind kind, const QString &kindName, const QString &label, qreal x, qreal y)
    {
        CanvasElement e;
        e.id = QString::fromLatin1("el-%1-%2").arg(static_cast<int>(kind)).arg(++m_serial);
        e.layerId = m_layerId;
        e.kind = kindName;
        e.label = label;
        e.graId = static_cast<qint64>(kind);
        e.x = x;
        e.y = y;
        m_data->elements().append(e);
        return e.id;
    }

    CanvasSceneData *m_data;
    QString m_layerId;
    int m_serial;
};

} // namespace

void MockCanvasData::fillSamplePointTables(QList<RtAnalogRow> *analog,
                                           QList<RtDigitalRow> *digital,
                                           QList<RtControlRow> *control,
                                           QList<RtPowerRow> *power,
                                           QList<ArpSetRow> *set)
{
    if (analog != 0) {
        analog->clear();
        RtAnalogRow row;
        row.YCSIGNALID = 10001;
        row.YCSIGNALNAME = canvasTr("示例遥测A");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        analog->append(row);
        row.YCSIGNALID = 10002;
        row.YCSIGNALNAME = canvasTr("示例遥测B");
        row.POINTID = 2;
        analog->append(row);
    }
    if (digital != 0) {
        digital->clear();
        RtDigitalRow row;
        row.YXSIGNALID = 20001;
        row.YXSIGNALNAME = canvasTr("示例遥信 合位");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        digital->append(row);
    }
    if (control != 0) {
        control->clear();
        RtControlRow row;
        row.CTRLSIGNALID = 30001;
        row.CTRLSIGNALNAME = canvasTr("示例遥控 跳闸");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        control->append(row);
    }
    if (power != 0) {
        power->clear();
        RtPowerRow row;
        row.YMSIGNALID = 40001;
        row.YMSIGNALNAME = canvasTr("示例遥脉 电量");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        power->append(row);
    }
    if (set != 0) {
        set->clear();
        ArpSetRow row;
        row.YSSIGNALID = 50001;
        row.YSSIGNALNAME = canvasTr("示例遥设");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        set->append(row);
    }
}

void MockCanvasData::fillSampleDocument(CanvasDocument *document)
{
    if (document == 0) {
        return;
    }

    PicFileInfo pic;
    pic.picId = 9001;
    pic.picFileName = QString::fromLatin1("wiring_demo.wir");
    pic.picVersionInfo = QString::fromLatin1("v1");
    pic.lastSaveTime = QDateTime::currentDateTimeUtc();
    pic.siteId = 1;
    pic.picType = 1;

    SceneFileInfo scene;
    scene.picId = pic.picId;
    scene.picName = canvasTr("示例主接线图");
    scene.remark = canvasTr("合成样例，不对应任何现场站");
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
    const qreal busBottom = kBus110Top + kBusHeight;
    const qreal stationTop = busBottom + kGap;

    // 110 kV 母线 I、II 段。
    const QString bus110I = b.bus(canvasTr("母线"), canvasTr("110kV I段"), kBusILeft, kBus110Top);
    const QString bus110II = b.bus(canvasTr("母线"), canvasTr("110kV II段"), kBusIILeft, kBus110Top);

    // 两回 110 kV 进线：馈线（箭头指向站内）、隔离开关、断路器、隔离开关，接到母线上侧分接。
    QStringList line1;
    b.chain(kColumnLeft, 0.0,
            QList<ChainItem>()
                << item(sym::SymbolKindFeeder, canvasTr("馈线"), canvasTr("110kV 进线1"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS11"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF11"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS12")),
            &line1);
    b.wireChain(line1);
    b.wire(line1.last(), kPortBottom, bus110I, kBusTopMid);

    QStringList line2;
    b.chain(kColumnRight, 0.0,
            QList<ChainItem>()
                << item(sym::SymbolKindFeeder, canvasTr("馈线"), canvasTr("110kV 进线2"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS21"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF21"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS22")),
            &line2);
    b.wireChain(line2);
    b.wire(line2.last(), kPortBottom, bus110II, kBusTopMid);

    // 110 kV 分段：母线 I 右端向下经隔离开关、断路器、隔离开关，连到母线 II 下侧分接。
    QStringList tie110;
    b.chain(kColumnTie, kBus110Top + kTieOffset,
            QList<ChainItem>()
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS31"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF31"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS32")),
            &tie110);
    b.wire(bus110I, kBusRightPort, tie110.first(), kPortTop);
    b.wireChain(tie110);
    b.wire(tie110.last(), kPortBottom, bus110II, kBusBottomFirst);

    // 两台主变。各自从 110 kV 母线下侧分接，经隔离开关、断路器、电流互感器接入变压器，
    // 低压侧经断路器、隔离开关接到 10 kV 母线上侧分接。
    QStringList t1;
    b.chain(kColumnLeft, stationTop,
            QList<ChainItem>()
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS41"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF41"))
                << item(sym::SymbolKindCurrentTransformer, canvasTr("电流互感器"), canvasTr("TA1"))
                << item(sym::SymbolKindTransformer2, canvasTr("双绕组变压器"), canvasTr("T1 110/10kV"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF4L"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS4L")),
            &t1);
    b.wire(bus110I, kBusBottomMid, t1.first(), kPortTop);
    b.wireChain(t1);

    QStringList t2;
    b.chain(kColumnRight, stationTop,
            QList<ChainItem>()
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS51"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF51"))
                << item(sym::SymbolKindCurrentTransformer, canvasTr("电流互感器"), canvasTr("TA2"))
                << item(sym::SymbolKindTransformer2, canvasTr("双绕组变压器"), canvasTr("T2 110/10kV"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF5L"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS5L")),
            &t2);
    b.wire(bus110II, kBusBottomMid, t2.first(), kPortTop);
    b.wireChain(t2);

    // 10 kV 母线 I、II 段。
    const qreal bus10Bottom = kBus10Top + kBusHeight;
    const qreal feederTop = bus10Bottom + kGap;
    const QString bus10I = b.bus(canvasTr("母线"), canvasTr("10kV I段"), kBusILeft, kBus10Top);
    const QString bus10II = b.bus(canvasTr("母线"), canvasTr("10kV II段"), kBusIILeft, kBus10Top);
    b.wire(t1.last(), kPortBottom, bus10I, kBusTopMid);
    b.wire(t2.last(), kPortBottom, bus10II, kBusTopMid);

    // 10 kV 分段。
    QStringList tie10;
    b.chain(kColumnTie, feederTop,
            QList<ChainItem>()
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS61"))
                << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF61"))
                << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS62")),
            &tie10);
    b.wire(bus10I, kBusRightPort, tie10.first(), kPortTop);
    b.wireChain(tie10);
    b.wire(tie10.last(), kPortBottom, bus10II, kBusBottomFirst);

    // 10 kV 出线：母线 I 三回加一组电容器，母线 II 四回。每回为隔离开关、断路器、馈线（或电容器）。
    struct Bay {
        qreal cx;
        bool onBusI;
        int port;
        bool capacitor;
        QString name;
    };
    const Bay bays[] = {
        {-492.0, true, kBusBottomFirst, false, QString::fromLatin1("1")},
        {-396.0, true, kBusBottomFirst + 1, false, QString::fromLatin1("2")},
        {-204.0, true, kBusBottomFirst + 3, true, QString::fromLatin1("C")},
        {-108.0, true, kBusBottomFirst + 4, false, QString::fromLatin1("3")},
        {204.0, false, kBusBottomFirst + 1, false, QString::fromLatin1("4")},
        {300.0, false, kBusBottomFirst + 2, false, QString::fromLatin1("5")},
        {396.0, false, kBusBottomFirst + 3, false, QString::fromLatin1("6")},
        {492.0, false, kBusBottomFirst + 4, false, QString::fromLatin1("7")},
    };
    const int bayCount = int(sizeof(bays) / sizeof(bays[0]));
    for (int i = 0; i < bayCount; ++i) {
        const Bay &bay = bays[i];
        const ChainItem last = bay.capacitor
            ? item(sym::SymbolKindCapacitor, canvasTr("电容器"), canvasTr("电容器组"))
            : item(sym::SymbolKindFeeder, canvasTr("馈线"), canvasTr("10kV 馈线") + bay.name);
        QStringList ids;
        b.chain(bay.cx, feederTop,
                QList<ChainItem>()
                    << item(sym::SymbolKindDisconnector, canvasTr("隔离开关"), canvasTr("QS") + bay.name)
                    << item(sym::SymbolKindBreaker, canvasTr("断路器"), canvasTr("QF") + bay.name)
                    << last,
                &ids);
        b.wire(bay.onBusI ? bus10I : bus10II, bay.port, ids.first(), kPortTop);
        b.wireChain(ids);
    }

    // 110 kV 进线 1 的断路器绑定遥信 20001（合位），样例绑点随图元保存。
    PointBinding binding;
    binding.elementId = line1.at(2);
    binding.tableKind = PointTableKind::RtDigital;
    binding.signalId = 20001;
    binding.signalName = canvasTr("示例遥信 合位");
    binding.pointId = 1;
    binding.equipId = 100;
    binding.unitId = 1001;
    binding.unitModelId = 501;
    data.setBinding(binding);

    pic.qtContent = data.toQtContent();

    QString error;
    document->loadFromRecords(pic, scene, engineer, &error);
}

} // namespace canvas
} // namespace arp
