#include "chart_config_panel.h"

#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"
#include "color_swatch.h"
#include "signal_picker.h"
#include "store_point_catalog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

namespace {

QString trChart(const char *text) {
    return QCoreApplication::translate("arp::canvas::ChartConfigPanel", text);
}

// 曲线表的列。
enum CurveColumn {
    ColName = 0,
    ColColor,
    ColStyle,
    ColValueType,
    ColRefresh,
    ColScale,
    ColSignal,
    ColCount
};

// 图表四种颜色在 m_colors 里的次序。
enum ChartColor { TitleColor = 0, BackgroundColor, RulerColor, TextColor };

const int kMaxCurves = 16;
// 曲线表不滚动就能看全的行数；再多的在表里滚动。
const int kShownCurves = 8;

QDoubleSpinBox *axisBox(QWidget *parent, double low, double high) {
    QDoubleSpinBox *box = new QDoubleSpinBox(parent);
    box->setRange(low, high);
    box->setDecimals(2);
    box->setKeyboardTracking(false);
    return box;
}

QColor *chartColor(ChartStyle *style, int which) {
    switch (which) {
        case TitleColor:
            return &style->titleColor;
        case BackgroundColor:
            return &style->backgroundColor;
        case RulerColor:
            return &style->rulerColor;
        default:
            break;
    }
    return &style->textColor;
}

QString chartColorTitle(int which) {
    switch (which) {
        case TitleColor:
            return trChart("标题颜色");
        case BackgroundColor:
            return trChart("背景颜色");
        case RulerColor:
            return trChart("标尺颜色");
        default:
            break;
    }
    return trChart("文字颜色");
}

/* 曲线类型对应的横轴：单位和缺省的最小值、最大值、刻度。 */
struct AxisDefault {
    const char *unit;
    double min;
    double max;
    double tick;
};

AxisDefault axisDefault(int curveType) {
    switch (curveType) {
        case 1: {
            const AxisDefault day = {QT_TRANSLATE_NOOP("arp::canvas::ChartConfigPanel", "小时"),
                                     0.0, 24.0, 1.0};
            return day;
        }
        case 2: {
            const AxisDefault month = {QT_TRANSLATE_NOOP("arp::canvas::ChartConfigPanel", "日"),
                                       1.0, 31.0, 1.0};
            return month;
        }
        case 3: {
            const AxisDefault year = {QT_TRANSLATE_NOOP("arp::canvas::ChartConfigPanel", "月"), 1.0,
                                      12.0, 1.0};
            return year;
        }
        default:
            break;
    }
    const AxisDefault realtime = {QT_TRANSLATE_NOOP("arp::canvas::ChartConfigPanel", "分钟"), 0.0,
                                  60.0, 10.0};
    return realtime;
}

}  // namespace

ChartConfigPanel::ChartConfigPanel(const arp::studio::StudioStore *store,
                                   const StorePointCatalog *catalog, QWidget *parent)
    : QWidget(parent), m_store(store), m_catalog(catalog), m_filling(false) {
    setObjectName(QStringLiteral("chart.config"));
    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap * 2);
    buildChartGroup(this);
    buildAxisGroup(this);
    buildCurveGroup(this);
}

