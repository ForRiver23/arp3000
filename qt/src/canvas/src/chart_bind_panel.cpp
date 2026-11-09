#include "arp_canvas/chart_bind_panel.h"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

ChartBindPanel::ChartBindPanel(QWidget *parent)
    : QWidget(parent),
      document_(0),
      scene_(0),
      dataService_(0),
      catalog_(0),
      kindLabel_(new QLabel(this)),
      analogLabel_(new QLabel(this)),
      storeLabel_(new QLabel(this)),
      previewLabel_(new QLabel(this)),
      dayStoreCombo_(new QComboBox(this)),
      bindAnalogButton_(new QPushButton(tr("绑定遥测"), this)),
      applyDayStoreButton_(new QPushButton(tr("应用日统计行"), this))
{
    previewLabel_->setWordWrap(true);
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(4);
    layout->addWidget(new QLabel(tr("曲线绑点"), this));
    layout->addWidget(kindLabel_);
    layout->addWidget(analogLabel_);
    layout->addWidget(storeLabel_);
    layout->addWidget(bindAnalogButton_);
    layout->addWidget(dayStoreCombo_);
    layout->addWidget(applyDayStoreButton_);
    layout->addWidget(previewLabel_);
    setLayout(layout);

    connect(bindAnalogButton_, SIGNAL(clicked()), this, SLOT(onBindAnalog()));
    connect(applyDayStoreButton_, SIGNAL(clicked()), this, SLOT(onPickDayStore()));
}

void ChartBindPanel::setContext(CanvasDocument *document, WiringScene *scene, const IEquipPointCatalog *catalog)
{
    document_ = document;
    scene_ = scene;
    catalog_ = catalog;
    dataService_ = ChartDataService(catalog);
    refreshUi();
}

void ChartBindPanel::refillDayStoreCombo(qint64 linkId)
{
    dayStoreCombo_->clear();
    if (catalog_ == 0 || linkId <= 0) {
        return;
    }
    const QList<HtDayStoreDataRow> rows = catalog_->dayStoreForLink(linkId);
    for (int i = 0; i < rows.size(); ++i) {
        const QString label = tr("日统计 %1（%2）")
                                  .arg(rows.at(i).ID)
                                  .arg(rows.at(i).YMD.toString(Qt::ISODate));
        dayStoreCombo_->addItem(label, QVariant::fromValue(rows.at(i).ID));
    }
}

void ChartBindPanel::setSelectedElementId(const QString &elementId)
{
    selectedId_ = elementId;
    refreshUi();
}

bool ChartBindPanel::selectedChart(CanvasElement *out) const
{
    if (document_ == 0 || selectedId_.isEmpty() || out == 0) {
        return false;
    }
    const QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == selectedId_ && elements.at(i).chart.kind != ChartElementKind::None) {
            *out = elements.at(i);
            return true;
        }
    }
    return false;
}

void ChartBindPanel::refreshUi()
{
    CanvasElement element;
    if (!selectedChart(&element)) {
        kindLabel_->setText(tr("请选择曲线图元"));
        analogLabel_->clear();
        storeLabel_->clear();
        previewLabel_->clear();
        dayStoreCombo_->clear();
        return;
    }
    if (element.chart.kind == ChartElementKind::RealtimeCurve) {
        kindLabel_->setText(tr("类型：实时曲线"));
    } else if (element.chart.kind == ChartElementKind::HistoryCurve) {
        kindLabel_->setText(tr("类型：历史曲线"));
    } else {
        kindLabel_->setText(tr("类型：统计图"));
    }
    analogLabel_->setText(tr("遥测号：%1").arg(element.chart.analogSignalId));
    storeLabel_->setText(tr("存储模式 %1，存储周期 %2")
                            .arg(element.chart.storeMode)
                            .arg(element.chart.storePeriod));

    previewLabel_->clear();
    qint64 linkId = element.chart.linkId;
    if (linkId <= 0 && element.chart.analogSignalId > 0) {
        linkId = element.chart.analogSignalId;
    }
    refillDayStoreCombo(linkId);

    ChartPreviewSeries series;
    QString error;
    if (element.chart.kind == ChartElementKind::HistoryCurve) {
        dataService_.loadHistoryPreview(element.chart, &series, &error);
    } else if (element.chart.kind == ChartElementKind::StatisticChart) {
        dataService_.loadStatisticPreview(element.chart, &series, &error);
    }
    if (!series.values.isEmpty()) {
        previewLabel_->setText(
            tr("预览：%1 个点%2")
                .arg(series.values.size())
                .arg(series.placeholder ? tr("（占位）") : QString()));
    }
}

void ChartBindPanel::onBindAnalog()
{
    CanvasElement scratch;
    if (!selectedChart(&scratch) || document_ == 0) {
        return;
    }
    const PointBinding *binding = document_->sceneData().bindingForElement(selectedId_);
    if (binding == 0 || binding->tableKind != PointTableKind::RtAnalog) {
        previewLabel_->setText(tr("请先在点表面板绑定遥测"));
        return;
    }
    QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements[i].id != selectedId_) {
            continue;
        }
        dataService_.bindRealtimeFromAnalog(&elements[i], *binding);
        if (elements[i].chart.kind == ChartElementKind::HistoryCurve
            || elements[i].chart.kind == ChartElementKind::StatisticChart) {
            const QList<HtDayStoreDataRow> days = catalog_ != 0 ? catalog_->dayStoreForLink(elements[i].chart.linkId)
                                                                : QList<HtDayStoreDataRow>();
            if (!days.isEmpty()) {
                elements[i].chart.dayStoreId = days.first().ID;
            }
        }
        if (scene_ != 0) {
            scene_->rebuildFromDocument();
        }
        refreshUi();
        break;
    }
}

void ChartBindPanel::onPickDayStore()
{
    CanvasElement scratch;
    if (!selectedChart(&scratch) || document_ == 0) {
        return;
    }
    const int row = dayStoreCombo_->currentIndex();
    if (row < 0) {
        return;
    }
    const qint64 storeId = dayStoreCombo_->currentData().toLongLong();
    QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements[i].id != selectedId_) {
            continue;
        }
        elements[i].chart.dayStoreId = storeId;
        refreshUi();
        if (scene_ != 0) {
            scene_->rebuildFromDocument();
        }
        break;
    }
}

} // namespace canvas
} // namespace arp
