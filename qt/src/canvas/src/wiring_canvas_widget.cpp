#include "arp_canvas/wiring_canvas_widget.h"

#include "arp_canvas/chart_bind_panel.h"
#include "arp_canvas/mock_canvas_data.h"
#include "arp_canvas/same_model_copy_panel.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSizePolicy>
#include <QSplitter>
#include <QVBoxLayout>
#include <QMimeData>
#include <QDrag>

namespace arp {
namespace canvas {

namespace {

class PaletteListWidget : public QListWidget {
public:
    explicit PaletteListWidget(QWidget *parent = 0) : QListWidget(parent)
    {
        setDragEnabled(true);
    }

protected:
    void startDrag(Qt::DropActions supportedActions) override
    {
        QListWidgetItem *item = currentItem();
        if (item == 0) {
            return;
        }
        QMimeData *mime = new QMimeData();
        const QString kind = item->data(Qt::UserRole).toString();
        const QByteArray payload = kind.isEmpty() ? item->text().toUtf8() : kind.toUtf8();
        mime->setData("application/x-arp-canvas-kind", payload);
        QDrag *drag = new QDrag(this);
        drag->setMimeData(mime);
        drag->exec(supportedActions);
    }
};

} // namespace

WiringCanvasWidget::WiringCanvasWidget(QWidget *parent)
    : QWidget(parent),
      document_(0),
      scene_(new WiringScene(this)),
      view_(new WiringCanvasView(this)),
      layerModel_(new LayerListModel(this)),
      layerView_(new QListView(this)),
      bindPanel_(new PointBindPanel(this)),
      chartBindPanel_(new ChartBindPanel(this)),
      copyPanel_(new SameModelCopyPanel(this)),
      decisionPanel_(new DecisionSignalPanel(this)),
      palette_(new PaletteListWidget(this)),
      caption_(new QLabel(this)),
      saveButton_(new QPushButton(tr("Save to Database (Version Channel)"), this)),
      splitter_(new QSplitter(Qt::Horizontal, this)),
      dbSession_(0),
      versionChannel_(0),
      saveService_(0),
      useOwnedMockDb_(false)
{
    buildUi();
    view_->setWiringScene(scene_);
    bindPanel_->setScene(scene_);

    struct PaletteEntry {
        const char *trKey;
        const char *mime;
    };
    const PaletteEntry entries[] = {
        {"Circuit Breaker", "@sym:1"},
        {"Disconnector", "@sym:1"},
        {"Transformer", "@sym:1"},
        {"Busbar", "@sym:1"},
        {"Earthing Switch", "@sym:1"},
        {"Realtime curve", "@chart:realtime"},
        {"History curve", "@chart:history"},
        {"Statistic chart", "@chart:statistic"},
        {"Annunciator", "@sym:4"},
        {"Signal lamp", "@sym:4"},
        {"Soft strap", "@sym:4"},
        {"Hard strap", "@sym:4"},
    };
    for (unsigned i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i) {
        QListWidgetItem *item = new QListWidgetItem(tr(entries[i].trKey), palette_);
        QString payload = QString::fromLatin1(entries[i].mime);
        if (payload.startsWith(QString::fromLatin1("@sym:"))) {
            payload += QLatin1Char('|') + item->text();
        }
        if (!payload.isEmpty()) {
            item->setData(Qt::UserRole, payload);
        }
    }

    connect(scene_, SIGNAL(elementSelectionChanged(QString)), this, SLOT(onElementSelectionChanged(QString)));
    connect(scene_, SIGNAL(sceneMutated()), this, SLOT(onSceneMutated()));
    connect(palette_, SIGNAL(itemDoubleClicked(QListWidgetItem *)), this, SLOT(onPaletteItemActivated(QListWidgetItem *)));
    connect(saveButton_, SIGNAL(clicked()), this, SLOT(saveToDatabase()));

    ownedMockDb_.open(0);
    attachDbSession(&ownedMockDb_);
    useOwnedMockDb_ = true;
    loadMockPointTables();
    copyPanel_->setContext(document_, scene_, &ownedMockDb_, saveService_);
    decisionPanel_->setContext(document_, scene_, &ownedMockDb_, saveService_);
    chartBindPanel_->setContext(document_, scene_, &ownedMockDb_);
}

void WiringCanvasWidget::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    caption_->setText(tr("Wiring Canvas"));
    caption_->setWordWrap(true);
    root->addWidget(caption_);

    QGroupBox *layerBox = new QGroupBox(tr("Layers"), splitter_);
    layerBox->setMinimumWidth(140);
    QVBoxLayout *layerLayout = new QVBoxLayout(layerBox);
    layerView_->setModel(layerModel_);
    layerLayout->addWidget(layerView_, 1);
    QPushButton *addLayer = new QPushButton(tr("Add Layer"), layerBox);
    addLayer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    layerLayout->addWidget(addLayer);
    connect(addLayer, SIGNAL(clicked()), layerModel_, SLOT(addLayer()));