void ChartConfigPanel::buildChartGroup(QWidget *page) {
    QGroupBox *group = new QGroupBox(trChart("图表"), page);
    QGridLayout *grid = new QGridLayout(group);
    m_title = new QLineEdit(group);
    m_title->setObjectName(QStringLiteral("chart.title"));
    m_curveType = new QComboBox(group);
    m_curveType->setObjectName(QStringLiteral("chart.curveType"));
    m_curveType->addItems(QStringList() << trChart("实时曲线") << trChart("日曲线")
                                        << trChart("月曲线") << trChart("年曲线"));
    m_legend = new QComboBox(group);
    m_legend->setObjectName(QStringLiteral("chart.legend"));
    m_legend->addItems(QStringList()
                       << trChart("顶部") << trChart("底部") << trChart("左侧") << trChart("右侧"));
    grid->addWidget(new QLabel(trChart("标题"), group), 0, 0);
    grid->addWidget(m_title, 0, 1, 1, 3);
    grid->addWidget(new QLabel(trChart("曲线类型"), group), 1, 0);
    grid->addWidget(m_curveType, 1, 1);
    grid->addWidget(new QLabel(trChart("图例位置"), group), 1, 2);
    grid->addWidget(m_legend, 1, 3);
    for (int i = 0; i < 4; ++i) {
        m_colors[i] = new QToolButton(group);
        m_colors[i]->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_colors[i]->setObjectName(QStringLiteral("chart.color%1").arg(i));
        grid->addWidget(new QLabel(chartColorTitle(i), group), 2 + i / 2, (i % 2) * 2);
        grid->addWidget(m_colors[i], 2 + i / 2, (i % 2) * 2 + 1);
        connect(m_colors[i], &QToolButton::clicked, this, [this, i]() { pickChartColor(i); });
    }
    QHBoxLayout *shows = new QHBoxLayout;
    m_showTitle = new QCheckBox(trChart("显示标题"), group);
    m_showLegend = new QCheckBox(trChart("显示图例"), group);
    m_showRuler = new QCheckBox(trChart("显示标尺"), group);
    m_showBackground = new QCheckBox(trChart("显示背景"), group);
    m_showDate = new QCheckBox(trChart("显示日期"), group);
    QCheckBox *boxes[] = {m_showTitle, m_showLegend, m_showRuler, m_showBackground, m_showDate};
    for (int i = 0; i < 5; ++i) {
        shows->addWidget(boxes[i]);
        connect(boxes[i], &QCheckBox::toggled, this, &ChartConfigPanel::edited);
    }
    shows->addStretch(1);
    grid->addLayout(shows, 4, 0, 1, 4);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    connect(m_title, &QLineEdit::textEdited, this, &ChartConfigPanel::edited);
    connect(m_legend, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this](int) { emit edited(); });
    connect(m_curveType, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this](int) { curveTypeChanged(); });
    page->layout()->addWidget(group);
}

void ChartConfigPanel::buildAxisGroup(QWidget *page) {
    QGroupBox *group = new QGroupBox(trChart("坐标轴"), page);
    QGridLayout *grid = new QGridLayout(group);
    grid->addWidget(new QLabel(trChart("最小值"), group), 0, 1);
    grid->addWidget(new QLabel(trChart("最大值"), group), 0, 2);
    grid->addWidget(new QLabel(trChart("刻度"), group), 0, 3);
    m_xMin = axisBox(group, -1e6, 1e6);
    m_xMax = axisBox(group, -1e6, 1e6);
    m_xTick = axisBox(group, 0.0, 1e6);
    m_yMin = axisBox(group, -1e9, 1e9);
    m_yMax = axisBox(group, -1e9, 1e9);
    m_yTick = axisBox(group, 0.0, 1e9);
    QDoubleSpinBox *boxes[] = {m_xMin, m_xMax, m_xTick, m_yMin, m_yMax, m_yTick};
    const char *names[] = {"xMin", "xMax", "xTick", "yMin", "yMax", "yTick"};
    for (int i = 0; i < 6; ++i) {
        boxes[i]->setObjectName(QStringLiteral("chart.") + QLatin1String(names[i]));
        grid->addWidget(boxes[i], 1 + i / 3, 1 + i % 3);
        connect(boxes[i],
                static_cast<void (QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged), this,
                [this](double) {
                    if (!m_filling) {
                        emit edited();
                    }
                });
    }
    grid->addWidget(new QLabel(trChart("横轴"), group), 1, 0);
    grid->addWidget(new QLabel(trChart("纵轴"), group), 2, 0);
    m_xUnit = new QLabel(group);
    grid->addWidget(m_xUnit, 1, 4);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    grid->setColumnStretch(3, 1);
    page->layout()->addWidget(group);
}

void ChartConfigPanel::buildCurveGroup(QWidget *page) {
    QGroupBox *group = new QGroupBox(trChart("曲线"), page);
    QVBoxLayout *box = new QVBoxLayout(group);
    QHBoxLayout *countRow = new QHBoxLayout;
    countRow->addWidget(new QLabel(trChart("曲线数量"), group));
    m_count = new QSpinBox(group);
    m_count->setObjectName(QStringLiteral("chart.count"));
    m_count->setRange(1, kMaxCurves);
    m_count->setKeyboardTracking(false);
    countRow->addWidget(m_count);
    countRow->addStretch(1);
    box->addLayout(countRow);
    m_curves = new QTableWidget(0, ColCount, group);
    m_curves->setObjectName(QStringLiteral("chart.curves"));
    m_curves->setHorizontalHeaderLabels(
        QStringList() << trChart("名称") << trChart("颜色") << trChart("样式") << trChart("值类型")
                      << trChart("刷新（分）") << trChart("纵轴比例") << trChart("关联遥测"));
    m_curves->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_curves->horizontalHeader()->setStretchLastSection(true);
    m_curves->verticalHeader()->setVisible(true);
    box->addWidget(m_curves, 1);
    arp::ui::WrapLabel *note =
        new arp::ui::WrapLabel(trChart("第一条曲线不选遥测时，用基本属性里的曲线关联。"), group);
    arp::ui::TextRoles::apply(note, arp::ui::TextRole::Hint);
    box->addWidget(note);
    connect(m_count, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this,
            [this](int count) {
                if (m_filling) {
                    return;
                }
                m_style = chartStyle();
                resizeCurves(&m_style, count);
                fillCurves();
                emit edited();
            });
    static_cast<QVBoxLayout *>(page->layout())->addWidget(group, 1);
}

