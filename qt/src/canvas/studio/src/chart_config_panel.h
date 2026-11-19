#ifndef ARP_CANVAS_CHART_CONFIG_PANEL_H
#define ARP_CANVAS_CHART_CONFIG_PANEL_H

#include "arp/canvas/chart_style.h"

#include <QColor>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;
class QToolButton;

namespace arp {
namespace studio {
class StudioStore;
}
}  // namespace arp

namespace arp {
namespace canvas {

class StorePointCatalog;

/*
 * 曲线、统计图元件属性窗的「曲线配置」页（用户 2026-11-17 给的 NS3000「历史曲线配置」截图，
 * 「曲线统计图要能配置曲线数量与 xy 轴分辨率与各线路颜色」）：
 *   - 图表：标题、曲线类型、图例位置；标题、背景、标尺、文字的颜色；
 *     显示标题、图例、标尺、背景、日期；
 *   - 坐标轴：横轴、纵轴的最小值、最大值、刻度；横轴的单位随曲线类型（分钟、小时、日、月）；
 *   - 曲线：曲线数量，每条一行：名称、颜色、样式、值类型、刷新周期、纵轴比例、关联的遥测。
 * 第一条曲线没选遥测时用基本属性里的「曲线关联」。改的是一份副本，chartStyle() 取回。
 */
class ChartConfigPanel : public QWidget {
    Q_OBJECT
public:
    ChartConfigPanel(const arp::studio::StudioStore *store, const StorePointCatalog *catalog,
                     QWidget *parent = nullptr);

    void setChartStyle(const ChartStyle &style);
    ChartStyle chartStyle() const;

    /* 自检用。 */
    QSpinBox *curveCountBox() const;
    QTableWidget *curveTable() const;
    void setCurveColor(int row, const QColor &color);
    void setCurveSignal(int row, qint64 signalId);

signals:
    void edited();

private:
    void buildChartGroup(QWidget *page);
    void buildAxisGroup(QWidget *page);
    void buildCurveGroup(QWidget *page);
    void fillCurves();
    void fitCurveTable();
    void collectCurves();
    void showColors();
    void showAxisUnits();
    void curveTypeChanged();
    void pickChartColor(int which);
    void pickCurveColor(int row);
    void pickCurveSignal(int row);
    QString signalText(qint64 signalId) const;

    const arp::studio::StudioStore *m_store;
    const StorePointCatalog *m_catalog;
    ChartStyle m_style;
    bool m_filling;
    QLineEdit *m_title;
    QComboBox *m_curveType;
    QComboBox *m_legend;
    QToolButton *m_colors[4];
    QCheckBox *m_showTitle;
    QCheckBox *m_showLegend;
    QCheckBox *m_showRuler;
    QCheckBox *m_showBackground;
    QCheckBox *m_showDate;
    QDoubleSpinBox *m_xMin;
    QDoubleSpinBox *m_xMax;
    QDoubleSpinBox *m_xTick;
    QDoubleSpinBox *m_yMin;
    QDoubleSpinBox *m_yMax;
    QDoubleSpinBox *m_yTick;
    QLabel *m_xUnit;
    QSpinBox *m_count;
    QTableWidget *m_curves;
};

}  // namespace canvas
}  // namespace arp

#endif
