#include "sample_layout.h"

#include "arp/canvas/wiring_scene.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"

#include <QMap>

namespace arp {
namespace canvas {

namespace {

// 版面按 docs/ui/sld-style.md 第 9 节，画面 1920 × 1000（2026-11-30 按新的缺省尺寸重排）：
// 110 kV 出线、主变、501 进线从上到下排在母线 3 号上侧分接的正上方；35 kV 母线横贯画面；
// 8 个间隔在母线下方每 220 一个，等距排列。坐标是图元的中心 x 与上沿 y；图元宽按种类的缺省尺寸
// （断路器、刀闸 56，手车 64，接地刀闸、PT、避雷器 48，主变 72），连线的竖直段都在整数格上。

// 母线：左端 x、上沿 y、长度。长 1760 时上下各 8 个分接，间距 220，分接中心 x = 80 + 110 + 220k。
const qreal kBusX = 80.0;
const qreal kBusY = 530.0;
const qreal kBusLength = 1760.0;

// 母线下方的间隔：断路器（手车）的上沿，下面一排分支（接地刀闸、避雷器、PT），馈线箭头。
const qreal kBayBreakerY = 560.0;
const qreal kBayBranchY = 650.0;
const qreal kBayFeederY = 730.0;
// 分支设备（接地刀闸放右、避雷器放左）中心离间隔中线的横向距离：接地刀闸的编号写在它右边，
// 到下一个间隔左边的避雷器还空 10。
const qreal kBranchRight = 56.0;
const qreal kBranchLeft = 56.0;

// 母线上方：110 kV 链的中心 x 与各级上沿 y。左边一列是接地刀闸，右边一列是避雷器、PT 和 84420。
const qreal kUpperX = 850.0;
const qreal kLineY = 56.0;
const qreal kDs8442Y = 136.0;
const qreal kCb844Y = 212.0;
const qreal kDs8441Y = 288.0;
const qreal kMainY = 364.0;
const qreal kIncomingY = 452.0;
const qreal kUpperLeft = 150.0;
const qreal kUpperRight = 110.0;

struct Spot {
    const char *key;
    qreal centerX;
    qreal top;
};

qreal tapCenterX(int tap)
{
    const int n = NodeGraphicsItem::busTapCount(kBusLength);
    return kBusX + kBusLength * (tap + 0.5) / n;
}

// 下侧第 tap 个分接的端口号；上侧同理。端口 0、1 是母线两端。
int bottomTapPort(int tap)
{
    return 2 + NodeGraphicsItem::busTapCount(kBusLength) + tap;
}

int topTapPort(int tap)
{
    return 2 + tap;
}

// 母线下方的间隔，从左到右占用下侧分接 0～7。
struct BayTap {
    const char *firstKey;  // 接母线的设备
    int tap;
};

const BayTap kBottomBays[] = {
    {"503", 0}, {"505", 1}, {"507", 2}, {"509", 3}, {"511", 4},
    {"513", 5}, {"5003", 6}, {"515", 7},
};

// 上侧 3 号分接接 501 进线（主变低压侧），正对 110 kV 链。
const int kIncomingTap = 3;

double voltageOf(const QString &key)
{
    static const char *const k110[] = {"LINE110", "PT110", "LA110", "8440", "8442", "844",
                                       "84420", "8441", "84410", "84400", "MAIN1"};
    for (unsigned i = 0; i < sizeof(k110) / sizeof(k110[0]); ++i) {
        if (key == QLatin1String(k110[i])) {
            return 110.0;
        }
    }
    if (key == QLatin1String("FDR_400V")) {
        return 0.4;
    }
    return 35.0;
}

bool isHandcart(const QString &key)
{
    static const char *const keys[] = {"501", "503", "505", "507", "509", "511", "513", "515"};
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        if (key == QLatin1String(keys[i])) {
            return true;
        }
    }
    return false;
}

QList<Spot> spots()
{
    QList<Spot> s;
    // 母线上方：110 kV 出线到主变，再经 501 进线接母线。左列接地刀闸，右列避雷器、PT、84420。
    s << Spot{"LINE110", kUpperX, kLineY};
    s << Spot{"8440", kUpperX - kUpperLeft, 120.0};
    s << Spot{"LA110", kUpperX + kUpperRight, 120.0};
    s << Spot{"PT110", kUpperX + kUpperRight + 80.0, 120.0};
    s << Spot{"8442", kUpperX, kDs8442Y};
    s << Spot{"84420", kUpperX + kUpperRight, 200.0};
    s << Spot{"84400", kUpperX - kUpperLeft, 220.0};
    s << Spot{"844", kUpperX, kCb844Y};
    s << Spot{"84410", kUpperX - kUpperLeft, 296.0};
    s << Spot{"8441", kUpperX, kDs8441Y};
    s << Spot{"MAIN1", kUpperX, kMainY};
    s << Spot{"501", tapCenterX(kIncomingTap), kIncomingY};

    // 光伏集电线：断路器、馈线箭头在中线上，接地刀闸在右、避雷器在左。#5 的避雷器、馈线是画面
    // 上补的示意（没有设备号）。
    static const char *const breakers[] = {"503", "505", "507", "509", "511"};
    static const char *const earths[] = {"5030", "5050", "5070", "5090", "5110"};
    static const char *const arresters[] = {"LA_C1", "LA_C2", "LA_C3", "LA_C4", "LA_C5"};
    static const char *const feeders[] = {"FDR_C1", "FDR_C2", "FDR_C3", "FDR_C4", "FDR_C5"};
    for (int i = 0; i < 5; ++i) {
        const qreal cx = tapCenterX(i);
        s << Spot{breakers[i], cx, kBayBreakerY};
        s << Spot{earths[i], cx + kBranchRight, kBayBranchY};
        s << Spot{arresters[i], cx - kBranchLeft, kBayBranchY};
        s << Spot{feeders[i], cx, kBayFeederY};
    }

    // #1 SVG：513 → 5130 → 5133 → 5135 → SVG 本体，51330 在 5133 下方右侧。
    const qreal svgX = tapCenterX(5);
    s << Spot{"513", svgX, kBayBreakerY};
    s << Spot{"5130", svgX, 640.0};
    s << Spot{"5133", svgX, 704.0};
    // 51330 再往右让出 5135 的编号。
    s << Spot{"51330", svgX + 100.0, 768.0};
    s << Spot{"5135", svgX, 768.0};
    s << Spot{"SVG1", svgX, 840.0};

    // 35 kV 母线 PT：5003 → PT，避雷器在左侧分支。
    const qreal ptX = tapCenterX(6);
    s << Spot{"5003", ptX, kBayBreakerY};
    s << Spot{"PT35", ptX, 640.0};
    s << Spot{"LA35", ptX - kBranchLeft, 640.0};

    // #1 接地站用变：515 → 站用变 → 400V 出口，5150 在 515 下方右侧（编号写在它右边）。
    const qreal stX = tapCenterX(7);
    s << Spot{"515", stX, kBayBreakerY};
    s << Spot{"5150", stX + kBranchRight, 640.0};
    s << Spot{"TR1", stX, 680.0};
    s << Spot{"FDR_400V", stX, 768.0};
    return s;
}

/* 图元在画面上的宽：设成手车的断路器按手车开关的缺省尺寸（同 NodeGraphicsItem::symbolRect）。 */
qreal widthOf(const CanvasElement &e)
{
    symbols::SymbolKind kind = static_cast<symbols::SymbolKind>(e.graId);
    if (e.handcart && symbols::SymbolKindTable::baseKind(e.graId) == symbols::SymbolKindBreaker) {
        kind = symbols::SymbolKindHandcart;
    }
    return symbols::SymbolKindTable::info(kind).size.width();
}

} // namespace

qreal sampleBayCenterX(int tap)
{
    return tapCenterX(tap);
}

void applySampleLayout(CanvasSceneData *data, const std::function<QString(const QString &)> &idOf)
{
    if (data == nullptr) {
        return;
    }
    QMap<QString, QString> keyOfId;
    QList<CanvasElement> &elements = data->elements();
    const QList<Spot> placed = spots();
    for (int i = 0; i < placed.size(); ++i) {
        const QString key = QString::fromLatin1(placed.at(i).key);
        keyOfId.insert(idOf(key), key);
    }
    const QString busId = idOf(QStringLiteral("BUS35"));
    keyOfId.insert(busId, QStringLiteral("BUS35"));

    for (int i = 0; i < elements.size(); ++i) {
        CanvasElement &e = elements[i];
        if (!keyOfId.contains(e.id)) {
            continue;
        }
        const QString key = keyOfId.value(e.id);
        e.voltageKv = voltageOf(key);
        e.handcart = isHandcart(key);
        if (key == QLatin1String("MAIN1")) {
            e.lowVoltageKv = 35.0;
        } else if (key == QLatin1String("TR1")) {
            e.lowVoltageKv = 0.4;
        }
        // 变压器各侧的接线方式同组态新放的缺省（#1 主变 YN/Δ）。#1 接地站用变要给 35 kV 系统引出
        // 中性点，高压侧不能是 Δ：现场多是 ZN 曲折接线，图元没有 Z，按 YN 画；低压 400 V 是 yn。
        int windings[3];
        symbols::SymbolRenderer::defaultWindings(static_cast<symbols::SymbolKind>(e.graId),
                                                 windings);
        if (key == QLatin1String("TR1")) {
            windings[0] = symbols::WindingYn;
        }
        if (windings[0] != symbols::WindingNone) {
            e.windingHigh = windings[0];
            e.windingMiddle = windings[1];
            e.windingLow = windings[2];
        }
        if (key == QLatin1String("LINE110")) {
            // 线路名写在线路箭头右边的文字上（mock_canvas_data.cpp），图元本身不标名。
            e.label.clear();
        }
        if (key == QLatin1String("BUS35")) {
            e.x = kBusX;
            e.y = kBusY;
            e.length = kBusLength;
            continue;
        }
        for (int s = 0; s < placed.size(); ++s) {
            if (key == QLatin1String(placed.at(s).key)) {
                e.x = placed.at(s).centerX - widthOf(e) / 2.0;
                e.y = placed.at(s).top;
                break;
            }
        }
    }

    // 接母线的连线改用对准各间隔的分接。
    QMap<QString, int> tapOfFirst;
    for (unsigned i = 0; i < sizeof(kBottomBays) / sizeof(kBottomBays[0]); ++i) {
        tapOfFirst.insert(idOf(QString::fromLatin1(kBottomBays[i].firstKey)), bottomTapPort(kBottomBays[i].tap));
    }
    tapOfFirst.insert(idOf(QStringLiteral("501")), topTapPort(kIncomingTap));
    QList<CanvasWire> &wires = data->wires();
    for (int i = 0; i < wires.size(); ++i) {
        CanvasWire &w = wires[i];
        if (w.fromElementId == busId && tapOfFirst.contains(w.toElementId)) {
            w.fromPort = tapOfFirst.value(w.toElementId);
        } else if (w.toElementId == busId && tapOfFirst.contains(w.fromElementId)) {
            w.toPort = tapOfFirst.value(w.fromElementId);
        }
    }
    data->props().width = 1920.0;
    data->props().height = 1000.0;
}

} // namespace canvas
} // namespace arp