void ChartConfigPanel::setChartStyle(const ChartStyle &style) {
    m_filling = true;
    m_style = style;
    if (m_style.curves.isEmpty()) {
        resizeCurves(&m_style, 1);
    }
    m_title->setText(m_style.title);
    m_curveType->setCurrentIndex(qBound(0, m_style.curveType, 3));
    m_legend->setCurrentIndex(qBound(0, m_style.legendPosition, 3));
    m_showTitle->setChecked(m_style.showTitle);
    m_showLegend->setChecked(m_style.showLegend);
    m_showRuler->setChecked(m_style.showRuler);
    m_showBackground->setChecked(m_style.showBackground);
    m_showDate->setChecked(m_style.showDate);
    m_xMin->setValue(m_style.xMin);
    m_xMax->setValue(m_style.xMax);
    m_xTick->setValue(m_style.xTick);
    m_yMin->setValue(m_style.yMin);
    m_yMax->setValue(m_style.yMax);
    m_yTick->setValue(m_style.yTick);
    m_count->setValue(m_style.curves.size());
    showColors();
    showAxisUnits();
    fillCurves();
    m_filling = false;
}

ChartStyle ChartConfigPanel::chartStyle() const {
    ChartStyle style = m_style;
    style.title = m_title->text().trimmed();
    style.curveType = m_curveType->currentIndex();
    style.legendPosition = m_legend->currentIndex();
    style.showTitle = m_showTitle->isChecked();
    style.showLegend = m_showLegend->isChecked();
    style.showRuler = m_showRuler->isChecked();
    style.showBackground = m_showBackground->isChecked();
    style.showDate = m_showDate->isChecked();
    style.xMin = m_xMin->value();
    style.xMax = m_xMax->value();
    style.xTick = m_xTick->value();
    style.yMin = m_yMin->value();
    style.yMax = m_yMax->value();
    style.yTick = m_yTick->value();
    for (int row = 0; row < m_curves->rowCount() && row < style.curves.size(); ++row) {
        ChartCurve &curve = style.curves[row];
        const QTableWidgetItem *name = m_curves->item(row, ColName);
        curve.name = name != nullptr ? name->text().trimmed() : curve.name;
        const QComboBox *shape = qobject_cast<QComboBox *>(m_curves->cellWidget(row, ColStyle));
        const QComboBox *value = qobject_cast<QComboBox *>(m_curves->cellWidget(row, ColValueType));
        const QSpinBox *refresh = qobject_cast<QSpinBox *>(m_curves->cellWidget(row, ColRefresh));
        const QDoubleSpinBox *scale =
            qobject_cast<QDoubleSpinBox *>(m_curves->cellWidget(row, ColScale));
        curve.style = shape != nullptr ? shape->currentIndex() : curve.style;
        curve.valueType = value != nullptr ? value->currentIndex() : curve.valueType;
        curve.refreshMinutes = refresh != nullptr ? refresh->value() : curve.refreshMinutes;
        curve.yScale = scale != nullptr ? scale->value() : curve.yScale;
    }
    return style;
}

QSpinBox *ChartConfigPanel::curveCountBox() const { return m_count; }

QTableWidget *ChartConfigPanel::curveTable() const { return m_curves; }

void ChartConfigPanel::setCurveColor(int row, const QColor &color) {
    if (row < 0 || row >= m_style.curves.size()) {
        return;
    }
    m_style.curves[row].color = color;
    QToolButton *button = qobject_cast<QToolButton *>(m_curves->cellWidget(row, ColColor));
    if (button != nullptr) {
        paintSwatch(button, color, trChart("无"));
    }
    emit edited();
}

