// arp_symbols_gallery_check：图元库自检与对照图输出。
//
// 不带参数：检查种类表、每个种类在每个状态下都画出了图形、合红分绿、端子在包围盒内，
// 并检查样例主接线图（测试光伏电站）的图元数、连线数、点表行数、跳转按钮和端口号。
// 样例坐标按规范填 0，版面由视觉规范定，所以这里不检查图元重叠。通过返回 0，自己退出，不进入事件循环。
// --snap <目录>：另外输出 symbols_gallery.png（全部图元 × 全部状态，白底）、symbols_gallery_dark.png（黑底）
// main_wiring.png（样例主接线图）、overview.png（第 2 张示例画面「全站运行监视总览」）和 monitor.png
// （第 3 张示例画面「新能源与站控监视」），都按运行画面画，后两张按样例初值走一遍刷新器。
// 自检用 QT_QPA_PLATFORM=offscreen；截图用 QT_QPA_PLATFORM=windows，离屏平台没有字库。

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/canvas/document.h"
#include "arp/canvas/mock_data.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/canvas/wiring_view.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/realtime/live_data_source.h"
#include "arp/ui/metrics.h"
#include "arp/ui/symbol_colors.h"

#include <QApplication>
#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QImage>
#include <QLineF>
#include <QMap>
#include <QPainter>
#include <QPixmap>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

using arp::symbols::SymbolKind;
using arp::symbols::SymbolKindInfo;
using arp::symbols::SymbolKindTable;
using arp::symbols::SymbolLook;
using arp::symbols::SymbolRenderer;
using arp::symbols::SymbolState;

const char kProgram[] = "arp_symbols_gallery_check";

// 每个状态下要求的最少墨迹像素数。图形只画外框时达不到这个数。
const int kMinInkPixels = 30;
// 颜色判定的最少像素数。
const int kMinColorPixels = 10;
// 绘制时的放大倍数，让线宽和端子都有足够的像素。
const qreal kScale = 3.0;
const int kMargin = 12;

const SymbolState kAllStates[] = {
    SymbolState::Normal,
    SymbolState::Open,
    SymbolState::Closed,
    SymbolState::Indeterminate,
    SymbolState::Maintenance,
    SymbolState::CommBreak,
};
const int kStateCount = int(sizeof(kAllStates) / sizeof(kAllStates[0]));

QString stateName(SymbolState state)
{
    switch (state) {
    case SymbolState::Normal:
        return QString::fromUtf8("常态");
    case SymbolState::Open:
        return QString::fromUtf8("分");
    case SymbolState::Closed:
        return QString::fromUtf8("合");
    case SymbolState::Indeterminate:
        return QString::fromUtf8("不定");
    case SymbolState::Maintenance:
        return QString::fromUtf8("检修");
    case SymbolState::CommBreak:
        return QString::fromUtf8("通讯中断");
    }
    return QString();
}

// 有分、合、不定三个位置态的种类，合红分绿适用于它们。
bool hasPositionStates(const SymbolKindInfo &info)
{
    return info.stateCount == 3;
}

QTextStream &out()
{
    static QTextStream stream(stdout);
    static bool codecSet = false;
    if (!codecSet) {
        stream.setCodec("UTF-8");
        codecSet = true;
    }
    return stream;
}

QTextStream &err()
{
    static QTextStream stream(stderr);
    static bool codecSet = false;
    if (!codecSet) {
        stream.setCodec("UTF-8");
        codecSet = true;
    }
    return stream;
}

void fail(int *failures, const QString &message)
{
    ++(*failures);
    err() << kProgram << ": " << message << "\n";
    err().flush();
}

struct PixelCounts {
    int ink;
    int red;
    int green;
    int yellow;
    int magenta;
};

// 只统计区域内的像素，区域取图元矩形向内收 10%，避开外框和边界。
PixelCounts countPixels(const QImage &image, const QRectF &box)
{
    PixelCounts counts;
    counts.ink = 0;
    counts.red = 0;
    counts.green = 0;
    counts.yellow = 0;
    counts.magenta = 0;
    const QRectF inner = box.adjusted(box.width() * 0.1, box.height() * 0.1, -box.width() * 0.1, -box.height() * 0.1);
    const int x0 = int(std::floor(inner.left()));
    const int y0 = int(std::floor(inner.top()));
    const int x1 = int(std::ceil(inner.right()));
    const int y1 = int(std::ceil(inner.bottom()));
    for (int y = y0; y < y1 && y < image.height(); ++y) {
        for (int x = x0; x < x1 && x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            const int r = qRed(pixel);
            const int g = qGreen(pixel);
            const int b = qBlue(pixel);
            if (r >= 250 && g >= 250 && b >= 250) {
                continue;
            }
            ++counts.ink;
            if (r > 180 && g < 130 && b < 130 && r > g + 60) {
                ++counts.red;
            }
            if (g > 130 && r < 130 && b < 170 && g > r + 50) {
                ++counts.green;
            }
            if (r > 200 && g > 170 && b < 120) {
                ++counts.yellow;
            }
            if (r > 200 && b > 200 && g < 100) {
                ++counts.magenta;
            }
        }
    }
    return counts;
}

int terminalCountOf(const arp::canvas::Element &element, const SymbolKindInfo &info)
{
    const bool horizontal = info.size.width() >= 2.0 * info.size.height();
    if (element.length > 0.0 && horizontal && info.terminals.size() >= 2) {
        return 2 + 2 * arp::canvas::NodeGraphicsItem::busTapCount(element.length);
    }
    return info.terminals.size();
}

QImage renderKind(const SymbolKindInfo &info, SymbolState state, double voltageKv, QRectF *boxOut)
{
    const QSizeF size = info.size;
    const QSize imageSize(int(size.width() * kScale) + 2 * kMargin, int(size.height() * kScale) + 2 * kMargin);
    QImage image(imageSize, QImage::Format_RGB32);
    image.fill(Qt::white);
    const QRectF box(kMargin, kMargin, size.width() * kScale, size.height() * kScale);
    SymbolLook look;
    look.voltageKv = voltageKv;
    QPainter painter(&image);
    SymbolRenderer::paint(&painter, info.kind, state, box, look);
    painter.end();
    if (boxOut != nullptr) {
        *boxOut = box;
    }
    return image;
}

bool checkTable(int *failures)
{
    const QList<SymbolKindInfo> kinds = SymbolKindTable::all();
    const int before = *failures;
    for (int i = 0; i < kinds.size(); ++i) {
        const SymbolKindInfo &info = kinds.at(i);
        const QString id = QString::number(static_cast<int>(info.kind));
        if (info.kind == arp::symbols::SymbolKindNone) {
            fail(failures, QString::fromUtf8("种类表里有编号为 0 的项"));
            continue;
        }
        for (int j = 0; j < i; ++j) {
            if (kinds.at(j).kind == info.kind) {
                fail(failures, QString::fromUtf8("种类编号重复：") + id);
            }
        }
        if (info.name.isEmpty()) {
            fail(failures, QString::fromUtf8("种类没有名称：") + id);
        }
        if (info.size.width() <= 0.0 || info.size.height() <= 0.0) {
            fail(failures, QString::fromUtf8("默认尺寸不正确：") + id);
        }
        const bool positional = info.baseKind == arp::symbols::SymbolKindDisconnector ||
                                info.baseKind == arp::symbols::SymbolKindBreaker ||
                                info.baseKind == arp::symbols::SymbolKindEarthingSwitch ||
                                info.baseKind == arp::symbols::SymbolKindHandcart ||
                                info.baseKind == arp::symbols::SymbolKindLoadSwitch ||
                                info.kind == arp::symbols::SymbolKindSoftStrap ||
                                info.kind == arp::symbols::SymbolKindHardStrap ||
                                info.kind == arp::symbols::SymbolKindInterlock ||
                                info.kind == arp::symbols::SymbolKindInOut;
        if ((positional && info.stateCount != 3) || (!positional && info.stateCount != 1)) {
            fail(failures, QString::fromUtf8("状态数与种类不符：") + id);
        }
        // 形状图元的 GRATYPE 与 GRAID 同值；横向图元的 GRATYPE 取竖向那个的。新能源动态元件不是设备，
        // GRATYPE 为 0。
        const bool device = info.grpId == arp::symbols::kGrpPrimary ||
                            info.grpId == arp::symbols::kGrpNewEnergy;
        if (device && !SymbolRenderer::isGauge(info.kind) &&
            info.graType != static_cast<int>(info.baseKind)) {
            fail(failures, QString::fromUtf8("一次与新能源图元的 GRATYPE 应与 GRAID 同值：") + id);
        }
        for (int t = 0; t < info.terminals.size(); ++t) {
            const arp::symbols::SymbolTerminal &term = info.terminals.at(t);
            const QString where = QString::fromUtf8("端子 %1 的 %2").arg(t).arg(id);
            if (term.pos.x() < 0.0 || term.pos.x() > 1.0 || term.pos.y() < 0.0 || term.pos.y() > 1.0) {
                fail(failures, where + QString::fromUtf8(" 不在包围盒内"));
            }
            const bool axisUnit = (std::fabs(term.dir.x()) == 1.0 && term.dir.y() == 0.0) ||
                                  (term.dir.x() == 0.0 && std::fabs(term.dir.y()) == 1.0);
            if (!axisUnit) {
                fail(failures, where + QString::fromUtf8(" 的方向不是轴向单位向量"));
            }
            // 方向向外，端子必须落在对应的那一边上。
            if ((term.dir.x() < 0.0 && term.pos.x() != 0.0) || (term.dir.x() > 0.0 && term.pos.x() != 1.0) ||
                (term.dir.y() < 0.0 && term.pos.y() != 0.0) || (term.dir.y() > 0.0 && term.pos.y() != 1.0)) {
                fail(failures, where + QString::fromUtf8(" 不在方向所指的边上"));
            }
        }
    }
    return *failures == before;
}

bool checkGallery(int *failures)
{
    const QList<SymbolKindInfo> kinds = SymbolKindTable::all();
    const int before = *failures;
    for (int i = 0; i < kinds.size(); ++i) {
        const SymbolKindInfo &info = kinds.at(i);
        const QString id = QString::number(static_cast<int>(info.kind));
        for (int s = 0; s < kStateCount; ++s) {
            const SymbolState state = kAllStates[s];
            QRectF box;
            const QImage image = renderKind(info, state, 0.0, &box);
            const PixelCounts counts = countPixels(image, box);
            if (counts.ink < kMinInkPixels) {
                fail(failures, QString::fromUtf8("图形为空或只剩外框：") + id + QString::fromUtf8(" 状态 ") +
                                   stateName(state) + QString::fromUtf8(" 墨迹像素 ") + QString::number(counts.ink));
            }
        }
        if (hasPositionStates(info)) {
            QRectF box;
            const QImage closedImage = renderKind(info, SymbolState::Closed, 0.0, &box);
            const PixelCounts closedCounts = countPixels(closedImage, box);
            if (closedCounts.red < kMinColorPixels || closedCounts.green != 0) {
                fail(failures, QString::fromUtf8("合位应为红色：") + id + QString::fromUtf8(" 红 ") +
                                   QString::number(closedCounts.red) + QString::fromUtf8(" 绿 ") +
                                   QString::number(closedCounts.green));
            }
            const QImage openImage = renderKind(info, SymbolState::Open, 0.0, &box);
            const PixelCounts openCounts = countPixels(openImage, box);
            if (openCounts.green < kMinColorPixels || openCounts.red != 0) {
                fail(failures, QString::fromUtf8("分位应为绿色：") + id + QString::fromUtf8(" 绿 ") +
                                   QString::number(openCounts.green) + QString::fromUtf8(" 红 ") +
                                   QString::number(openCounts.red));
            }
            const QImage indeterminateImage = renderKind(info, SymbolState::Indeterminate, 0.0, &box);
            const PixelCounts indeterminateCounts = countPixels(indeterminateImage, box);
            // 不定态是品红（docs/ui/sld-style.md 第 4 节）：黄色已是 35kV 电压色。
            if (indeterminateCounts.magenta < kMinColorPixels) {
                fail(failures, QString::fromUtf8("不定态应为品红：") + id);
            }
        }
    }
    return *failures == before;
}

