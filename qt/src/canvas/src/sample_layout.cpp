#include "sample_layout.h"

#include "arp_canvas/wiring_scene.h"

#include <QMap>

namespace arp {
namespace canvas {

namespace {

// 版面按 docs/ui/sld-style.md 第 9 节：110 kV 出线、主变、501 进线从上到下排在母线中段上方；
// 35 kV 母线横贯画面；各间隔挂在母线下方等距排列。坐标是图元左上角，图元默认 48 × 48。
const qreal kSymbol = 48.0;
const qreal kHalf = kSymbol / 2.0;

// 母线：左端 x、上沿 y、长度。长度 1800 时上下各 9 个分接，间距 200，分接中心 x = 60 + 100 + 200k。
const qreal kBusX = 60.0;
const qreal kBusY = 600.0;
const qreal kBusLength = 1800.0;

// 母线下方的间隔：一排断路器的 y，以及其下各级设备的 y。
const qreal kBayBreakerY = 680.0;
const qreal kBayRow2Y = 770.0;
const qreal kBayRow3Y = 860.0;
const qreal kBayRow4Y = 950.0;
const qreal kBayRow5Y = 1040.0;
// 分支设备（接地刀闸、避雷器）相对间隔中心线的横向偏移。
const qreal kBranchNear = 46.0;
// 不标名称的分支（避雷器）或需要让出右侧名称位置的分支放到左侧。
const qreal kBranchLeft = 60.0;

// 母线上方：110 kV 链的中心 x 与各级 y。
const qreal kUpperX = 960.0;
const qreal kLineY = 100.0;
const qreal kDs8442Y = 180.0;
const qreal kCb844Y = 260.0;
const qreal kDs8441Y = 340.0;
const qreal kMainY = 420.0;
const qreal kIncomingY = 520.0;
const qreal kUpperSide = 96.0;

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

// 母线下方的间隔，按参考画面的次序从左到右占用下侧分接。
struct BayTap {
    const char *firstKey;  // 接母线的设备
    int tap;
};

const BayTap kBottomBays[] = {
    {"503", 0}, {"505", 1}, {"507", 2}, {"509", 3}, {"511", 4},
    {"513", 5}, {"5003", 6}, {"515", 8},
};

// 中段上方接 501 进线（主变低压侧）。
const int kIncomingTap = 4;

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
    // 母线上方：110 kV 出线到主变，再经 501 进线接母线。
    s << Spot{"LINE110", kUpperX, kLineY};
    s << Spot{"8440", kUpperX - kUpperSide, kLineY + 40.0};
    s << Spot{"LA110", kUpperX + kUpperSide, kLineY + 40.0};
    s << Spot{"PT110", kUpperX + kUpperSide + 64.0, kLineY + 40.0};
    s << Spot{"8442", kUpperX, kDs8442Y};
    s << Spot{"84420", kUpperX + kUpperSide, kDs8442Y + 40.0};
    s << Spot{"84400", kUpperX - kUpperSide, kCb844Y - 40.0};
    s << Spot{"844", kUpperX, kCb844Y};
    s << Spot{"84410", kUpperX - kUpperSide, kDs8441Y - 40.0};
    s << Spot{"8441", kUpperX, kDs8441Y};
    s << Spot{"MAIN1", kUpperX, kMainY};
    s << Spot{"501", tapCenterX(kIncomingTap), kIncomingY};

    // 光伏集电线：断路器、馈线箭头在中心线上，接地刀闸与避雷器在右侧分支。
    static const char *const breakers[] = {"503", "505", "507", "509", "511"};
    static const char *const earths[] = {"5030", "5050", "5070", "5090", "5110"};
    static const char *const arresters[] = {"LA_C1", "LA_C2", "LA_C3", "LA_C4", ""};
    static const char *const feeders[] = {"FDR_C1", "FDR_C2", "FDR_C3", "FDR_C4", ""};
    for (int i = 0; i < 5; ++i) {
        const qreal cx = tapCenterX(i);
        s << Spot{breakers[i], cx, kBayBreakerY};
        s << Spot{earths[i], cx + kBranchNear, kBayRow2Y};
        if (arresters[i][0] != '\0') {
            s << Spot{arresters[i], cx - kBranchLeft, kBayRow2Y};
        }
        if (feeders[i][0] != '\0') {
            s << Spot{feeders[i], cx, kBayRow3Y};
        }
    }

    // #1 SVG：513 → 5130 → 5133 → 5135 → SVG 本体，51330 在 5133 段右侧。
    const qreal svgX = tapCenterX(5);
    s << Spot{"513", svgX, kBayBreakerY};
    s << Spot{"5130", svgX, kBayRow2Y};
    s << Spot{"5133", svgX, kBayRow3Y};
    s << Spot{"51330", svgX + kBranchNear, kBayRow3Y + 40.0};
    s << Spot{"5135", svgX, kBayRow4Y};
    s << Spot{"SVG1", svgX, kBayRow5Y};

    // 35 kV 母线 PT：5003 → PT，避雷器在右侧分支。
    const qreal ptX = tapCenterX(6);
    s << Spot{"5003", ptX, kBayBreakerY};
    s << Spot{"PT35", ptX, kBayRow2Y};
    s << Spot{"LA35", ptX - kBranchLeft, kBayRow2Y};

    // #1 接地站用变：515 → 站用变 → 400V 出口，5150 在 515 下方右侧。
    // 站用变间隔隔一个分接，给母线 PT 的名称留出位置。
    const qreal stX = tapCenterX(8);
    s << Spot{"515", stX, kBayBreakerY};
    // 5150 的编号标在右侧，放远一些，避免压到站用变图形。
    s << Spot{"5150", stX - 2.0 * kBranchLeft - 10.0, kBayRow2Y};
    s << Spot{"TR1", stX, kBayRow2Y};
    s << Spot{"FDR_400V", stX, kBayRow3Y};
    return s;
}

} // namespace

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
        if (key == QLatin1String("LINE110")) {
            // 线路名按参考画面画在上方的「110kV出线」跳转按钮上，图元本身不标名。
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
                e.x = placed.at(s).centerX - kHalf;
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
}

} // namespace canvas
} // namespace arp
