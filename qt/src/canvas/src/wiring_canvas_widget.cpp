#include "arp_canvas/wiring_canvas_widget.h"

#include "arp_canvas/mock_canvas_data.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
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
        mime->setData("application/x-arp-canvas-kind", item->text().toUtf8());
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
      palette_(new PaletteListWidget(this)),
      caption_(new QLabel(this)),
      saveButton_(new QPushButton(tr("保存到库（版本通道）"), this)),
      splitter_(new QSplitter(Qt::Horizontal, this)),
      dbSession_(0),
      versionChannel_(0),
      saveService_(0),
      useOwnedMockDb_(false)
{
    buildUi();
    view_->setWiringScene(scene_);
    bindPanel_->setScene(scene_);

    QStringList kinds;
    kinds << tr("断路器") << tr("隔离开关") << tr("变压器") << tr("母线") << tr("接地刀闸");
    palette_->addItems(kinds);

    connect(scene_, SIGNAL(elementSelectionChanged(QString)), this, SLOT(onElementSelectionChanged(QString)));
    connect(scene_, SIGNAL(sceneMutated()), this, SLOT(onSceneMutated()));
    connect(palette_, SIGNAL(itemDoubleClicked(QListWidgetItem *)), this, SLOT(onPaletteItemActivated(QListWidgetItem *)));
    connect(saveButton_, SIGNAL(clicked()), this, SLOT(saveToDatabase()));

    ownedMockDb_.open(0);
    attachDbSession(&ownedMockDb_);
    useOwnedMockDb_ = true;
    loadMockPointTables();
}

void WiringCanvasWidget::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    caption_->setText(tr("接线画布"));
    root->addWidget(caption_);

    QGroupBox *layerBox = new QGroupBox(tr("图层"), splitter_);
    QVBoxLayout *layerLayout = new QVBoxLayout(layerBox);
    layerView_->setModel(layerModel_);
    layerLayout->addWidget(layerView_);
    QPushButton *addLayer = new QPushButton(tr("添加图层"), layerBox);
    layerLayout->addWidget(addLayer);
    connect(addLayer, SIGNAL(clicked()), layerModel_, SLOT(addLayer()));

    QGroupBox *canvasBox = new QGroupBox(tr("画布"), splitter_);
    QVBoxLayout *canvasLayout = new QVBoxLayout(canvasBox);
    canvasLayout->addWidget(view_, 1);

    QGroupBox *rightBox = new QGroupBox(tr("图元与绑点"), splitter_);
    QVBoxLayout *rightLayout = new QVBoxLayout(rightBox);
    rightLayout->addWidget(new QLabel(tr("拖放到画布"), rightBox));
    rightLayout->addWidget(palette_);
    rightLayout->addWidget(bindPanel_, 1);

    splitter_->addWidget(layerBox);
    splitter_->addWidget(canvasBox);
    splitter_->addWidget(rightBox);
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 4);
    splitter_->setStretchFactor(2, 2);

    root->addWidget(splitter_, 1);
    root->addWidget(saveButton_);
    setLayout(root);
}

void WiringCanvasWidget::setDocument(CanvasDocument *document)
{
    document_ = document;
    layerModel_->setDocument(document);
    bindPanel_->setDocument(document);
    scene_->setDocument(document);
    refreshCaption();
    layerModel_->refresh();
}

void WiringCanvasWidget::attachDbSession(ICanvasDbSession *session)
{
    dbSession_ = session;
    versionChannel_ = new CanvasVersionChannel(dbSession_);
    saveService_ = new CanvasSaveService(dbSession_, versionChannel_);
}

void WiringCanvasWidget::loadMockPointTables()
{
    QList<RtAnalogRow> analog;
    QList<RtDigitalRow> digital;
    QList<RtControlRow> control;
    QList<RtPowerRow> power;
    QList<ArpSetRow> set;
    MockCanvasData::fillSamplePointTables(&analog, &digital, &control, &power, &set);
    bindPanel_->setPointTables(analog, digital, control, power, set);
}

void WiringCanvasWidget::saveToDatabase()
{
    if (document_ == 0 || saveService_ == 0) {
        return;
    }
    CanvasSaveOptions options;
    options.modifyUser = QString::fromUtf8("canvas");
    options.saveUser = QString::fromUtf8("canvas");
    options.indexType = 2;
    QString error;
    if (!saveService_->saveDocument(document_, options, &error)) {
        QMessageBox::warning(this, tr("保存失败"), error);
        return;
    }
    QMessageBox::information(this, tr("保存成功"), tr("画面与绑点已通过版本通道写入。"));
}

void WiringCanvasWidget::onPaletteItemActivated(QListWidgetItem *item)
{
    if (item == 0 || scene_ == 0) {
        return;
    }
    scene_->addElementFromPalette(item->text(), QPointF(0.0, 0.0));
}

void WiringCanvasWidget::onElementSelectionChanged(const QString &elementId)
{
    bindPanel_->setSelectedElementId(elementId);
}

void WiringCanvasWidget::onSceneMutated()
{
    refreshCaption();
}

void WiringCanvasWidget::refreshCaption()
{
    if (document_ == 0) {
        caption_->setText(tr("接线画布"));
        return;
    }
    caption_->setText(tr("接线画布 — %1").arg(document_->displayTitle()));
}

} // namespace canvas
} // namespace arp