int indexOfElement(const QList<arp::canvas::Element> &elements, const QString &id)
{
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == id) {
            return i;
        }
    }
    return -1;
}

// 样例主接线图的期望数量。改样例数据时同步更新这里。
// 样例主接线图（2026-11-30 重排）：设备与框架图元 48 个（设备表 37 台、线路、母线、5 条集电线馈线、
// 400V 出口、#5 避雷器、全站事故总灯、主变档位），基本图形 53 个（标题、三张画面的跳转按钮、线路名、
// 48 个量测显示），连线 45 条。
const int kSampleElementCount = 48;
const int kSampleShapeCount = 53;
const int kSampleWireCount = 45;
const int kSampleAnalogCount = 49;
const int kSampleDigitalCount = 28;
const int kSampleControlCount = 10;
const int kSampleJumpCount = 7;
const int kSampleClosedCount = 12;
const int kSampleOpenCount = 10;

// 样例点表行数与跳转按钮：按期望数量核对，跳转目标必须留空。
bool checkSamplePoints(int *failures)
{
    const int before = *failures;
    QList<arp::canvas::RtAnalogRow> analog;
    QList<arp::canvas::RtDigitalRow> digital;
    QList<arp::canvas::RtControlRow> control;
    QList<arp::canvas::RtPowerRow> power;
    QList<arp::canvas::ArpSetRow> set;
    arp::canvas::MockData::fillSamplePointTables(&analog, &digital, &control, &power, &set);
    if (analog.size() != kSampleAnalogCount || digital.size() != kSampleDigitalCount ||
        control.size() != kSampleControlCount) {
        fail(failures, QString::fromUtf8("样例点表行数不符：遥测 ") + QString::number(analog.size()) +
                           QString::fromUtf8(" 遥信 ") + QString::number(digital.size()) +
                           QString::fromUtf8(" 遥控 ") + QString::number(control.size()));
    }

    const QList<arp::canvas::SampleJumpButton> jumps = arp::canvas::MockData::sampleJumpButtons();
    if (jumps.size() != kSampleJumpCount) {
        fail(failures, QString::fromUtf8("样例跳转按钮数量不符：") + QString::number(jumps.size()));
    }
    for (int i = 0; i < jumps.size(); ++i) {
        if (jumps.at(i).targetId != 0) {
            fail(failures, QString::fromUtf8("跳转按钮目标应留空：") + jumps.at(i).buttonName);
        }
    }
    return *failures == before;
}

// 样例初始状态的分布：合位 12、分位 10、不定 1（5133）、通讯中断 2（511、5110）、检修挂牌 1（5150）。
bool checkSampleStates(int *failures)
{
    const int before = *failures;
    arp::canvas::Document document;
    arp::canvas::MockData::fillSampleDocument(&document);
    const QMap<QString, SymbolState> states =
        arp::canvas::MockData::sampleElementStates(document.sceneData());
    int open = 0;
    int closed = 0;
    int indeterminate = 0;
    int commBreak = 0;
    int maintenance = 0;
    for (QMap<QString, SymbolState>::const_iterator it = states.constBegin(); it != states.constEnd(); ++it) {
        switch (it.value()) {
        case SymbolState::Open:
            ++open;
            break;
        case SymbolState::Closed:
            ++closed;
            break;
        case SymbolState::Indeterminate:
            ++indeterminate;
            break;
        case SymbolState::CommBreak:
            ++commBreak;
            break;
        case SymbolState::Maintenance:
            ++maintenance;
            break;
        default:
            break;
        }
    }
    if (closed != kSampleClosedCount || open != kSampleOpenCount || indeterminate != 1 || commBreak != 2 ||
        maintenance != 1) {
        fail(failures, QString::fromUtf8("样例设备状态分布不符：合 ") + QString::number(closed) +
                           QString::fromUtf8(" 分 ") + QString::number(open) +
                           QString::fromUtf8(" 不定 ") + QString::number(indeterminate) +
                           QString::fromUtf8(" 通讯中断 ") + QString::number(commBreak) +
                           QString::fromUtf8(" 检修挂牌 ") + QString::number(maintenance));
    }
    return *failures == before;
}

// 样例主接线图：图元数、连线数、每个图元的种类有效，端口号在图元端子表内。
// 坐标按规范为 0，这里不做图元重叠检查。
bool checkSample(int *failures)
{
    const int before = *failures;
    arp::canvas::Document document;
    arp::canvas::MockData::fillSampleDocument(&document);
    const arp::canvas::SceneData &data = document.sceneData();
    int symbolCount = 0;
    int shapeCount = 0;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (arp::canvas::shapeKindOf(data.elements().at(i)).isEmpty()) {
            ++symbolCount;
        } else {
            ++shapeCount;
        }
    }
    if (symbolCount != kSampleElementCount || shapeCount != kSampleShapeCount) {
        fail(failures, QString::fromUtf8("样例图元、基本图形数量应为 %1、%2，实际 %3、%4")
                           .arg(kSampleElementCount)
                           .arg(kSampleShapeCount)
                           .arg(symbolCount)
                           .arg(shapeCount));
    }
    // 画面 1920 × 1000，画面号 1；全部图元都在画面里。
    const QRectF page(0.0, 0.0, 1920.0, 1000.0);
    if (data.props().width != 1920.0 || data.props().height != 1000.0 ||
        document.picFile().picId != arp::canvas::MockData::kMainPictureId) {
        fail(failures, QString::fromUtf8("样例主接线图应是画面 1、1920 × 1000"));
    }
    for (int i = 0; i < data.elements().size(); ++i) {
        const arp::canvas::Element &e = data.elements().at(i);
        if (!page.contains(QPointF(e.x, e.y))) {
            fail(failures, QString::fromUtf8("样例图元 %1 在画面外：(%2, %3)")
                               .arg(e.label)
                               .arg(e.x)
                               .arg(e.y));
        }
    }
    if (data.wires().size() != kSampleWireCount) {
        fail(failures, QString::fromUtf8("样例连线数量应为 ") + QString::number(kSampleWireCount) +
                           QString::fromUtf8("，实际 ") + QString::number(data.wires().size()));
    }

    const QList<arp::canvas::Element> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (!arp::canvas::shapeKindOf(elements.at(i)).isEmpty()) {
            continue;
        }
        const SymbolKindInfo info = SymbolKindTable::info(static_cast<SymbolKind>(elements.at(i).graId));
        if (info.kind == arp::symbols::SymbolKindNone) {
            fail(failures, QString::fromUtf8("样例图元编号不在种类表内：") + elements.at(i).label);
        }
    }

    const QList<arp::canvas::Wire> &wires = data.wires();
    for (int w = 0; w < wires.size(); ++w) {
        const arp::canvas::Wire &wire = wires.at(w);
        const int fromIndex = indexOfElement(elements, wire.fromElementId);
        const int toIndex = indexOfElement(elements, wire.toElementId);
        if (fromIndex < 0 || toIndex < 0) {
            fail(failures, QString::fromUtf8("连线 %1 指向不存在的图元").arg(wire.id));
            continue;
        }
        const SymbolKindInfo fromInfo = SymbolKindTable::info(static_cast<SymbolKind>(elements.at(fromIndex).graId));
        const SymbolKindInfo toInfo = SymbolKindTable::info(static_cast<SymbolKind>(elements.at(toIndex).graId));
        // 伸长的母线按长度均匀分接（NodeGraphicsItem::busTapCount），端子数不是种类表里的固定值。
        const int fromPorts = terminalCountOf(elements.at(fromIndex), fromInfo);
        const int toPorts = terminalCountOf(elements.at(toIndex), toInfo);
        if (wire.fromPort < 0 || wire.fromPort >= fromPorts || wire.toPort < 0 || wire.toPort >= toPorts) {
            fail(failures, QString::fromUtf8("连线 %1 的端口号超出端子表").arg(wire.id));
        }
    }
    return *failures == before;
}

// 按种类的默认尺寸，把图形放进一个格子里，保持比例；母线太扁时保底一个可见的高度。
QRectF fitInCell(const QSizeF &size, const QRectF &cell)
{
    qreal scale = qMin(cell.width() / size.width(), cell.height() / size.height());
    qreal w = size.width() * scale;
    qreal h = size.height() * scale;
    if (h < 8.0) {
        h = 8.0;
    }
    return QRectF(cell.center().x() - w / 2.0, cell.center().y() - h / 2.0, w, h);
}

/* 变压器绕组的接线方式（用户 2026-11-17）：Y、YN、Δ 各画得不一样，也与「无」不一样；
 * 绕组数：双绕组类 2、三绕组 3、别的 0。 */