void ChartConfigPanel::setCurveSignal(int row, qint64 signalId) {
    if (row < 0 || row >= m_style.curves.size()) {
        return;
    }
    m_style.curves[row].signalId = signalId;
    m_style.curves[row].signalName = signalId > 0 && m_catalog != nullptr
                                         ? m_catalog->signalName(PointTableKind::RtAnalog, signalId)
                                         : QString();
    QWidget *cell = m_curves->cellWidget(row, ColSignal);
    QLineEdit *text = cell != nullptr ? cell->findChild<QLineEdit *>() : nullptr;
    if (text != nullptr) {
        text->setText(signalText(signalId));
    }
    emit edited();
}

QString ChartConfigPanel::signalText(qint64 signalId) const {
    if (signalId <= 0) {
        return QString();
    }
    const QString name = m_catalog != nullptr
                             ? m_catalog->signalName(PointTableKind::RtAnalog, signalId)
                             : QString();
    return name.isEmpty() ? trChart("遥测 %1").arg(signalId) : name;
}

void ChartConfigPanel::fillCurves() {
    const bool wasFilling = m_filling;
    m_filling = true;
    m_curves->setRowCount(0);
    m_curves->setRowCount(m_style.curves.size());
    for (int row = 0; row < m_style.curves.size(); ++row) {
        const ChartCurve &curve = m_style.curves.at(row);
        m_curves->setItem(row, ColName, new QTableWidgetItem(curve.name));

        QToolButton *color = new QToolButton(m_curves);
        color->setObjectName(QStringLiteral("chart.curveColor%1").arg(row));
        color->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        paintSwatch(color, curve.color.isValid() ? curve.color : defaultCurveColor(row),
                    trChart("无"));
        connect(color, &QToolButton::clicked, this, [this, row]() { pickCurveColor(row); });
        m_curves->setCellWidget(row, ColColor, color);

        QComboBox *shape = new QComboBox(m_curves);
        shape->addItems(QStringList() << trChart("折线") << trChart("阶梯") << trChart("柱形"));
        shape->setCurrentIndex(qBound(0, curve.style, 2));
        m_curves->setCellWidget(row, ColStyle, shape);

        QComboBox *value = new QComboBox(m_curves);
        value->addItems(QStringList() << trChart("时刻值") << trChart("平均值") << trChart("最大值")
                                      << trChart("最小值"));
        value->setCurrentIndex(qBound(0, curve.valueType, 3));
        m_curves->setCellWidget(row, ColValueType, value);

        QSpinBox *refresh = new QSpinBox(m_curves);
        refresh->setRange(1, 1440);
        refresh->setValue(qMax(1, curve.refreshMinutes));
        m_curves->setCellWidget(row, ColRefresh, refresh);

        QDoubleSpinBox *scale = new QDoubleSpinBox(m_curves);
        scale->setRange(-1e6, 1e6);
        scale->setDecimals(3);
        scale->setValue(curve.yScale);
        m_curves->setCellWidget(row, ColScale, scale);

        QWidget *signal = new QWidget(m_curves);
        QHBoxLayout *line = new QHBoxLayout(signal);
        line->setContentsMargins(0, 0, 0, 0);
        QLineEdit *text = new QLineEdit(signalText(curve.signalId), signal);
        text->setReadOnly(true);
        if (row == 0) {
            text->setPlaceholderText(trChart("同曲线关联"));
        }
        QPushButton *pick = new QPushButton(trChart("选择…"), signal);
        pick->setObjectName(QStringLiteral("chart.pick%1").arg(row));
        QPushButton *clear = new QPushButton(trChart("清除"), signal);
        line->addWidget(text, 1);
        line->addWidget(pick);
        line->addWidget(clear);
        connect(pick, &QPushButton::clicked, this, [this, row]() { pickCurveSignal(row); });
        connect(clear, &QPushButton::clicked, this, [this, row]() { setCurveSignal(row, 0); });
        m_curves->setCellWidget(row, ColSignal, signal);

        connect(shape, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
                [this](int) { emit edited(); });
        connect(value, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
                [this](int) { emit edited(); });
    }
    connect(m_curves, &QTableWidget::itemChanged, this, &ChartConfigPanel::edited,
            Qt::UniqueConnection);
    fitCurveTable();
    m_filling = wasFilling;
}

