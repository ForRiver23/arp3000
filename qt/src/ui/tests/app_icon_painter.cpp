#include "app_icon_painter.h"

#include <QColor>
#include <QDir>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QVector>

#include <initializer_list>

namespace arp {
namespace ui {

namespace {

const qreal kGrid = 48.0;
// 图形的线宽（格）。16 像素时折算不到 1.5 像素，按 1.5 像素算，小图上线不糊。
const qreal kStroke = 3.6;
const qreal kMinStrokePx = 1.5;

const QColor kWhite(255, 255, 255);
// 后台程序共用的色块。
const QColor kServiceTile(36, 46, 61);

// 强调色（图形里的一部分，或后台程序图形的颜色）。
const QColor kAmber(247, 181, 0);
const QColor kRed(242, 85, 90);
const QColor kGreen(61, 214, 140);
const QColor kCyan(56, 189, 248);
const QColor kOrange(251, 146, 60);
const QColor kLime(74, 222, 128);
const QColor kViolet(167, 139, 250);
const QColor kGold(251, 191, 36);
const QColor kSky(96, 165, 250);
const QColor kCoral(248, 113, 113);
const QColor kTeal(45, 212, 191);

QVector<QPointF> pts(std::initializer_list<qreal> xy)
{
    QVector<QPointF> out;
    const qreal *p = xy.begin();
    for (size_t i = 0; i + 1 < xy.size(); i += 2) {
        out.append(QPointF(p[i], p[i + 1]));
    }
    return out;
}

/* 在 48 格网格上画图形的小工具：坐标是格，线宽由边长换算。 */
class Pen {
public:
    Pen(QPainter *painter, int side)
        : m_painter(painter)
        , m_scale(side / kGrid)
    {
        m_width = qMax(kStroke, kMinStrokePx / m_scale);
    }

    qreal width() const { return m_width; }