bool checkWindings(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    const SymbolKind kinds[] = {sym::SymbolKindTransformer2, sym::SymbolKindTransformer3,
                                sym::SymbolKindStationTransformer,
                                sym::SymbolKindGroundingTransformer,
                                sym::SymbolKindOltcTransformer, sym::SymbolKindSplitTransformer,
                                sym::SymbolKindAutoTransformer};
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        QList<QImage> shots;
        const int connections[] = {sym::WindingNone, sym::WindingY, sym::WindingYn,
                                   sym::WindingDelta};
        for (int c = 0; c < 4; ++c) {
            QImage image(96, 96, QImage::Format_ARGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing, true);
            SymbolLook look;
            look.windings[0] = connections[c];
            look.windings[1] = connections[c];
            look.windings[2] = connections[c];
            SymbolRenderer::paint(&painter, kinds[k], SymbolState::Normal, QRectF(0, 0, 96, 96),
                                  look);
            painter.end();
            shots << image;
        }
        if (shots.at(0) == shots.at(1) || shots.at(1) == shots.at(2) ||
            shots.at(2) == shots.at(3) || shots.at(0) == shots.at(3)) {
            fail(failures,
                 QString::fromUtf8("图元 %1 的接线方式无、Y、YN、Δ 没有画得各不相同").arg(kinds[k]));
        }
    }
    // 双绕组类（缺省 72、64 大小）的接线符号画在本侧圈里、避开两圈相交处，也不压到本侧圈的线
    // （sld-style 第 3 节；2026-11-30 实机「主变的接线方式丢失」）：只画一侧时，比「无」多出来的
    // 像素离本侧圆心不到半径减 1，离另一侧圆心超过半径。两圈圆心 (50,38)、(50,62)，半径 19。
    const SymbolKind twoWinding[] = {sym::SymbolKindTransformer2,
                                     sym::SymbolKindStationTransformer,
                                     sym::SymbolKindGroundingTransformer,
                                     sym::SymbolKindOltcTransformer};
    const qreal cell = 72.0;
    const qreal unit = cell / 100.0;
    for (size_t k = 0; k < sizeof(twoWinding) / sizeof(twoWinding[0]); ++k) {
        for (int side = 0; side < 2; ++side) {
            for (int connection = sym::WindingY; connection <= sym::WindingDelta; ++connection) {
                QImage shots[2];
                for (int pass = 0; pass < 2; ++pass) {
                    shots[pass] = QImage(int(cell), int(cell), QImage::Format_ARGB32);
                    shots[pass].fill(Qt::black);
                    QPainter painter(&shots[pass]);
                    painter.setRenderHint(QPainter::Antialiasing, true);
                    SymbolLook look;
                    look.onDark = true;
                    look.windings[side == 0 ? 0 : 2] = pass == 0 ? sym::WindingNone : connection;
                    SymbolRenderer::paint(&painter, twoWinding[k], SymbolState::Normal,
                                          QRectF(0, 0, cell, cell), look);
                }
                const QPointF own(50.0 * unit, (side == 0 ? 38.0 : 62.0) * unit);
                const QPointF other(50.0 * unit, (side == 0 ? 62.0 : 38.0) * unit);
                const qreal radius = 19.0 * unit;
                int added = 0;
                int astray = 0;
                for (int y = 0; y < shots[0].height(); ++y) {
                    for (int x = 0; x < shots[0].width(); ++x) {
                        if (shots[0].pixel(x, y) == shots[1].pixel(x, y)) {
                            continue;
                        }
                        ++added;
                        const QPointF at(x + 0.5, y + 0.5);
                        if (QLineF(at, own).length() > radius - 1.0 ||
                            QLineF(at, other).length() <= radius) {
                            ++astray;
                        }
                    }
                }
                if (added < 12 || astray > 0) {
                    fail(failures, QString::fromUtf8("图元 %1 %2侧接线方式 %3 的符号不在本侧圈里："
                                                     "画了 %4 像素，%5 像素出圈或进了相交处")
                                       .arg(twoWinding[k])
                                       .arg(side == 0 ? QString::fromUtf8("高压")
                                                      : QString::fromUtf8("低压"))
                                       .arg(connection)
                                       .arg(added)
                                       .arg(astray));
                }
            }
        }
    }
    // 新放变压器的缺省接线方式（组态与样例画面同一份）。
    int windings[3];
    SymbolRenderer::defaultWindings(sym::SymbolKindOltcTransformer, windings);
    const bool oltcOk = windings[0] == sym::WindingYn && windings[1] == sym::WindingNone &&
                        windings[2] == sym::WindingDelta;
    SymbolRenderer::defaultWindings(sym::SymbolKindStationTransformer, windings);
    const bool stationOk = windings[0] == sym::WindingDelta && windings[2] == sym::WindingYn;
    SymbolRenderer::defaultWindings(sym::SymbolKindBreaker, windings);
    const bool breakerOk = windings[0] == sym::WindingNone && windings[2] == sym::WindingNone;
    if (!oltcOk || !stationOk || !breakerOk) {
        fail(failures, QString::fromUtf8("变压器缺省接线方式不对：有载调压 YN/Δ、站用变 Δ/YN、"
                                         "断路器没有"));
    }
    if (SymbolKindTable::windingCount(sym::SymbolKindTransformer2) != 2 ||
        SymbolKindTable::windingCount(sym::SymbolKindTransformer3) != 3 ||
        SymbolKindTable::windingCount(sym::SymbolKindBreaker) != 0 ||
        SymbolKindTable::windingCount(sym::SymbolKindSplitTransformer) != 3 ||
        SymbolKindTable::windingCount(sym::SymbolKindAutoTransformer) != 2) {
        fail(failures, QString::fromUtf8("变压器绕组数不对"));
    }
    return *failures == before;
}

QImage renderDualNet(SymbolKind kind, const SymbolLook &look)
{
    QImage image(400, 220, QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    SymbolRenderer::paint(&painter, kind, SymbolState::Normal, QRectF(0, 0, 400, 220), look);
    painter.end();
    return image;
}

/* A/B 双网元件（用户 2026-11-17）：三种都认作双网；A、B 网的状态、名称和型号都画进面板，
 * 一路中断、数据无效与两路正常画得不一样，名称写在面板里。 */
bool checkDualNet(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    const SymbolKind kinds[] = {sym::SymbolKindDualNetDevice, sym::SymbolKindDualNetSwitch,
                                sym::SymbolKindDualNetComputer};
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        if (!SymbolRenderer::isDualNet(kinds[k]) || !SymbolKindTable::contains(kinds[k])) {
            fail(failures, QString::fromUtf8("图元 %1 不是双网元件").arg(kinds[k]));
        }
        SymbolLook look;
        const QImage normal = renderDualNet(kinds[k], look);
        look.netStates[1] = sym::NetFault;
        const QImage fault = renderDualNet(kinds[k], look);
        look.netStates[0] = sym::NetInvalid;
        const QImage invalid = renderDualNet(kinds[k], look);
        look.text = QString::fromUtf8("合成装置");
        look.subText = QString::fromUtf8("型号甲");
        const QImage named = renderDualNet(kinds[k], look);
        if (normal == fault || fault == invalid || invalid == named) {
            fail(failures, QString::fromUtf8("双网元件 %1 的网络状态或名称没有画出来").arg(kinds[k]));
        }
    }
    if (SymbolRenderer::isDualNet(sym::SymbolKindNetStatus)) {
        fail(failures, QString::fromUtf8("单网口的网络状态不该算双网元件"));
    }
    return *failures == before;
}

/* 图里颜色正好是 color 的像素的外包，只看 x < limitX。 */
QRect colorBounds(const QImage &image, const QColor &color, int limitX)
{
    QRect box;
    const QRgb want = color.rgb();
    const int right = qMin(limitX, image.width());
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < right; ++x) {
            if (image.pixel(x, y) == want) {
                box |= QRect(x, y, 1, 1);
            }
        }
    }
    return box;
}

qreal aspectOf(const QRect &box)
{
    return box.height() > 0 ? qreal(box.width()) / box.height() : 0.0;
}

/* 各处网口一个样（用户 2026-12-04「各网口样式不一致」「网口外宽过宽」）：网络状态牌和双网元件的
 * 网口，同一状态下插孔（深色）的宽高比一样、壳同色，壳只留一圈窄边（插孔至少占壳宽的 0.78）；
 * 数据无效两处都不填壳、深色占满方壳。原来网络状态的网口是方的、双网的宽 1.15 倍，两套颜色，
 * 插孔只占壳宽的七成，通讯中断一处填灰白、一处描白边。 */
bool checkPortsAlike(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    using arp::ui::MarkTone;
    using arp::ui::SymbolColors;
    struct Case {
        SymbolState plate;
        int net;
        QColor shell;
        const char *name;
    };
    const Case cases[] = {
        {SymbolState::Normal, sym::NetNormal, SymbolColors::mark(MarkTone::JackOk), "连通"},
        {SymbolState::Open, sym::NetFault, SymbolColors::mark(MarkTone::JackBroken), "断开"},
        {SymbolState::CommBreak, sym::NetInvalid, QColor(), "数据无效"},
    };
    const QColor cavity = SymbolColors::mark(MarkTone::ShellDark);
    for (const Case &c : cases) {
        QImage plate(240, 96, QImage::Format_ARGB32);
        plate.fill(Qt::black);
        {
            QPainter painter(&plate);
            SymbolLook look;
            look.onDark = true;
            SymbolRenderer::paint(&painter, sym::SymbolKindNetStatus, c.plate,
                                  QRectF(QPointF(0, 0), QSizeF(plate.size())), look);
        }
        SymbolLook look;
        look.netStates[0] = c.net;
        look.netStates[1] = c.net;
        const QImage card = renderDualNet(sym::SymbolKindDualNetDevice, look);
        // 双网元件只看左半边的 A网网口。
        const int cardLimit = card.width() / 2 - 4;
        const QRect plateJack = colorBounds(plate, cavity, plate.width());
        const QRect cardJack = colorBounds(card, cavity, cardLimit);
        bool ok = plateJack.width() > 8 && cardJack.width() > 8 &&
                  std::fabs(aspectOf(plateJack) - aspectOf(cardJack)) < 0.08;
        QString detail = QString::fromUtf8("深色宽高比 %1 / %2")
                             .arg(aspectOf(plateJack), 0, 'f', 2)
                             .arg(aspectOf(cardJack), 0, 'f', 2);
        if (c.shell.isValid()) {
            const QRect plateShell = colorBounds(plate, c.shell, plate.width());
            const QRect cardShell = colorBounds(card, c.shell, cardLimit);
            const qreal plateFill =
                plateShell.width() > 0 ? qreal(plateJack.width()) / plateShell.width() : 0.0;
            const qreal cardFill =
                cardShell.width() > 0 ? qreal(cardJack.width()) / cardShell.width() : 0.0;
            ok = ok && plateFill >= 0.78 && cardFill >= 0.78;
            detail += QString::fromUtf8("，插孔占壳宽 %1 / %2")
                          .arg(plateFill, 0, 'f', 2)
                          .arg(cardFill, 0, 'f', 2);
        } else {
            ok = ok && std::fabs(aspectOf(plateJack) - 1.0) < 0.08;
        }
        if (!ok) {
            fail(failures, QString::fromUtf8("%1时网络状态和双网元件的网口不一样（%2）")
                               .arg(QString::fromUtf8(c.name), detail));
        }
    }
    return *failures == before;
}

/* 数码管只画亮段（用户 2026-12-04「背景存在与数字跳动颜色一致的数值导致显示不清晰」）：
 * 时间图元写一个「1」，亮的只有右边两竖，数字格的左半边（a、d、g 三横和 e、f 两竖的位置）
 * 不该有一点绿色。原来灭段画深绿，左半边整片是暗绿的「8」。 */
bool checkSevenSegment(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    QImage image(360, 56, QImage::Format_ARGB32);
    image.fill(Qt::black);
    {
        QPainter painter(&image);
        SymbolLook look;
        look.onDark = true;
        look.text = QString::fromLatin1("1");
        SymbolRenderer::paint(&painter, sym::SymbolKindClock, SymbolState::Normal,
                              QRectF(QPointF(0, 0), QSizeF(image.size())), look);
    }
    int greenLeft = 0;
    int greenRight = 0;
    for (int y = 4; y < image.height() - 4; ++y) {
        for (int x = 4; x < image.width() - 4; ++x) {
            const QColor c = image.pixelColor(x, y);
            if (c.green() > 24 && c.green() > c.red() + 16 && c.green() > c.blue()) {
                ++(x < image.width() / 2 - 1 ? greenLeft : greenRight);
            }
        }
    }
    if (greenLeft != 0 || greenRight == 0) {
        fail(failures, QString::fromUtf8("数码管灭段还画着（左半边绿像素 %1，右半边亮段 %2）")
                           .arg(greenLeft)
                           .arg(greenRight));
    }
    return *failures == before;
}

