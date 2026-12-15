#include "arp/canvas/chart_style.h"

#include "arp/canvas/scene_data.h"
#include "arp/canvas/chart_schema_records.h"
#include "arp/ui/curve_colors.h"

#include <QCoreApplication>
#include <QDataStream>

namespace arp {
namespace canvas {

namespace {

// 曲线统计目录的 GRAID（symbol_kind.h 的 SymbolKindRealtimeCurve 等，与它同值）。
const qint64 kRealtimeCurveGraId = 3001;
const qint64 kHistoryCurveGraId = 3002;
const qint64 kStatisticChartGraId = 3003;
// 画面内容里一张图表最多读这么多条曲线：损坏的个数不按它循环（界面上限是 16 条）。
const qint32 kMaxStoredCurves = 256;

QString trChart(const char *text) {
    return QCoreApplication::translate("arp::canvas::ChartStyle", text);
}

}  // namespace

QColor defaultCurveColor(int index) { return ui::CurveColors::color(index); }

ChartStyle defaultChartStyle(qint64 graId) {
    ChartStyle style;
    style.titleColor = QColor(64, 64, 64);
    style.backgroundColor = QColor(255, 255, 255);
    style.rulerColor = QColor(214, 219, 226);
    style.textColor = QColor(64, 64, 64);
    if (graId == kRealtimeCurveGraId) {
        style.title = trChart("实时曲线");
        style.curveType = 0;
        style.xMin = 0.0;
        style.xMax = 60.0;
        style.xTick = 10.0;
    } else if (graId == kStatisticChartGraId) {
        style.title = trChart("统计图");
        style.curveType = 1;
        style.xMin = 0.0;
        style.xMax = 24.0;
        style.xTick = 1.0;
    } else {
        style.title = trChart("历史曲线");
        style.curveType = 1;
    }
    resizeCurves(&style, 1);
    if (graId == kStatisticChartGraId) {
        style.curves[0].style = 2;
    }
    return style;
}

void resizeCurves(ChartStyle *style, int count) {
    if (style == nullptr) {
        return;
    }
    count = qBound(1, count, 16);
    while (style->curves.size() > count) {
        style->curves.removeLast();
    }
    while (style->curves.size() < count) {
        ChartCurve curve;
        const int index = style->curves.size();
        curve.name = trChart("曲线%1").arg(index + 1);
        curve.color = defaultCurveColor(index);
        curve.style = style->curves.isEmpty() ? 0 : style->curves.first().style;
        style->curves.append(curve);
    }
}

ChartElementKind chartKindOf(const Element &element) {
    if (element.chart.kind != ChartElementKind::None) {
        return element.chart.kind;
    }
    switch (element.graId) {
        case kRealtimeCurveGraId:
            return ChartElementKind::RealtimeCurve;
        case kHistoryCurveGraId:
            return ChartElementKind::HistoryCurve;
        case kStatisticChartGraId:
            return ChartElementKind::StatisticChart;
        default:
            break;
    }
    return ChartElementKind::None;
}

ChartStyle chartStyleOf(const Element &element) {
    if (!element.chart.style.curves.isEmpty()) {
        return element.chart.style;
    }
    // 曲线都删了、但标题、颜色、坐标轴配过的空图表：照配的画，补一条缺省曲线，不退回缺省配置。
    if (element.chart.style != ChartStyle()) {
        ChartStyle style = element.chart.style;
        resizeCurves(&style, 1);
        return style;
    }
    qint64 graId = kHistoryCurveGraId;
    switch (chartKindOf(element)) {
        case ChartElementKind::RealtimeCurve:
            graId = kRealtimeCurveGraId;
            break;
        case ChartElementKind::StatisticChart:
            graId = kStatisticChartGraId;
            break;
        case ChartElementKind::HistoryCurve:
        case ChartElementKind::None:
            break;
    }
    return defaultChartStyle(graId);
}

void writeChartStyle(QDataStream &stream, const ChartStyle &style) {
    stream << style.title << static_cast<qint32>(style.curveType)
           << static_cast<qint32>(style.legendPosition) << style.titleColor << style.backgroundColor
           << style.rulerColor << style.textColor << style.showTitle << style.showLegend
           << style.showRuler << style.showBackground << style.showDate << style.xMin << style.xMax
           << style.xTick << style.yMin << style.yMax << style.yTick;
    stream << static_cast<qint32>(style.curves.size());
    for (int i = 0; i < style.curves.size(); ++i) {
        const ChartCurve &c = style.curves.at(i);
        stream << c.name << c.color << static_cast<qint32>(c.refreshMinutes)
               << static_cast<qint32>(c.style) << static_cast<qint32>(c.valueType) << c.yScale
               << c.signalId << c.signalName;
    }
}

void readChartStyle(QDataStream &stream, ChartStyle *style) {
    qint32 curveType = 0;
    qint32 legend = 0;
    stream >> style->title >> curveType >> legend >> style->titleColor >> style->backgroundColor >>
        style->rulerColor >> style->textColor >> style->showTitle >> style->showLegend >>
        style->showRuler >> style->showBackground >> style->showDate >> style->xMin >>
        style->xMax >> style->xTick >> style->yMin >> style->yMax >> style->yTick;
    style->curveType = curveType;
    style->legendPosition = legend;
    qint32 count = 0;
    stream >> count;
    style->curves.clear();
    if (count < 0 || count > kMaxStoredCurves) {
        stream.setStatus(QDataStream::ReadCorruptData);
        return;
    }
    for (qint32 i = 0; i < count && stream.status() == QDataStream::Ok; ++i) {
        ChartCurve c;
        qint32 refresh = 1;
        qint32 curveStyle = 0;
        qint32 valueType = 0;
        stream >> c.name >> c.color >> refresh >> curveStyle >> valueType >> c.yScale >>
            c.signalId >> c.signalName;
        c.refreshMinutes = refresh;
        c.style = curveStyle;
        c.valueType = valueType;
        style->curves.append(c);
    }
}

bool operator==(const ChartCurve &a, const ChartCurve &b) {
    return a.name == b.name && a.color == b.color && a.refreshMinutes == b.refreshMinutes &&
           a.style == b.style && a.valueType == b.valueType && a.yScale == b.yScale &&
           a.signalId == b.signalId && a.signalName == b.signalName;
}

bool operator==(const ChartStyle &a, const ChartStyle &b) {
    return a.title == b.title && a.curveType == b.curveType &&
           a.legendPosition == b.legendPosition && a.titleColor == b.titleColor &&
           a.backgroundColor == b.backgroundColor && a.rulerColor == b.rulerColor &&
           a.textColor == b.textColor && a.showTitle == b.showTitle &&
           a.showLegend == b.showLegend && a.showRuler == b.showRuler &&
           a.showBackground == b.showBackground && a.showDate == b.showDate && a.xMin == b.xMin &&
           a.xMax == b.xMax && a.xTick == b.xTick && a.yMin == b.yMin && a.yMax == b.yMax &&
           a.yTick == b.yTick && a.curves == b.curves;
}

}  // namespace canvas
}  // namespace arp