    void stroke(const QColor &color, qreal factor = 1.0)
    {
        m_painter->setPen(QPen(color, m_width * factor, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        m_painter->setBrush(Qt::NoBrush);
    }
    void fill(const QColor &color)
    {
        m_painter->setPen(Qt::NoPen);
        m_painter->setBrush(color);
    }
    void line(qreal x1, qreal y1, qreal x2, qreal y2) { m_painter->drawLine(QLineF(x1, y1, x2, y2)); }
    void poly(const QVector<QPointF> &points, bool closed = false)
    {
        if (closed) {
            m_painter->drawPolygon(points.constData(), points.size());
        } else {
            m_painter->drawPolyline(points.constData(), points.size());
        }
    }
    void rect(qreal x, qreal y, qreal w, qreal h, qreal radius)
    {
        m_painter->drawRoundedRect(QRectF(x, y, w, h), radius, radius);
    }
    void circle(qreal cx, qreal cy, qreal r) { m_painter->drawEllipse(QPointF(cx, cy), r, r); }
    void arc(qreal cx, qreal cy, qreal r, qreal startDeg, qreal spanDeg)
    {
        QPainterPath p;
        const QRectF box(cx - r, cy - r, r * 2.0, r * 2.0);
        p.arcMoveTo(box, startDeg);
        p.arcTo(box, startDeg, spanDeg);
        m_painter->drawPath(p);
    }
    /* 实心箭头：尖在 (x, y)，朝 (dx, dy)（单位向量）。 */
    void head(qreal x, qreal y, qreal dx, qreal dy, qreal size, const QColor &color)
    {
        fill(color);
        const QPointF tip(x, y);
        const QPointF dir(dx, dy);
        const QPointF back = tip - dir * size;
        const QPointF side(-dy * size * 0.75, dx * size * 0.75);
        poly(QVector<QPointF>() << tip << back + side << back - side, true);
    }

private:
    QPainter *m_painter;
    qreal m_scale;
    qreal m_width;
};

/* 色块：四周各留 3 格，圆角 10 格；上浅下深，深一档的细边。 */
void tile(QPainter *painter, const QColor &base, int side)
{
    const QRectF box(3.0, 3.0, 42.0, 42.0);
    QLinearGradient shade(box.topLeft(), box.bottomLeft());
    shade.setColorAt(0.0, base.lighter(122));
    shade.setColorAt(1.0, base);
    const qreal edge = qMax(0.8, 1.0 / (side / kGrid));
    painter->setPen(QPen(base.darker(150), edge));
    painter->setBrush(shade);
    painter->drawRoundedRect(box.adjusted(edge / 2.0, edge / 2.0, -edge / 2.0, -edge / 2.0), 10.0, 10.0);
}

/* 圆柱（数据库）：顶面椭圆、侧面；中间一道分隔弧。 */
void cylinder(Pen &pen, qreal cx, qreal top, qreal width, qreal height, const QColor &body,
              const QColor &line)
{
    const qreal rx = width / 2.0;
    const qreal ry = width / 6.0;
    QPainterPath shape;
    shape.moveTo(cx - rx, top);
    shape.lineTo(cx - rx, top + height);
    shape.arcTo(QRectF(cx - rx, top + height - ry, width, ry * 2.0), 180.0, 180.0);
    shape.lineTo(cx + rx, top);
    shape.arcTo(QRectF(cx - rx, top - ry, width, ry * 2.0), 0.0, 180.0);
    pen.fill(body);
    pen.poly(shape.toFillPolygon(), true);
    pen.stroke(line, 0.55);
    pen.arc(cx, top, rx, 180.0, 180.0);
    pen.arc(cx, top + height / 2.0, rx, 180.0, 180.0);
}

/* 齿轮：八个齿的实心圆盘，中间挖空。 */
void gear(QPainter *painter, qreal cx, qreal cy, qreal r, const QColor &color, const QColor &hole)
{
    QPainterPath teeth;
    for (int i = 0; i < 8; ++i) {
        QPainterPath tooth;
        tooth.addRoundedRect(QRectF(-r * 0.28, -r * 1.25, r * 0.56, r * 0.6), 0.6, 0.6);
        QTransform turn;
        turn.translate(cx, cy);
        turn.rotate(45.0 * i);
        teeth.addPath(turn.map(tooth));
    }
    teeth.addEllipse(QPointF(cx, cy), r, r);
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawPath(teeth.simplified());
    painter->setBrush(hole);
    painter->drawEllipse(QPointF(cx, cy), r * 0.42, r * 0.42);
}

/* 扳手：斜放的柄，上端开口的头。 */
void wrench(QPainter *painter, qreal cx, qreal cy, const QColor &color, const QColor &mouth)
{
    painter->save();
    painter->translate(cx, cy);
    painter->rotate(-45.0);
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawRoundedRect(QRectF(-2.6, -2.0, 5.2, 15.0), 2.4, 2.4);
    painter->drawEllipse(QPointF(0.0, -5.0), 6.2, 6.2);
    painter->setBrush(mouth);
    painter->drawRect(QRectF(-2.2, -12.0, 4.4, 6.2));
    painter->restore();
}

/* 铅笔：斜放，尖朝左下。 */
void pencil(QPainter *painter, qreal tipX, qreal tipY)
{
    painter->save();
    painter->translate(tipX, tipY);
    painter->rotate(-45.0);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(255, 226, 170));
    painter->drawPolygon(QPolygonF(pts({0.0, 0.0, 6.0, -3.6, 6.0, 3.6})));
    painter->setBrush(QColor(60, 60, 60));
    painter->drawPolygon(QPolygonF(pts({0.0, 0.0, 2.2, -1.3, 2.2, 1.3})));
    painter->setBrush(kAmber);
    painter->drawRect(QRectF(6.0, -3.6, 15.0, 7.2));
    painter->setBrush(kRed);
    painter->drawRoundedRect(QRectF(20.0, -3.6, 4.6, 7.2), 1.4, 1.4);
    painter->restore();
}

void drawClient(QPainter *painter, Pen &pen)
{
    // 主接线：母线、两条出线；左边断路器合（红色实心），右边分（绿色空心），出线朝下。
    pen.stroke(kWhite);
    pen.line(11.0, 14.0, 37.0, 14.0);
    pen.stroke(kWhite, 0.8);
    pen.line(18.0, 14.0, 18.0, 33.0);
    pen.line(30.0, 14.0, 30.0, 33.0);
    pen.fill(kRed);
    pen.rect(14.0, 19.0, 8.0, 8.0, 1.6);
    pen.fill(QColor(31, 58, 95));
    pen.rect(26.0, 19.0, 8.0, 8.0, 1.6);
    pen.stroke(kGreen, 0.8);
    pen.rect(26.0, 19.0, 8.0, 8.0, 1.6);
    pen.head(18.0, 37.5, 0.0, 1.0, 4.5, kWhite);
    pen.head(30.0, 37.5, 0.0, 1.0, 4.5, kWhite);
    Q_UNUSED(painter);
}

void drawStudio(QPainter *painter, Pen &pen)
{
    // 画图：网格点、一段接线（母线、出线、开关），一支铅笔。
    pen.fill(QColor(255, 255, 255, 90));
    for (int x = 0; x < 4; ++x) {
        for (int y = 0; y < 4; ++y) {
            pen.circle(12.0 + x * 8.0, 12.0 + y * 8.0, 0.9);
        }
    }
    pen.stroke(kWhite);
    pen.line(11.0, 15.0, 27.0, 15.0);
    pen.stroke(kWhite, 0.8);
    pen.line(17.0, 15.0, 17.0, 34.0);
    pen.rect(13.5, 20.5, 7.0, 7.0, 1.4);
    pencil(painter, 19.0, 37.0);
}

void drawMaint(QPainter *painter, Pen &pen, const QColor &tileColor)
{
    // 维护：数据库（圆柱）和一把扳手。
    cylinder(pen, 21.0, 14.0, 20.0, 18.0, kWhite, tileColor);
    wrench(painter, 31.5, 31.5, kAmber, tileColor.darker(110));
}

void drawLauncher(QPainter *painter, Pen &pen)
{
    // 电源键：缺口朝上的圆弧和一竖。
    pen.stroke(kWhite, 1.15);
    pen.arc(24.0, 25.5, 11.0, 125.0, 290.0);
    pen.line(24.0, 11.0, 24.0, 24.0);
    Q_UNUSED(painter);
}

void drawDbConfig(QPainter *painter, Pen &pen, const QColor &tileColor)
{
    // 数据库配置：数据库（圆柱）和一个齿轮。
    cylinder(pen, 21.0, 14.0, 20.0, 18.0, kWhite, tileColor);
    gear(painter, 32.0, 32.0, 6.2, kAmber, tileColor);
}

void drawRealtimeDb(Pen &pen)
{
    // 实时库：三层叠放的内存，左端各一个亮点。
    for (int i = 0; i < 3; ++i) {
        const qreal y = 13.0 + i * 8.5;
        pen.stroke(kCyan, 0.8);
        pen.rect(12.0, y, 24.0, 5.6, 1.6);
        pen.fill(kCyan);
        pen.circle(16.0, y + 2.8, 1.4);
    }
}

void drawFront(Pen &pen)
{
    // 前置通讯：一来一往两支箭头。
    pen.stroke(kOrange);
    pen.line(12.0, 18.0, 31.0, 18.0);
    pen.line(36.0, 30.0, 17.0, 30.0);
    pen.head(37.5, 18.0, 1.0, 0.0, 6.0, kOrange);
    pen.head(10.5, 30.0, -1.0, 0.0, 6.0, kOrange);
}

void drawScada(Pen &pen)
{
    // 监控处理：一段脉冲波形。
    pen.stroke(kLime);
    pen.poly(pts({11.0, 26.0, 17.0, 26.0, 20.5, 15.0, 26.0, 34.0, 29.5, 22.0, 31.5, 26.0, 37.0, 26.0}));
}

void drawCalc(Pen &pen)
{
    // 实时计算：求和号。
    pen.stroke(kViolet);
    pen.poly(pts({34.0, 14.0, 14.0, 14.0, 25.0, 24.0, 14.0, 34.0, 34.0, 34.0}));
}

void drawHistory(Pen &pen)
{
    // 历史存储：表盘与指针，左下一段回转的箭头表示往回看。
    pen.stroke(kGold);
    pen.arc(24.0, 24.0, 11.5, 215.0, -290.0);
    pen.head(13.2, 31.6, -0.25, 0.97, 4.2, kGold);
    pen.stroke(kGold, 0.8);
    pen.line(24.0, 24.0, 24.0, 16.5);
    pen.line(24.0, 24.0, 29.5, 27.0);
}

void drawStandby(Pen &pen)
{
    // 主备：上下两台机器，中间两向同步。
    pen.stroke(kSky, 0.8);
    pen.rect(12.0, 9.5, 24.0, 8.0, 1.8);
    pen.rect(12.0, 30.5, 24.0, 8.0, 1.8);
    pen.fill(kSky);
    pen.circle(17.0, 13.5, 1.5);
    pen.circle(17.0, 34.5, 1.5);
    pen.stroke(kSky, 0.7);
    pen.line(24.0, 22.5, 24.0, 25.5);
    pen.head(24.0, 20.0, 0.0, -1.0, 3.6, kSky);
    pen.head(24.0, 28.0, 0.0, 1.0, 3.6, kSky);
}

void drawSound(Pen &pen)
{
    // 告警声音：喇叭和两道声波。
    pen.fill(kCoral);
    pen.poly(pts({12.0, 20.0, 18.0, 20.0, 25.0, 13.5, 25.0, 34.5, 18.0, 28.0, 12.0, 28.0}), true);
    pen.stroke(kCoral, 0.8);
    pen.arc(26.0, 24.0, 6.0, -48.0, 96.0);
    pen.arc(26.0, 24.0, 11.0, -48.0, 96.0);
}

void drawArchive(Pen &pen)
{
    // 备份恢复：箱盖、箱体，往箱里放的箭头。
    pen.stroke(kTeal, 0.8);
    pen.rect(11.0, 12.0, 26.0, 7.0, 1.6);
    pen.poly(pts({13.5, 19.0, 13.5, 36.0, 34.5, 36.0, 34.5, 19.0}));
    pen.stroke(kTeal, 0.75);
    pen.line(24.0, 22.0, 24.0, 29.0);
    pen.head(24.0, 33.0, 0.0, 1.0, 4.5, kTeal);
}

QColor tileOf(AppIcon kind)
{
    switch (kind) {
    case AppIcon::Client:
        return QColor(31, 58, 95);
    case AppIcon::Studio:
        return QColor(30, 91, 184);
    case AppIcon::Launcher:
        return QColor(21, 128, 61);
    case AppIcon::DbConfig:
        return QColor(71, 85, 105);
    case AppIcon::Maint:
        return QColor(107, 63, 160);
    default:
        return kServiceTile;
    }
}

}  // namespace

QImage paintAppIcon(AppIcon kind, int side)
{
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.scale(side / kGrid, side / kGrid);
    const QColor base = tileOf(kind);
    tile(&painter, base, side);
    Pen pen(&painter, side);
    switch (kind) {
    case AppIcon::Client:
        drawClient(&painter, pen);
        break;
    case AppIcon::Studio:
        drawStudio(&painter, pen);
        break;
    case AppIcon::Launcher:
        drawLauncher(&painter, pen);
        break;
    case AppIcon::DbConfig:
        drawDbConfig(&painter, pen, base);
        break;
    case AppIcon::Maint:
        drawMaint(&painter, pen, base);
        break;
    case AppIcon::RealtimeDb:
        drawRealtimeDb(pen);
        break;
    case AppIcon::Front:
        drawFront(pen);
        break;
    case AppIcon::Scada:
        drawScada(pen);
        break;
    case AppIcon::Calc:
        drawCalc(pen);
        break;
    case AppIcon::History:
        drawHistory(pen);
        break;
    case AppIcon::Standby:
        drawStandby(pen);
        break;
    case AppIcon::Sound:
        drawSound(pen);
        break;
    case AppIcon::Archive:
        drawArchive(pen);
        break;
    }
    painter.end();
    return image;
}

bool generateAppIcons(const QString &appsDir, QString *error)
{
    const QList<AppIcon> kinds = Icons::allApps();
    const QList<int> sides = Icons::appSides();
    for (int k = 0; k < sides.size(); ++k) {
        const QDir dir(QDir(appsDir).filePath(QString::number(sides.at(k))));
        if (!QDir().mkpath(dir.path())) {
            *error = QStringLiteral("建不了目录 ") + dir.path();
            return false;
        }
        for (int i = 0; i < kinds.size(); ++i) {
            const QString file = dir.filePath(Icons::fileName(kinds.at(i)) + QStringLiteral(".png"));
            if (!paintAppIcon(kinds.at(i), sides.at(k)).save(file, "PNG")) {
                *error = QStringLiteral("写不进 ") + file;
                return false;
            }
        }
    }
    return true;
}

}  // namespace ui
}  // namespace arp