    QGroupBox *canvasBox = new QGroupBox(tr("Canvas"), splitter_);
    QVBoxLayout *canvasLayout = new QVBoxLayout(canvasBox);
    canvasLayout->addWidget(view_, 1);

    QGroupBox *rightBox = new QGroupBox(tr("Symbols and Bindings"), splitter_);
    rightBox->setMinimumWidth(300);
    QVBoxLayout *rightLayout = new QVBoxLayout(rightBox);
    QLabel *dragHint = new QLabel(tr("Drag onto canvas"), rightBox);
    dragHint->setWordWrap(true);
    rightLayout->addWidget(dragHint);
    rightLayout->addWidget(palette_);
    rightLayout->addWidget(bindPanel_);
    rightLayout->addWidget(chartBindPanel_);
    rightLayout->addWidget(decisionPanel_);
    rightLayout->addWidget(copyPanel_, 1);

    splitter_->addWidget(layerBox);
    splitter_->addWidget(canvasBox);
    splitter_->addWidget(rightBox);
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 4);
    splitter_->setStretchFactor(2, 3);
    splitter_->setChildrenCollapsible(false);

    root->addWidget(splitter_, 1);

    saveButton_->setMinimumWidth(260);
    saveButton_->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
    root->addWidget(saveButton_);
    setLayout(root);
}

void WiringCanvasWidget::setDocument(CanvasDocument *document)
{
    document_ = document;
    layerModel_->setDocument(document);
    bindPanel_->setDocument(document);
    chartBindPanel_->setContext(document, scene_, &ownedMockDb_);
    copyPanel_->setContext(document, scene_, &ownedMockDb_, saveService_);
    decisionPanel_->setContext(document, scene_, &ownedMockDb_, saveService_);
    scene_->setDocument(document);
    refreshCaption();
    layerModel_->refresh();
}

void WiringCanvasWidget::attachDbSession(ICanvasDbSession *session)
{
    dbSession_ = session;
    versionChannel_ = new CanvasVersionChannel(dbSession_);
    saveService_ = new CanvasSaveService(dbSession_, versionChannel_);
    copyPanel_->setContext(document_, scene_, &ownedMockDb_, saveService_);
    decisionPanel_->setContext(document_, scene_, &ownedMockDb_, saveService_);
    chartBindPanel_->setContext(document_, scene_, &ownedMockDb_);
}

void WiringCanvasWidget::loadMockPointTables()
{
    QList<RtAnalogRow> analog;
    QList<RtDigitalRow> digital;
    QList<RtControlRow> control;
    QList<RtPowerRow> power;
    QList<ArpSetRow> set;
    analog = ownedMockDb_.analogRows();
    digital = ownedMockDb_.digitalRows();
    control = ownedMockDb_.controlRows();
    power = ownedMockDb_.powerRows();
    set = ownedMockDb_.setRows();
    bindPanel_->setPointTables(analog, digital, control, power, set);
}

void WiringCanvasWidget::saveToDatabase()
{
    if (document_ == 0 || saveService_ == 0) {
        return;
    }
    CanvasSaveOptions options;
    options.modifyUser = QString::fromLatin1("canvas");
    options.saveUser = QString::fromLatin1("canvas");
    options.indexType = 2;
    QString error;
    if (!saveService_->saveDocument(document_, options, &error)) {
        QMessageBox::warning(this, tr("Save Failed"), error);
        return;
    }
    QMessageBox::information(this, tr("Save Succeeded"), tr("Diagram and bindings committed via version channel."));
}

void WiringCanvasWidget::onPaletteItemActivated(QListWidgetItem *item)
{
    if (item == 0 || scene_ == 0) {
        return;
    }
    const QString payload = item->data(Qt::UserRole).toString();
    scene_->addElementFromPalette(payload.isEmpty() ? item->text() : payload, QPointF(0.0, 0.0));
}

void WiringCanvasWidget::onElementSelectionChanged(const QString &elementId)
{
    bindPanel_->setSelectedElementId(elementId);
    chartBindPanel_->setSelectedElementId(elementId);
    decisionPanel_->setSelectedElementId(elementId);
}

void WiringCanvasWidget::onSceneMutated()
{
    refreshCaption();
}

void WiringCanvasWidget::refreshCaption()
{
    if (document_ == 0) {
        caption_->setText(tr("Wiring Canvas"));
        return;
    }
    caption_->setText(tr("Wiring Canvas — %1").arg(document_->displayTitle()));
}

} // namespace canvas
} // namespace arp