QImage renderGauge(SymbolKind kind, const SymbolLook &look)
{
    const SymbolKindInfo info = SymbolKindTable::info(kind);
    QImage image(info.size.toSize() * 2, QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    SymbolRenderer::paint(&painter, kind, SymbolState::Normal, QRectF(QPointF(0, 0), QSizeF(image.size())),
                          look);
    painter.end();
    return image;
}

/* 新能源动态元件（用户 2026-11-17）：五种都认作动态元件；示意值、没值、换了值画得都不一样。 */
bool checkGauges(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    const SymbolKind kinds[] = {sym::SymbolKindStorageSoc, sym::SymbolKindPvOutput,
                                sym::SymbolKindWindOutput, sym::SymbolKindWindDirection,
                                sym::SymbolKindIrradiance};
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        if (!SymbolRenderer::isGauge(kinds[k]) || !SymbolKindTable::contains(kinds[k]) ||
            SymbolKindTable::info(kinds[k]).grpId != sym::kGrpNewEnergy) {
            fail(failures, QString::fromUtf8("图元 %1 不是新能源动态元件").arg(kinds[k]));
        }
        SymbolLook look;
        look.onDark = true;
        const QImage empty = renderGauge(kinds[k], look);
        SymbolLook sample = SymbolRenderer::gaugeSample(kinds[k], look);
        const QImage shown = renderGauge(kinds[k], sample);
        sample.gaugeValue = sample.gaugeValue * 0.3 + 1.0;
        const QImage changed = renderGauge(kinds[k], sample);
        if (empty == shown || shown == changed) {
            fail(failures, QString::fromUtf8("新能源动态元件 %1 没有按值画").arg(kinds[k]));
        }
    }
    if (SymbolRenderer::isGauge(sym::SymbolKindStorage)) {
        fail(failures, QString::fromUtf8("储能一次设备不该算动态元件"));
    }
    return *failures == before;
}

bool nearColor(const QColor &a, const QColor &b);
int redPixels(const QImage &image);

int countNear(const QImage &image, const QColor &color)
{
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            count += nearColor(image.pixelColor(x, y), color) ? 1 : 0;
        }
    }
    return count;
}

/* 新能源动态元件的观感（用户 2026-12-04「储能风机测风塔光伏日照组件是否有迭代空间」「是否考虑
 * 按时间功率改变动画」）：
 *   - 并排的储能、风机、风向、日照缺省一样高，读数落在同一条线上；
 *   - 不出现检修黄（原来储能低电量画黄、太阳用检修黄），储能低于 20% 画告警红；
 *   - 风向箭头压不到方位字和外圈（原来正北、正东这些风向的箭头穿过字）；
 *   - 风机、光伏按出力，储能按充放电功率动：没出力、待机不动，功率越大越快；储能充电、放电
 *     箭头方向不同，相位变了画面跟着变。 */
bool checkGaugeLooks(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    const SymbolKind row[] = {sym::SymbolKindStorageSoc, sym::SymbolKindWindOutput,
                              sym::SymbolKindWindDirection, sym::SymbolKindIrradiance};
    for (size_t k = 1; k < sizeof(row) / sizeof(row[0]); ++k) {
        if (SymbolKindTable::info(row[k]).size.height() !=
            SymbolKindTable::info(row[0]).size.height()) {
            fail(failures, QString::fromUtf8("新能源动态元件 %1 的缺省高度和储能不一样，并排时读数"
                                             "不在一条线上")
                               .arg(row[k]));
        }
    }
    const SymbolKind all[] = {sym::SymbolKindStorageSoc, sym::SymbolKindPvOutput,
                              sym::SymbolKindWindOutput, sym::SymbolKindWindDirection,
                              sym::SymbolKindIrradiance};
    for (size_t k = 0; k < sizeof(all) / sizeof(all[0]); ++k) {
        SymbolLook look;
        look.onDark = true;
        look = SymbolRenderer::gaugeSample(all[k], look);
        const int yellow =
            countNear(renderGauge(all[k], look), arp::ui::SymbolColors::maintenanceTag());
        if (yellow > 0) {
            fail(failures, QString::fromUtf8("新能源动态元件 %1 没挂检修也画了检修黄（%2 像素）")
                               .arg(all[k])
                               .arg(yellow));
        }
    }
    SymbolLook soc = SymbolRenderer::gaugeSample(sym::SymbolKindStorageSoc, SymbolLook());
    soc.onDark = true;
    soc.gaugeValue = 15.0;
    if (redPixels(renderGauge(sym::SymbolKindStorageSoc, soc)) < 20) {
        fail(failures, QString::fromUtf8("储能 SOC 低于 20% 没有画告警红"));
    }

    // 风向箭头（强调色）的像素不落在没箭头时已经画了东西（方位字、刻度、外圈）的地方。
    SymbolLook plain;
    plain.onDark = true;
    plain.text = QStringLiteral("x");
    const QImage dial = renderGauge(sym::SymbolKindWindDirection, plain);
    const double headings[] = {0.0, 90.0, 180.0, 270.0, 225.0};
    for (size_t k = 0; k < sizeof(headings) / sizeof(headings[0]); ++k) {
        SymbolLook look = plain;
        look.gaugeHasValue = true;
        look.gaugeValue = headings[k];
        const QImage image = renderGauge(sym::SymbolKindWindDirection, look);
        int clash = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor c = image.pixelColor(x, y);
                const bool accent = c.blue() > 200 && c.red() < 150;
                clash += accent && qGray(dial.pixel(x, y)) > 40 ? 1 : 0;
            }
        }
        if (clash > 2) {
            fail(failures, QString::fromUtf8("风向 %1° 的箭头压在方位字或刻度上（%2 像素）")
                               .arg(headings[k])
                               .arg(clash));
        }
    }

    // 动画速度按功率。
    SymbolLook wind = SymbolRenderer::gaugeSample(sym::SymbolKindWindOutput, SymbolLook());
    const qreal windFast = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindWindOutput, wind);
    wind.gaugeValue = 0.3;
    const qreal windSlow = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindWindOutput, wind);
    wind.gaugeValue = 0.0;
    const qreal windStill = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindWindOutput, wind);
    SymbolLook store = SymbolRenderer::gaugeSample(sym::SymbolKindStorageSoc, SymbolLook());
    store.gaugeMax = 2.0;
    const qreal storeSlow = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindStorageSoc, store);
    store.gaugeAux = 1.8;
    const qreal storeFast = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindStorageSoc, store);
    store.gaugeAux = 0.0;
    const qreal storeIdle = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindStorageSoc, store);
    SymbolLook pv = SymbolRenderer::gaugeSample(sym::SymbolKindPvOutput, SymbolLook());
    const qreal pvRate = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindPvOutput, pv);
    pv.gaugeValue = 0.0;
    const qreal pvStill = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindPvOutput, pv);
    const qreal dirRate = SymbolRenderer::gaugeAnimationRate(
        sym::SymbolKindWindDirection,
        SymbolRenderer::gaugeSample(sym::SymbolKindWindDirection, SymbolLook()));
    if (!(windFast > windSlow && windSlow > 0.0 && windStill == 0.0 && storeFast > storeSlow &&
          storeSlow > 0.0 && storeIdle == 0.0 && pvRate > 0.0 && pvStill == 0.0 &&
          dirRate == 0.0) ||
        !SymbolRenderer::isAnimatedGauge(sym::SymbolKindStorageSoc) ||
        !SymbolRenderer::isAnimatedGauge(sym::SymbolKindPvOutput) ||
        SymbolRenderer::isAnimatedGauge(sym::SymbolKindIrradiance)) {
        fail(failures, QString::fromUtf8("动画速度没按功率：风机 %1/%2/%3，储能 %4/%5/%6，"
                                         "光伏 %7/%8，风向 %9")
                           .arg(windFast)
                           .arg(windSlow)
                           .arg(windStill)
                           .arg(storeFast)
                           .arg(storeSlow)
                           .arg(storeIdle)
                           .arg(pvRate)
                           .arg(pvStill)
                           .arg(dirRate));
    }

    // 潮流方向按功率的绝对值走，反向同样快，待机、没数据不动。
    SymbolLook flow = SymbolRenderer::gaugeSample(sym::SymbolKindPowerFlow, SymbolLook());
    const qreal flowSlow = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindPowerFlow, flow);
    flow.gaugeValue = -flow.gaugeValue;
    const qreal flowBack = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindPowerFlow, flow);
    flow.gaugeValue = 45.0;
    const qreal flowFast = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindPowerFlow, flow);
    flow.gaugeValue = 0.1;
    const qreal flowIdle = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindPowerFlow, flow);
    flow.gaugeValue = 45.0;
    flow.gaugeHasValue = false;
    const qreal flowNone = SymbolRenderer::gaugeAnimationRate(sym::SymbolKindPowerFlow, flow);
    if (!(flowFast > flowSlow && flowSlow > 0.0 && flowBack == flowSlow && flowIdle == 0.0 &&
          flowNone == 0.0) ||
        !SymbolRenderer::isAnimatedGauge(sym::SymbolKindPowerFlow) ||
        SymbolRenderer::isAnimatedGauge(sym::SymbolKindDialGauge)) {
        fail(failures, QString::fromUtf8("潮流方向的动画速度没按功率：%1/%2/%3/%4/%5")
                           .arg(flowFast)
                           .arg(flowSlow)
                           .arg(flowBack)
                           .arg(flowIdle)
                           .arg(flowNone));
    }

    // 画面跟着相位和方向变。
    SymbolLook charge = SymbolRenderer::gaugeSample(sym::SymbolKindStorageSoc, SymbolLook());
    charge.onDark = true;
    const QImage charge0 = renderGauge(sym::SymbolKindStorageSoc, charge);
    charge.animAngle = 120.0;
    const QImage charge1 = renderGauge(sym::SymbolKindStorageSoc, charge);
    charge.animAngle = 0.0;
    charge.gaugeAux = 0.8;
    const QImage discharge = renderGauge(sym::SymbolKindStorageSoc, charge);
    charge.gaugeAux = 0.0;
    const QImage idle0 = renderGauge(sym::SymbolKindStorageSoc, charge);
    charge.animAngle = 120.0;
    const QImage idle1 = renderGauge(sym::SymbolKindStorageSoc, charge);
    SymbolLook panel = SymbolRenderer::gaugeSample(sym::SymbolKindPvOutput, SymbolLook());
    panel.onDark = true;
    const QImage sweep0 = renderGauge(sym::SymbolKindPvOutput, panel);
    panel.animAngle += 90.0;
    const QImage sweep1 = renderGauge(sym::SymbolKindPvOutput, panel);
    SymbolLook arrow = SymbolRenderer::gaugeSample(sym::SymbolKindPowerFlow, SymbolLook());
    arrow.onDark = true;
    const QImage flow0 = renderGauge(sym::SymbolKindPowerFlow, arrow);
    arrow.animAngle = 120.0;
    const QImage flow1 = renderGauge(sym::SymbolKindPowerFlow, arrow);
    arrow.gaugeValue = 0.0;
    const QImage still0 = renderGauge(sym::SymbolKindPowerFlow, arrow);
    arrow.animAngle = 0.0;
    const QImage still1 = renderGauge(sym::SymbolKindPowerFlow, arrow);
    if (charge0 == charge1 || charge0 == discharge || discharge == idle0 || idle0 != idle1 ||
        sweep0 == sweep1 || flow0 == flow1 || still0 != still1) {
        fail(failures, QString::fromUtf8("储能充放电箭头、光伏光带、潮流人字没有按相位和方向画"));
    }
    return *failures == before;
}