/* 曲线表按内容定最小尺寸（用户 2026-11-19「显示不完整」）：属性窗按页的尺寸定大小，页在滚动区里，
 * 表不定最小尺寸时会被压成一两行、列也挤出横向滚动条。这里列宽取表头、文字和格子里控件的最大者，
 * 行高取格子里控件的高度，最小尺寸放得下所有列和前 kShownCurves 行；没显示前表的视口很小，Qt 的
 * sizeHintForRow/Column 只量视口里的格子，所以格子里的控件逐个量。 */
void ChartConfigPanel::fitCurveTable() {
    const int grid = m_curves->showGrid() ? 1 : 0;
    // QTableView 把这两个量的函数改成了 protected，经基类的公开接口调。
    const QAbstractItemView *view = m_curves;
    QHeaderView *header = m_curves->horizontalHeader();
    int width = m_curves->frameWidth() * 2 + m_curves->verticalHeader()->sizeHint().width();
    for (int column = 0; column < ColCount; ++column) {
        int columnWidth = qMax(header->sectionSizeHint(column), view->sizeHintForColumn(column));
        for (int row = 0; row < m_curves->rowCount(); ++row) {
            const QWidget *cell = m_curves->cellWidget(row, column);
            if (cell != nullptr) {
                columnWidth = qMax(columnWidth, cell->sizeHint().width() + grid);
            }
        }
        m_curves->setColumnWidth(column, columnWidth);
        width += columnWidth;
    }
    const int shown = qMin(m_curves->rowCount(), kShownCurves);
    int height = m_curves->frameWidth() * 2 + header->sizeHint().height();
    for (int row = 0; row < m_curves->rowCount(); ++row) {
        int rowHeight = view->sizeHintForRow(row);
        for (int column = 0; column < ColCount; ++column) {
            const QWidget *cell = m_curves->cellWidget(row, column);
            if (cell != nullptr) {
                rowHeight = qMax(rowHeight, cell->sizeHint().height() + grid);
            }
        }
        m_curves->setRowHeight(row, rowHeight);
        if (row < shown) {
            height += rowHeight;
        }
    }
    if (m_curves->rowCount() > shown) {
        width += m_curves->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    }
    m_curves->setMinimumSize(width, height);
}

void ChartConfigPanel::showColors() {
    for (int i = 0; i < 4; ++i) {
        paintSwatch(m_colors[i], *chartColor(&m_style, i), trChart("无"));
    }
}

void ChartConfigPanel::showAxisUnits() {
    m_xUnit->setText(QCoreApplication::translate("arp::canvas::ChartConfigPanel",
                                                 axisDefault(m_curveType->currentIndex()).unit));
}

/* 换曲线类型：横轴换成这种曲线的缺省范围和刻度（实时 0～60 分钟、日 0～24 小时、月 1～31 日、
 * 年 1～12 月），单位跟着变。 */
void ChartConfigPanel::curveTypeChanged() {
    const AxisDefault axis = axisDefault(m_curveType->currentIndex());
    m_filling = true;
    m_xMin->setValue(axis.min);
    m_xMax->setValue(axis.max);
    m_xTick->setValue(axis.tick);
    m_filling = false;
    showAxisUnits();
    emit edited();
}

void ChartConfigPanel::pickChartColor(int which) {
    m_style = chartStyle();
    QColor *target = chartColor(&m_style, which);
    const QColor color = QColorDialog::getColor(target->isValid() ? *target : QColor(Qt::white),
                                                this, chartColorTitle(which));
    if (!color.isValid()) {
        return;
    }
    *target = color;
    showColors();
    emit edited();
}

void ChartConfigPanel::pickCurveColor(int row) {
    if (row < 0 || row >= m_style.curves.size()) {
        return;
    }
    const QColor current = m_style.curves.at(row).color;
    const QColor color = QColorDialog::getColor(
        current.isValid() ? current : defaultCurveColor(row), this, trChart("曲线颜色"));
    if (color.isValid()) {
        setCurveColor(row, color);
    }
}

void ChartConfigPanel::pickCurveSignal(int row) {
    SignalPickerDialog *picker =
        new SignalPickerDialog(m_store, QList<PointTableKind>() << PointTableKind::RtAnalog, this);
    picker->setAttribute(Qt::WA_DeleteOnClose, true);
    picker->setWindowModality(Qt::WindowModal);
    connect(picker, &QDialog::accepted, this, [this, picker, row]() {
        PointTableKind kind = PointTableKind::RtAnalog;
        qint64 signalId = 0;
        if (picker->selected(&kind, &signalId) && kind == PointTableKind::RtAnalog) {
            setCurveSignal(row, signalId);
        }
    });
    picker->open();
}

}  // namespace canvas
}  // namespace arp