/* 四遥显示的动态监视元件（2026-11-29）：潮流方向、圆形表盘、模拟量棒图、主变档位都认作动态元件、
 * 在四遥显示组；示意值、没值、换了值画得不一样；潮流正负方向不同，表盘、棒图越限换色，档位升降
 * 指示不同。 */
bool nearColor(const QColor &a, const QColor &b);

/* 饱和的告警红、运行绿像素数。 */
int redPixels(const QImage &image)
{
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            count += c.red() > 200 && c.green() < 70 && c.blue() < 70 ? 1 : 0;
        }
    }
    return count;
}

int greenPixels(const QImage &image)
{
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            count += c.green() > 180 && c.red() < 80 && c.blue() < 120 ? 1 : 0;
        }
    }
    return count;
}

bool checkMonitorGauges(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    const SymbolKind kinds[] = {sym::SymbolKindPowerFlow, sym::SymbolKindDialGauge,
                                sym::SymbolKindBarGauge, sym::SymbolKindTapChanger};
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        const SymbolKindInfo info = SymbolKindTable::info(kinds[k]);
        if (!SymbolRenderer::isGauge(kinds[k]) || info.kind == sym::SymbolKindNone ||
            info.grpId != sym::kGrpFourRemote || info.graType != 0 || !info.terminals.isEmpty()) {
            fail(failures, QString::fromUtf8("图元 %1 不是四遥显示的动态元件").arg(kinds[k]));
        }
        SymbolLook look;
        look.onDark = true;
        const QImage empty = renderGauge(kinds[k], look);
        SymbolLook sample = SymbolRenderer::gaugeSample(kinds[k], look);
        const QImage shown = renderGauge(kinds[k], sample);
        sample.gaugeValue = sample.gaugeValue * 0.3 + 1.0;
        const QImage changed = renderGauge(kinds[k], sample);
        if (empty == shown || shown == changed) {
            fail(failures, QString::fromUtf8("动态监视元件 %1 没有按值画").arg(kinds[k]));
        }
    }
    SymbolLook flow = SymbolRenderer::gaugeSample(sym::SymbolKindPowerFlow, SymbolLook());
    flow.onDark = true;
    const QImage forward = renderGauge(sym::SymbolKindPowerFlow, flow);
    flow.gaugeValue = -flow.gaugeValue;
    const QImage backward = renderGauge(sym::SymbolKindPowerFlow, flow);
    flow.gaugeValue = 0.0;
    const QImage idle = renderGauge(sym::SymbolKindPowerFlow, flow);
    if (forward == backward || forward == idle || backward == idle ||
        forward.mirrored(true, false) == forward) {
        fail(failures, QString::fromUtf8("潮流方向正、负、待机没有画得各不相同"));
    }
    const SymbolKind limited[] = {sym::SymbolKindDialGauge, sym::SymbolKindBarGauge};
    for (size_t k = 0; k < 2; ++k) {
        SymbolLook look = SymbolRenderer::gaugeSample(limited[k], SymbolLook());
        look.onDark = true;
        const QImage normal = renderGauge(limited[k], look);
        look.overLimit = true;
        if (renderGauge(limited[k], look) == normal) {
            fail(failures, QString::fromUtf8("图元 %1 越限没有换色").arg(limited[k]));
        }
    }
    SymbolLook tap = SymbolRenderer::gaugeSample(sym::SymbolKindTapChanger, SymbolLook());
    const QImage raising = renderGauge(sym::SymbolKindTapChanger, tap);
    tap.gaugeAux = -1.0;
    if (renderGauge(sym::SymbolKindTapChanger, tap) == raising) {
        fail(failures, QString::fromUtf8("主变档位的升档、降档指示没有区别"));
    }
    // 档位越限、档位不在 1～最高档（BCD 采集坏了）：数码管字换告警红。
    const double taps[] = {9.0, 0.0, 18.0};
    for (size_t k = 0; k < 3; ++k) {
        SymbolLook look = SymbolRenderer::gaugeSample(sym::SymbolKindTapChanger, SymbolLook());
        look.onDark = true;
        look.gaugeValue = taps[k];
        look.overLimit = k == 0;
        if (redPixels(renderGauge(sym::SymbolKindTapChanger, look)) < 20) {
            fail(failures, QString::fromUtf8("主变档位 %1 越限或不在 1～17 没有换告警红")
                               .arg(taps[k]));
        }
    }
    SymbolLook normalTap = SymbolRenderer::gaugeSample(sym::SymbolKindTapChanger, SymbolLook());
    normalTap.onDark = true;
    if (redPixels(renderGauge(sym::SymbolKindTapChanger, normalTap)) > 0) {
        fail(failures, QString::fromUtf8("主变档位正常时不该有告警红（升降指示用强调色）"));
    }
    // 表盘、棒图：超量程画告警红三角；量程下限为负（正负两向）时负值照样画出值弧、柱（运行绿）。
    for (size_t k = 0; k < 2; ++k) {
        SymbolLook look = SymbolRenderer::gaugeSample(limited[k], SymbolLook());
        look.onDark = true;
        look.gaugeValue = 130.0;
        if (redPixels(renderGauge(limited[k], look)) < 20) {
            fail(failures, QString::fromUtf8("图元 %1 超量程没有告警红").arg(limited[k]));
        }
        look.gaugeValue = -40.0;
        look.gaugeMin = -100.0;
        const QImage twoWay = renderGauge(limited[k], look);
        if (redPixels(twoWay) > 0 || greenPixels(twoWay) < 20) {
            fail(failures, QString::fromUtf8("图元 %1 正负两向时负值没有画成运行绿").arg(limited[k]));
        }
    }
    // 潮流方向没数据、不可信时读数与另外三种一样亮（墨色粗体）。
    SymbolLook broken = SymbolRenderer::gaugeSample(sym::SymbolKindPowerFlow, SymbolLook());
    broken.onDark = true;
    broken.gaugeHasValue = false;
    broken.text = QStringLiteral("***");
    const QImage brokenImage = renderGauge(sym::SymbolKindPowerFlow, broken);
    int brightest = 0;
    for (int y = brokenImage.height() * 2 / 3; y < brokenImage.height(); ++y) {
        for (int x = 0; x < brokenImage.width(); ++x) {
            brightest = qMax(brightest, qGray(brokenImage.pixel(x, y)));
        }
    }
    if (brightest < 180) {
        fail(failures, QString::fromUtf8("潮流方向不可信的 *** 太暗：%1").arg(brightest));
    }
    // 检修：动态元件外圈画检修黄边框。
    const SymbolKind all[] = {sym::SymbolKindPowerFlow, sym::SymbolKindDialGauge,
                              sym::SymbolKindBarGauge, sym::SymbolKindTapChanger,
                              sym::SymbolKindStorageSoc};
    for (size_t k = 0; k < 5; ++k) {
        SymbolLook look = SymbolRenderer::gaugeSample(all[k], SymbolLook());
        look.onDark = true;
        look.tagged = true;
        const QImage image = renderGauge(all[k], look);
        if (!nearColor(image.pixelColor(image.width() / 2, 1),
                       arp::ui::SymbolColors::maintenanceTag())) {
            fail(failures, QString::fromUtf8("动态元件 %1 检修时没有黄边框").arg(all[k]));
        }
    }
    return *failures == before;
}

bool nearColor(const QColor &a, const QColor &b);

/* 厂站高频补充的一次设备与 PCS（2026-11-29）：通讯中断的白底块只铺在图形本体上（左上角仍是黑底），
 * 顶上的引线留在块外、照黑底画成电压色。 */
bool checkStationBackdrop(int *failures)
{
    const int before = *failures;
    namespace sym = arp::symbols;
    const QColor voltage = arp::ui::SymbolColors::voltage(10.0);
    const SymbolKind kinds[] = {
        sym::SymbolKindFuse, sym::SymbolKindLoadSwitch, sym::SymbolKindSplitTransformer,
        sym::SymbolKindAutoTransformer, sym::SymbolKindArcSuppressionCoil,
        sym::SymbolKindGroundingResistor, sym::SymbolKindMotor, sym::SymbolKindLoad,
        sym::SymbolKindWaveTrap, sym::SymbolKindSvc, sym::SymbolKindCharger,
        sym::SymbolKindBatteryBank, sym::SymbolKindDieselGenerator, sym::SymbolKindPcs};
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        QImage image(96, 96, QImage::Format_ARGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        painter.scale(2.0, 2.0);
        SymbolLook look;
        look.onDark = true;
        look.voltageKv = 10.0;
        look.interrupted = true;
        SymbolRenderer::paint(&painter, kinds[k], SymbolState::Normal, QRectF(0, 0, 48, 48), look);
        painter.end();
        const QColor corner = image.pixelColor(4, 4);
        const QColor lead = image.pixelColor(48, 2);
        int white = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                white += nearColor(image.pixelColor(x, y), arp::ui::SymbolColors::interruptedBlock())
                             ? 1
                             : 0;
            }
        }
        const int area = image.width() * image.height();
        if (corner != QColor(Qt::black) || !nearColor(lead, voltage) || white < area / 20 ||
            white > area * 3 / 4) {
            fail(failures, QString::fromUtf8("图元 %1 通讯中断底块不贴身：角 %2 引线 %3 白块 %4/%5")
                               .arg(kinds[k])
                               .arg(corner.name(), lead.name())
                               .arg(white)
                               .arg(area));
        }
    }
    return *failures == before;
}

/* 光字牌（用户 2026-11-27「光字牌白边收敛做类3d效果」）：缺省 56×36 的凸边框 2～3 像素，
 * 上、左两面比下、右两面亮，牌面上半比下半亮、还是绿的。按 2 倍画在黑底上量。 */
bool checkAnnunciator(int *failures)
{
    const int before = *failures;
    const QRectF rect(0.0, 0.0, 56.0, 36.0);
    const QRectF face = SymbolRenderer::annunciatorFace(rect);
    const qreal bevel = face.left() - rect.left();
    if (bevel < 2.0 || bevel > 3.0 || face.bottom() < rect.bottom() - 3.0) {
        fail(failures, QString::fromUtf8("光字牌边框宽 %1 像素，应在 2～3 像素").arg(bevel));
    }
    QImage image(112, 72, QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.scale(2.0, 2.0);
    SymbolLook look;
    look.onDark = true;
    SymbolRenderer::paint(&painter, arp::symbols::SymbolKindAnnunciatorPanel, SymbolState::Open,
                          rect, look);
    painter.end();
    const int top = qGray(image.pixel(56, 1));
    const int left = qGray(image.pixel(1, 36));
    const int bottom = qGray(image.pixel(56, 70));
    const int right = qGray(image.pixel(110, 36));
    if (qMin(top, left) < qMax(bottom, right) + 60) {
        fail(failures, QString::fromUtf8("光字牌边框不显凸：上 %1 左 %2 下 %3 右 %4")
                           .arg(top).arg(left).arg(bottom).arg(right));
    }
    const QColor upper = image.pixelColor(56, int(face.top() * 2.0) + 4);
    const QColor lower = image.pixelColor(56, int(face.bottom() * 2.0) - 3);
    const QColor middle = image.pixelColor(30, 36);
    if (qGray(upper.rgb()) <= qGray(lower.rgb()) + 20 || middle.green() < 200 ||
        middle.red() > 60 || middle.blue() > 60) {
        fail(failures, QString::fromUtf8("光字牌牌面不是上亮下暗的绿：上 %1 下 %2 中 %3")
                           .arg(upper.name(), lower.name(), middle.name()));
    }

    // 通讯中断（用户 2026-11-27「通讯中断反白不应该保留原色彩吗」）：动作的光字牌、信号灯留红色，
    // 光字牌边框整圈白，信号灯画在白底块上。
    const SymbolKind kinds[] = {arp::symbols::SymbolKindAnnunciatorPanel,
                                arp::symbols::SymbolKindSignalLamp};
    for (int k = 0; k < 2; ++k) {
        QImage cut(112, 72, QImage::Format_ARGB32);
        cut.fill(Qt::black);
        QPainter cutPainter(&cut);
        cutPainter.setRenderHint(QPainter::Antialiasing, true);
        cutPainter.scale(2.0, 2.0);
        look.interrupted = true;
        SymbolRenderer::paint(&cutPainter, kinds[k], SymbolState::Closed,
                              k == 0 ? rect : QRectF(10.0, 0.0, 36.0, 36.0), look);
        cutPainter.end();
        const QColor centre = cut.pixelColor(56, 36);
        const QColor edge = cut.pixelColor(k == 0 ? 110 : 88, k == 0 ? 70 : 69);
        if (centre.red() < 200 || centre.green() > 80 || qGray(edge.rgb()) < 240) {
            fail(failures, QString::fromUtf8("图元 %1 通讯中断时没留红色或没画白：中 %2 边 %3")
                               .arg(kinds[k])
                               .arg(centre.name(), edge.name()));
        }
    }
    return *failures == before;
}

// 手车上端触头有几道：沿离中线 6% 的竖线（避开引线，在本体以上）数有几段墨迹；colour 是
// 这条线上最亮的一点（触头的颜色）。
int handcartTipStrokes(SymbolState state, QColor *colour)
{
    QImage image(144, 144, QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    SymbolLook look;
    look.onDark = true;
    SymbolRenderer::paint(&painter, arp::symbols::SymbolKindHandcart, state,
                          QRectF(0.0, 0.0, 144.0, 144.0), look);
    painter.end();
    int strokes = 0;
    bool inside = false;
    for (int y = 0; y < 144 * 22 / 100; ++y) {
        const QColor pixel = image.pixelColor(144 * 44 / 100, y);
        const bool lit = qGray(pixel.rgb()) > 60;
        strokes += lit && !inside ? 1 : 0;
        inside = lit;
        if (qGray(pixel.rgb()) > qGray(colour->rgb())) {
            *colour = pixel;
        }
    }
    return strokes;
}

/* 手车（用户 2026-11-27「手车是否考虑合位单箭头分位双箭头」「双箭头应该有间距」「颜色需与
 * 断路器一致」）：分位上下各两道分开的尖角，合位一道；尖角取本体的位置色，合红分绿。 */
bool checkHandcart(int *failures)
{
    const int before = *failures;
    QColor red(Qt::black);
    QColor green(Qt::black);
    const int closed = handcartTipStrokes(SymbolState::Closed, &red);
    const int open = handcartTipStrokes(SymbolState::Open, &green);
    if (red.red() < 200 || red.green() > 80 || green.green() < 200 || green.red() > 80) {
        fail(failures, QString::fromUtf8("手车触头没取位置色：合位 %1，分位 %2")
                           .arg(red.name(), green.name()));
    }
    if (closed != 1 || open != 2) {
        fail(failures, QString::fromUtf8("手车触头应是合位一道、分位两道：合位 %1 道，分位 %2 道")
                           .arg(closed)
                           .arg(open));
    }
    // 引线不穿进尖角、分位断口没有线（用户 2026-11-30「需要优化刀闸需示意接线重叠」）：沿中线看，
    // 合位从尖往下到本体只有位置色的箭头杆、没有电压色引线；分位两道尖角之间是黑底。
    struct Gap {
        SymbolState state;
        int from;
        int to;
        const char *what;
    };
    const Gap gaps[] = {{SymbolState::Closed, 8, 26, "合位尖角里面"},
                        {SymbolState::Open, 6, 10, "分位断口"}};
    for (size_t g = 0; g < 2; ++g) {
        QImage image(144, 144, QImage::Format_ARGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        SymbolLook look;
        look.onDark = true;
        look.voltageKv = 35.0;
        SymbolRenderer::paint(&painter, arp::symbols::SymbolKindHandcart, gaps[g].state,
                              QRectF(0.0, 0.0, 144.0, 144.0), look);
        painter.end();
        const bool closedTip = gaps[g].state == SymbolState::Closed;
        for (int y = 144 * gaps[g].from / 100; y <= 144 * gaps[g].to / 100; ++y) {
            // 合位：这一段只许是合位红的箭头杆（35kV 引线是黄，绿分量高）；分位：黑底。
            const QColor top = image.pixelColor(72, y);
            const QColor bottom = image.pixelColor(72, 143 - y);
            const bool bad = closedTip ? (top.green() > 120 || bottom.green() > 120)
                                       : (qGray(top.rgb()) > 40 || qGray(bottom.rgb()) > 40);
            if (bad) {
                fail(failures, QString::fromUtf8("手车%1有线穿过（y=%2）").arg(QString::fromUtf8(gaps[g].what)).arg(y));
                break;
            }
        }
        // 尖角与本体隔开（用户 2026-11-30「手车箭头是否过于靠近断路器图元」）：连杆旁边（离中线
        // 6%）从尖角的脚到本体顶边之间是黑底。
        const int from = gaps[g].state == SymbolState::Closed ? 21 : 25;
        for (int y = 144 * from / 100; y <= 144 * 27 / 100; ++y) {
            if (qGray(image.pixel(144 * 44 / 100, y)) > 40 || qGray(image.pixel(144 * 44 / 100, 143 - y)) > 40) {
                fail(failures, QString::fromUtf8("手车尖角贴着本体，没有隔开（y=%1）").arg(y));
                break;
            }
        }
    }
    return *failures == before;
}

// 颜色相近：三个分量都差不到 40（抗锯齿的边上会掺一点底色）。
bool nearColor(const QColor &a, const QColor &b)
{
    return qAbs(a.red() - b.red()) < 40 && qAbs(a.green() - b.green()) < 40 &&
           qAbs(a.blue() - b.blue()) < 40;
}

/* 通讯中断白底块、检修黄底块（用户 2026-11-27「优化反白区域」）：只铺在图形本体上，不铺满图元框；
 * 伸出底块的引线在黑底上照常是电压色，浅底上照常画出来。48×48 的图元放大 2 倍画，按逻辑坐标
 * 取点。 */
bool checkStatusBackdrop(int *failures)
{
    const int before = *failures;
    const QColor voltage = arp::ui::SymbolColors::voltage(10.0);
    struct Probe
    {
        SymbolKind kind;
        bool onDark;
        bool tagged;
        QPointF corner;   // 块外、引线外的一点：黑底上应是黑
        QPointF block;    // 块里、图形外的一点：应是底块色
        QPointF lead;     // 块外的引线：黑底上电压色，浅底上墨色
    };
    const Probe probes[] = {
        {arp::symbols::SymbolKindCurrentTransformer, true, false, QPointF(3, 3), QPointF(13.5, 24),
         QPointF(24, 4)},
        {arp::symbols::SymbolKindBreaker, true, false, QPointF(6, 24), QPointF(16, 24),
         QPointF(24, 2)},
        {arp::symbols::SymbolKindCurrentTransformer, true, true, QPointF(3, 3), QPointF(13.5, 24),
         QPointF(24, 4)},
        {arp::symbols::SymbolKindBreaker, false, false, QPointF(6, 24), QPointF(16, 24),
         QPointF(24, 2)},
    };
    const int count = sizeof(probes) / sizeof(probes[0]);
    for (int i = 0; i < count; ++i) {
        const Probe &probe = probes[i];
        const QColor ground = probe.onDark ? QColor(Qt::black) : QColor(Qt::white);
        QImage image(96, 96, QImage::Format_ARGB32);
        image.fill(ground);
        QPainter painter(&image);
        painter.scale(2.0, 2.0);
        SymbolLook look;
        look.onDark = probe.onDark;
        look.voltageKv = 10.0;
        look.interrupted = !probe.tagged;
        look.tagged = probe.tagged;
        SymbolRenderer::paint(&painter, probe.kind, SymbolState::Closed, QRectF(0, 0, 48, 48),
                              look);
        painter.end();
        const QColor corner = image.pixelColor((probe.corner * 2.0).toPoint());
        const QColor block = image.pixelColor((probe.block * 2.0).toPoint());
        const QColor lead = image.pixelColor((probe.lead * 2.0).toPoint());
        const QColor blockColor = probe.tagged ? arp::ui::SymbolColors::maintenanceTag()
                                               : arp::ui::SymbolColors::interruptedBlock();
        const bool leadOk = probe.onDark ? nearColor(lead, voltage) : qGray(lead.rgb()) < 128;
        if (corner != ground || !nearColor(block, blockColor) || !leadOk) {
            fail(failures, QString::fromUtf8("图元 %1 %2%3底块不贴身或引线不对：角 %4 块 %5 "
                                             "引线 %6")
                               .arg(probe.kind)
                               .arg(probe.onDark ? QString::fromUtf8("黑底")
                                                 : QString::fromUtf8("浅底"),
                                    probe.tagged ? QString::fromUtf8("检修")
                                                 : QString::fromUtf8("通讯中断"),
                                    corner.name(), block.name(), lead.name()));
        }
    }
    return *failures == before;
}

// onDark：黑底（运行画面、组态画布和图元库的底色），否则白底（draw 的纸面）。
bool writeGallery(const QString &path, bool onDark)
{
    const QList<SymbolKindInfo> kinds = SymbolKindTable::all();
    const int labelWidth = 220;
    const int cellWidth = 120;
    const int headerHeight = 44;
    const int rowHeight = 120;
    const int voltageRows = 2;
    const int rows = kinds.size() + voltageRows;
    QImage image(labelWidth + kStateCount * cellWidth + 2 * kMargin,
                 headerHeight + rows * rowHeight + 2 * kMargin, QImage::Format_RGB32);
    image.fill(onDark ? Qt::black : Qt::white);
    QPainter painter(&image);
    SymbolLook look;
    look.onDark = onDark;
    painter.setPen(onDark ? Qt::white : Qt::black);
    for (int s = 0; s < kStateCount; ++s) {
        const QRectF header(kMargin + labelWidth + s * cellWidth, kMargin, cellWidth, headerHeight);
        painter.drawText(header, Qt::AlignCenter, stateName(kAllStates[s]));
    }
    for (int r = 0; r < rows; ++r) {
        const qreal top = kMargin + headerHeight + r * rowHeight;
        if (r < kinds.size()) {
            const SymbolKindInfo &info = kinds.at(r);
            const QRectF label(kMargin, top + 8, labelWidth - 12, rowHeight - 16);
            SymbolRenderer::paintName(&painter, label,
                                      info.name + QString::fromLatin1("  (%1)").arg(static_cast<int>(info.kind)), look);
            for (int s = 0; s < kStateCount; ++s) {
                const QRectF cell(kMargin + labelWidth + s * cellWidth, top, cellWidth, rowHeight);
                // 动态元件不看位置态：各列画示意值，「分」列画反向（潮流朝左）、「合」列画越限、
                // 「通讯中断」列画数据不可信（***），看得出它们在运行中的几种样子。
                SymbolLook cellLook = look;
                if (SymbolRenderer::isGauge(info.kind)) {
                    cellLook = SymbolRenderer::gaugeSample(info.kind, look);
                    const bool tap = info.kind == arp::symbols::SymbolKindTapChanger;
                    if (kAllStates[s] == SymbolState::Open) {
                        // 档位没有负的：「分」列画正在降档；其余画反向（表盘、棒图是超下限）。
                        if (!tap) {
                            cellLook.gaugeValue = -cellLook.gaugeValue;
                        }
                        cellLook.gaugeAux = -cellLook.gaugeAux;
                    } else if (kAllStates[s] == SymbolState::Closed) {
                        // 档位越限画超出最高档（18/17），其余照示意值画越限。
                        if (tap) {
                            cellLook.gaugeValue = cellLook.gaugeMax + 1.0;
                        }
                        cellLook.overLimit = true;
                    } else if (kAllStates[s] == SymbolState::CommBreak) {
                        cellLook.gaugeHasValue = false;
                        cellLook.gaugeHasAux = false;
                        cellLook.text = QStringLiteral("***");
                    }
                }
                SymbolRenderer::paint(&painter, info.kind, kAllStates[s], fitInCell(info.size, cell.adjusted(8, 8, -8, -8)), cellLook);
            }
        } else {
            // 母线按额定电压着色：110 kV 与 10 kV 各一行，只画常态。
            const double kv = r == kinds.size() ? 110.0 : 10.0;
            const SymbolKindInfo bus = SymbolKindTable::info(arp::symbols::SymbolKindBusbar);
            const QRectF label(kMargin, top + 8, labelWidth - 12, rowHeight - 16);
            SymbolRenderer::paintName(&painter, label,
                                      QString::fromUtf8("母线 %1 kV").arg(kv, 0, 'f', 0), look);
            SymbolLook voltageLook = look;
            voltageLook.voltageKv = kv;
            const QRectF cell(kMargin + labelWidth, top, cellWidth, rowHeight);
            SymbolRenderer::paint(&painter, bus.kind, SymbolState::Normal, fitInCell(bus.size, cell.adjusted(8, 8, -8, -8)), voltageLook);
        }
    }
    painter.end();
    return image.save(path, "PNG");
}

/* 示例画面上一个元件实际占的框：基本图形和表格、曲线按存的宽高画；图元按缺省尺寸的中心缩放到存的
 * 宽高（element_geometry.cpp），存的 x、y 是缺省尺寸框的左上角。 */
QRectF shownBox(const arp::canvas::Element &e)
{
    const SymbolKind kind = static_cast<SymbolKind>(e.graId);
    const bool framed = !arp::canvas::shapeKindOf(e).isEmpty() ||
                        kind == arp::symbols::SymbolKindTelemetryTable ||
                        kind == arp::symbols::SymbolKindDigitalTable ||
                        kind == arp::symbols::SymbolKindRealtimeCurve ||
                        kind == arp::symbols::SymbolKindHistCurve ||
                        kind == arp::symbols::SymbolKindStatChart;
    const QSizeF base = framed ? QSizeF(e.width, e.height) : SymbolKindTable::info(kind).size;
    const QSizeF size(e.width > 0.0 ? e.width : base.width(),
                      e.height > 0.0 ? e.height : base.height());
    const QPointF center(e.x + base.width() / 2.0, e.y + base.height() / 2.0);
    return QRectF(center.x() - size.width() / 2.0, center.y() - size.height() / 2.0,
                  size.width(), size.height());
}

/* 一个关联在点表里查得到：遥测、遥信按样例点表加第 3 张画面的测试点，遥控、遥设按样例点表。 */
bool bindingKnown(const arp::canvas::PointBinding &binding, int analog, int digital, int control,
                  int set)
{
    const qint64 id = binding.signalId;
    switch (binding.tableKind) {
    case arp::canvas::PointTableKind::RtAnalog:
        return id >= 1 && id <= analog;
    case arp::canvas::PointTableKind::RtDigital:
        return id >= 1 && id <= digital;
    case arp::canvas::PointTableKind::RtControl:
        return id >= 1 && id <= control;
    case arp::canvas::PointTableKind::ArpSet:
        return id >= 1 && id <= set;
    case arp::canvas::PointTableKind::NodeStatus:
        return id == 1;
    default:
        return false;
    }
}

/* 示例画面（总览、监视）的公共检查：画面号、1920 × 1000、三个跳转按钮跳画面 1、2、3（当前那个
 * 铺底色），元件都在画面里、互不重叠，关联、表格行、曲线、双网和辅助遥测的点都查得到。 */
void checkMonitorPicture(const arp::canvas::Document &document, qint64 picId,
                         const QString &what, int *failures)
{
    QList<arp::canvas::RtAnalogRow> analog;
    QList<arp::canvas::RtDigitalRow> digital;
    QList<arp::canvas::RtControlRow> control;
    QList<arp::canvas::ArpSetRow> set;
    arp::canvas::MockData::fillSamplePointTables(&analog, &digital, &control, nullptr,
                                                       &set);
    QList<arp::canvas::RtAnalogRow> extraAnalog;
    QList<arp::canvas::RtDigitalRow> extraDigital;
    arp::canvas::MockData::fillMonitorPointTables(&extraAnalog, &extraDigital);
    const int analogCount = analog.size() + extraAnalog.size();
    const int digitalCount = digital.size() + extraDigital.size();
    if (extraAnalog.isEmpty() || extraAnalog.first().YCSIGNALID != analog.size() + 1 ||
        extraDigital.isEmpty() || extraDigital.first().YXSIGNALID != digital.size() + 1) {
        fail(failures, QString::fromUtf8("第 3 张画面的测试点应接在样例点表之后编号"));
    }

    const arp::canvas::SceneData &data = document.sceneData();
    if (document.picFile().picId != picId || data.props().width != 1920.0 ||
        data.props().height != 1000.0) {
        fail(failures, what + QString::fromUtf8(" 应是画面 %1、1920 × 1000").arg(picId));
    }
    QList<qint64> targets;
    int current = 0;
    const QRectF page(0.0, 0.0, 1920.0, 1000.0);
    const QList<arp::canvas::Element> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        const arp::canvas::Element &e = elements.at(i);
        if (e.style.linkType == 1) {
            targets << e.style.targetPicId;
            current += (e.style.targetPicId == picId && e.style.filled) ? 1 : 0;
        }
        const QRectF box = shownBox(e);
        if (!page.contains(box)) {
            fail(failures, what + QString::fromUtf8(" 的元件 %1 超出画面").arg(e.label));
        }
        for (int j = 0; j < i; ++j) {
            if (box.intersects(shownBox(elements.at(j)))) {
                fail(failures, what + QString::fromUtf8(" 的元件 %1 与 %2 重叠")
                                          .arg(e.label, elements.at(j).label));
            }
        }
        for (int r = 0; r < e.table.rows.size(); ++r) {
            const qint64 id = e.table.rows.at(r).signalId;
            const int limit = e.graId == arp::symbols::SymbolKindDigitalTable ? digital.size()
                                                                              : analog.size();
            if (id < 1 || id > limit) {
                fail(failures, what + QString::fromUtf8(" 的表格行关联了点表里没有的点 %1").arg(id));
            }
        }
        for (int c = 0; c < e.chart.style.curves.size(); ++c) {
            const qint64 id = e.chart.style.curves.at(c).signalId;
            if (id < 1 || id > analog.size()) {
                fail(failures, what + QString::fromUtf8(" 的曲线关联了点表里没有的遥测 %1").arg(id));
            }
        }
        const qint64 extras[] = {e.netAYxId, e.netBYxId};
        for (int n = 0; n < 2; ++n) {
            if (SymbolRenderer::isDualNet(static_cast<SymbolKind>(e.graId)) &&
                (extras[n] < 1 || extras[n] > digitalCount)) {
                fail(failures, what + QString::fromUtf8(" 的双网元件 %1 没关联 A/B 网遥信").arg(e.label));
            }
        }
        if (e.auxYcId != 0 && (e.auxYcId < 1 || e.auxYcId > analogCount)) {
            fail(failures, what + QString::fromUtf8(" 的辅助遥测 %1 查不到").arg(e.auxYcId));
        }
    }
    std::sort(targets.begin(), targets.end());
    const QList<qint64> pictures = QList<qint64>()
                                   << arp::canvas::MockData::kMainPictureId
                                   << arp::canvas::MockData::kOverviewPictureId
                                   << arp::canvas::MockData::kMonitorPictureId;
    if (targets != pictures || current != 1) {
        fail(failures, what + QString::fromUtf8(" 顶部应有跳到画面 1、2、3 的三个按钮，当前画面那个"
                                                "铺底色：按钮 %1 个，当前 %2 个")
                                  .arg(targets.size())
                                  .arg(current));
    }
    const QList<arp::canvas::PointBinding> &bindings = data.bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        if (!bindingKnown(bindings.at(i), analogCount, digitalCount, control.size(),
                          set.size())) {
            fail(failures, what + QString::fromUtf8(" 的元件关联了点表里没有的点 %1")
                                      .arg(bindings.at(i).signalId));
        }
    }
}

/* 第 2、3 张示例画面（2026-11-30 实机「元件未完整展示」）：版面、跳转、关联照上面的公共检查；
 * 总览只关联样例点表里已有的点（写库预置、Debian 104 测试库不加点也能刷新）；三张画面合起来，
 * 新能源动态元件、曲线统计、二次、运行状态、四遥显示各组的元件一个不缺。 */
bool checkSamplePictures(int *failures)
{
    const int before = *failures;
    arp::canvas::Document overview;
    arp::canvas::MockData::fillSampleOverviewDocument(&overview);
    checkMonitorPicture(overview, arp::canvas::MockData::kOverviewPictureId,
                        QString::fromUtf8("总览画面"), failures);
    arp::canvas::Document monitor;
    arp::canvas::MockData::fillSampleMonitorDocument(&monitor);
    checkMonitorPicture(monitor, arp::canvas::MockData::kMonitorPictureId,
                        QString::fromUtf8("监视画面"), failures);

    QList<arp::canvas::RtAnalogRow> analog;
    QList<arp::canvas::RtDigitalRow> digital;
    arp::canvas::MockData::fillSamplePointTables(&analog, &digital, nullptr, nullptr,
                                                       nullptr);
    const QList<arp::canvas::PointBinding> &bindings = overview.sceneData().bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        const arp::canvas::PointBinding &b = bindings.at(i);
        const bool extra =
            (b.tableKind == arp::canvas::PointTableKind::RtAnalog && b.signalId > analog.size()) ||
            (b.tableKind == arp::canvas::PointTableKind::RtDigital && b.signalId > digital.size());
        if (extra) {
            fail(failures, QString::fromUtf8("总览画面只该关联样例点表里已有的点：%1").arg(b.signalId));
        }
    }

    arp::canvas::Document main;
    arp::canvas::MockData::fillSampleDocument(&main);
    QList<qint64> shown;
    const arp::canvas::Document *documents[] = {&main, &overview, &monitor};
    for (int d = 0; d < 3; ++d) {
        const QList<arp::canvas::Element> &elements = documents[d]->sceneData().elements();
        for (int i = 0; i < elements.size(); ++i) {
            shown << elements.at(i).graId;
        }
    }
    const QList<SymbolKindInfo> kinds = SymbolKindTable::all();
    for (int i = 0; i < kinds.size(); ++i) {
        const SymbolKindInfo &info = kinds.at(i);
        const bool monitored = info.grpId == arp::symbols::kGrpCurveStat ||
                               info.grpId == arp::symbols::kGrpSecondary ||
                               info.grpId == arp::symbols::kGrpRunStatus ||
                               info.grpId == arp::symbols::kGrpFourRemote ||
                               (info.grpId == arp::symbols::kGrpNewEnergy &&
                                SymbolRenderer::isGauge(info.kind));
        if (monitored && !shown.contains(static_cast<qint64>(info.kind))) {
            fail(failures, QString::fromUtf8("三张示例画面都没放 %1（%2）")
                               .arg(info.name)
                               .arg(static_cast<int>(info.kind)));
        }
    }
    return *failures == before;
}

/* 截图用的实时断面：样例点表和第 3 张画面测试点的初值，品质照点表（#5 集电线通讯中断）。开关位置
 * 的双位值（01 分、10 合、11 不定）按实时库的单点值给：合 1、分 0、不定 2。 */
void fillSampleLive(arp::realtime::MemoryLiveDataSource *source,
                    arp::canvas::RuntimeCatalog *catalog)
{
    QList<arp::canvas::RtAnalogRow> analog;
    QList<arp::canvas::RtDigitalRow> digital;
    QList<arp::canvas::RtControlRow> control;
    arp::canvas::MockData::fillSamplePointTables(&analog, &digital, &control, nullptr,
                                                       nullptr);
    QList<arp::canvas::RtAnalogRow> extraAnalog;
    QList<arp::canvas::RtDigitalRow> extraDigital;
    arp::canvas::MockData::fillMonitorPointTables(&extraAnalog, &extraDigital);
    analog << extraAnalog;
    digital << extraDigital;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = 0; i < analog.size(); ++i) {
        arp::realtime::LivePoint point;
        point.value = analog.at(i).REALVALUE;
        point.status = analog.at(i).STATUS;
        point.timeTag = now;
        source->setAnalog(analog.at(i).YCSIGNALID, point);
        catalog->analogUnits.insert(analog.at(i).YCSIGNALID, analog.at(i).valueUnitName);
    }
    for (int i = 0; i < digital.size(); ++i) {
        const arp::canvas::RtDigitalRow &row = digital.at(i);
        arp::realtime::LivePoint point;
        point.value = row.REALVALUE;
        if (row.YXSIGNALNAME.endsWith(QString::fromUtf8("位置"))) {
            point.value = row.REALVALUE == 2 ? 1.0 : (row.REALVALUE == 1 ? 0.0 : 2.0);
        }
        point.status = row.STATUS;
        point.timeTag = now;
        source->setDigital(row.YXSIGNALID, point);
        // 遥控按钮按设备的位置遥信显示实际合分（RTDIGITAL.LINKCTRLID）。
        for (int c = 0; c < control.size(); ++c) {
            if (row.EQUIPID != 0 && control.at(c).EQUIPID == row.EQUIPID &&
                row.YXSIGNALNAME.endsWith(QString::fromUtf8("位置"))) {
                catalog->linkedDigitalByCtrl.insert(control.at(c).CTRLSIGNALID, row.YXSIGNALID);
            }
        }
    }
}

/* 示例画面按运行画面画：picture 为 1、2、3。主接线图按样例的初始位置态着色；总览、监视按样例
 * 初值走一遍刷新器（fillSampleLive），表格、表盘、棒图、数码管、光字牌、压板、双网都带值。 */
bool writePicture(const QString &path, qint64 picture)
{
    arp::canvas::Document document;
    if (picture == arp::canvas::MockData::kOverviewPictureId) {
        arp::canvas::MockData::fillSampleOverviewDocument(&document);
    } else if (picture == arp::canvas::MockData::kMonitorPictureId) {
        arp::canvas::MockData::fillSampleMonitorDocument(&document);
    } else {
        arp::canvas::MockData::fillSampleDocument(&document);
    }
    arp::canvas::WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);

    const QMap<QString, SymbolState> states =
        arp::canvas::MockData::sampleElementStates(document.sceneData());
    for (QMap<QString, SymbolState>::const_iterator it = states.constBegin();
         it != states.constEnd(); ++it) {
        scene.setElementState(it.key(), it.value());
    }
    arp::realtime::MemoryLiveDataSource source;
    arp::canvas::SldRefresher refresher;
    if (picture != arp::canvas::MockData::kMainPictureId) {
        arp::canvas::RuntimeCatalog catalog;
        fillSampleLive(&source, &catalog);
        scene.setAnalogUnits(catalog.analogUnits);
        const QList<arp::canvas::ElementBinding> bindings =
            arp::canvas::compileBindings(document.sceneData(), catalog);
        refresher.setSource(&source);
        refresher.setBindings(bindings);
        refresher.refreshAt(QDateTime::currentMSecsSinceEpoch());
        for (int i = 0; i < bindings.size(); ++i) {
            if (bindings.at(i).kind != arp::canvas::RuntimeKind::Unbound) {
                scene.applyDisplayState(refresher.stateOf(bindings.at(i).elementId));
            }
        }
    }

    arp::canvas::WiringView view;
    view.setWiringScene(&scene);
    view.resize(1920, 1000);
    view.show();
    view.fitInView(QRectF(0.0, 0.0, 1920.0, 1000.0), Qt::KeepAspectRatio);
    for (int i = 0; i < 3; ++i) {
        QCoreApplication::processEvents();
    }
    const QPixmap pixmap = view.grab();
    view.hide();
    return pixmap.save(path, "PNG");
}

bool checkWindDirectionEdgeCases(int *failures)
{
    const int before = *failures;
    const double nanVal = std::numeric_limits<double>::quiet_NaN();
    const double infVal = std::numeric_limits<double>::infinity();
    if (!SymbolRenderer::windDirectionName(nanVal).isEmpty() ||
        !SymbolRenderer::windDirectionName(infVal).isEmpty() ||
        !SymbolRenderer::windDirectionName(-infVal).isEmpty()) {
        fail(failures, QString::fromUtf8("风向坏值（NaN/±Inf）应返回空串"));
    }
    if (SymbolRenderer::windDirectionName(0.0) != QString::fromUtf8("北风") ||
        SymbolRenderer::windDirectionName(90.0) != QString::fromUtf8("东风") ||
        SymbolRenderer::windDirectionName(-45.0) != QString::fromUtf8("西北风") ||
        SymbolRenderer::windDirectionName(720.0) != QString::fromUtf8("北风")) {
        fail(failures, QString::fromUtf8("风向八方位归一化不正确"));
    }
    QImage img(160, 160, QImage::Format_ARGB32);
    img.fill(Qt::black);
    QPainter painter(&img);
    SymbolLook look;
    look.onDark = true;
    look.gaugeHasValue = true;
    look.gaugeValue = nanVal;
    SymbolRenderer::paint(&painter, arp::symbols::SymbolKindWindDirection, SymbolState::Normal,
                          QRectF(10.0, 10.0, 140.0, 140.0), look);
    return *failures == before;
}

void printUsage()
{
    out() << QString::fromUtf8("用法：%1 [--snap <目录>] [--help] [--version]\n").arg(kProgram);
    out() << QString::fromUtf8("  无参数：运行自检，通过返回 0。\n");
    out() << QString::fromUtf8("  --snap <目录>：另外在目录里输出 symbols_gallery.png、symbols_gallery_dark.png、main_wiring.png、overview.png 与 monitor.png。\n");
    out().flush();
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();

    bool snap = false;
    QString snapDir;
    for (int i = 1; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QString::fromLatin1("--help")) {
            printUsage();
            return 0;
        }
        if (arg == QString::fromLatin1("--version")) {
            out() << kProgram << " 1.0\n";
            out().flush();
            return 0;
        }
        if (arg == QString::fromLatin1("--snap")) {
            if (i + 1 >= args.size()) {
                err() << kProgram << QString::fromUtf8(": --snap 需要目录参数\n");
                err().flush();
                return 2;
            }
            snap = true;
            snapDir = args.at(++i);
            continue;
        }
        err() << kProgram << QString::fromUtf8(": 未知参数 ") << arg << "\n";
        err().flush();
        return 2;
    }

    int failures = 0;
    checkTable(&failures);
    checkGallery(&failures);
    checkSample(&failures);
    checkSamplePoints(&failures);
    checkSampleStates(&failures);
    checkWindings(&failures);
    checkDualNet(&failures);
    checkGauges(&failures);
    checkGaugeLooks(&failures);
    checkMonitorGauges(&failures);
    checkSevenSegment(&failures);
    checkPortsAlike(&failures);
    checkAnnunciator(&failures);
    checkHandcart(&failures);
    checkStatusBackdrop(&failures);
    checkStationBackdrop(&failures);
    checkSamplePictures(&failures);
    checkWindDirectionEdgeCases(&failures);
    if (failures != 0) {
        out() << kProgram << QString::fromUtf8(": 失败 %1 项\n").arg(failures);
        out().flush();
        return 1;
    }
    arp::canvas::Document sample;
    arp::canvas::MockData::fillSampleDocument(&sample);
    out() << QString::fromUtf8("图元种类 %1 个，每个种类 %2 个状态均已画出，合红分绿与端子检查通过；"
                               "样例图元 %3 个（含基本图形），连线 %4 条；总览、监视画面检查通过。\n")
                 .arg(SymbolKindTable::all().size())
                 .arg(kStateCount)
                 .arg(sample.sceneData().elements().size())
                 .arg(sample.sceneData().wires().size());
    out().flush();

    if (snap) {
        // 截图按产品的界面字体画（arp_client、arp_studio 启动时都设），不然图元里的字是 Qt 的缺省
        // 字体（中文 Windows 上是宋体），和实机不一样。只在检查之后设，不影响上面的检查。
        arp::ui::Metrics::applyFont(&app);
        QDir dir(snapDir);
        if (!dir.mkpath(QStringLiteral("."))) {
            err() << kProgram << QString::fromUtf8(": 无法创建目录 ") << snapDir << "\n";
            err().flush();
            return 1;
        }
        const QString gallery = dir.filePath(QStringLiteral("symbols_gallery.png"));
        const QString galleryDark = dir.filePath(QStringLiteral("symbols_gallery_dark.png"));
        const QString wiring = dir.filePath(QStringLiteral("main_wiring.png"));
        if (!writeGallery(gallery, false) || !writeGallery(galleryDark, true)) {
            err() << kProgram << QString::fromUtf8(": 写入失败 ") << gallery << "\n";
            err().flush();
            return 1;
        }
        const QString overview = dir.filePath(QStringLiteral("overview.png"));
        const QString monitor = dir.filePath(QStringLiteral("monitor.png"));
        if (!writePicture(wiring, arp::canvas::MockData::kMainPictureId) ||
            !writePicture(overview, arp::canvas::MockData::kOverviewPictureId) ||
            !writePicture(monitor, arp::canvas::MockData::kMonitorPictureId)) {
            err() << kProgram << QString::fromUtf8(": 写入失败 ") << wiring << "\n";
            err().flush();
            return 1;
        }
        out() << gallery << "\n" << wiring << "\n" << overview << "\n" << monitor << "\n";
        out().flush();
    }
    return 0;
}
