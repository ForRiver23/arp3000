#include "arp/canvas/wiring_canvas_widget.h"

#include "arp/canvas/chart_bind_panel.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/same_model_copy_panel.h"

#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QList>
#include <QListView>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStringList>
#include <QShowEvent>
#include <QSizePolicy>
#include <QSplitter>
#include <QVBoxLayout>
#include <QMimeData>
#include <QCursor>
#include <QEvent>
#include <QApplication>
#include <QWheelEvent>

namespace arp {
namespace canvas {

namespace {

class PaletteListWidget : public QListWidget {
public:
    explicit PaletteListWidget(QWidget *parent = 0) : QListWidget(parent)
    {
        setDragEnabled(true);
        setDragDropMode(QAbstractItemView::DragOnly);
        setDefaultDropAction(Qt::CopyAction);
        setFocusPolicy(Qt::WheelFocus);
        viewport()->setFocusPolicy(Qt::WheelFocus);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    }

protected:
    QStringList mimeTypes() const override
    {
        return QStringList() << QString::fromLatin1("application/x-arp-canvas-kind");
    }

    QMimeData *mimeData(const QList<QListWidgetItem *> items) const override
    {
        QMimeData *mime = new QMimeData();
        if (!items.isEmpty() && items.first() != 0) {
            const QString kind = items.first()->data(Qt::UserRole).toString();
            const QByteArray payload = kind.isEmpty() ? items.first()->text().toUtf8() : kind.toUtf8();
            mime->setData(QString::fromLatin1("application/x-arp-canvas-kind"), payload);
        }
        return mime;
    }

    bool viewportEvent(QEvent *event) override
    {
        if (event->type() == QEvent::Enter) {
            setFocus(Qt::MouseFocusReason);
        }
        if (event->type() == QEvent::Wheel) {
            setFocus(Qt::MouseFocusReason);
            QWheelEvent *wheel = static_cast<QWheelEvent *>(event);
            QScrollBar *bar = verticalScrollBar();
            int delta = wheel->pixelDelta().y();
            if (delta == 0) {
                delta = wheel->angleDelta().y();
            }
            if (bar != 0 && delta != 0) {
                bar->setValue(bar->value() - delta);
            }
            wheel->accept();
            return true;
        }
        return QListWidget::viewportEvent(event);
    }
};

class RightPaneWheelGuard : public QObject {
public:
    RightPaneWheelGuard(QListWidget *palette, QScrollArea *scroll, QObject *parent)
        : QObject(parent), palette_(palette), scroll_(scroll)
    {
        scroll_->installEventFilter(this);
        if (scroll_->viewport() != 0) {
            scroll_->viewport()->installEventFilter(this);
        }
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Wheel || palette_ == 0 || palette_->viewport() == 0) {
            return QObject::eventFilter(watched, event);
        }
        QWheelEvent *wheel = static_cast<QWheelEvent *>(event);
        QPoint global = wheel->globalPosition().toPoint();
        if (global.isNull()) {
            global = QCursor::pos();
        }
        const QPoint local = palette_->viewport()->mapFromGlobal(global);
        if (!palette_->isVisible() || !palette_->viewport()->rect().contains(local)) {
            return QObject::eventFilter(watched, event);
        }
        Q_UNUSED(watched);
        QApplication::sendEvent(palette_->viewport(), event);
        event->accept();
        return true;
    }

private:
    QListWidget *palette_;
    QScrollArea *scroll_;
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
      saveButton_(new QPushButton(tr("保存到数据库（版本通道）"), this)),
      splitter_(new QSplitter(Qt::Horizontal, this)),
      dbSession_(0),
      versionChannel_(0),
      saveService_(0),
      useOwnedMockDb_(false),
      splitterSized_(false)
{
    buildUi();
    view_->setWiringScene(scene_);
    bindPanel_->setScene(scene_);

    struct PaletteEntry {
        const char *trKey;
        const char *mime;
    };
    const PaletteEntry entries[] = {
        {"断路器", "@sym:1:1"},
        {"隔离开关", "@sym:1:2"},
        {"接地刀闸", "@sym:1:3"},
        {"双绕组变压器", "@sym:1:4"},
        {"三绕组变压器", "@sym:1:5"},
        {"母线", "@sym:1:6"},
        {"电流互感器", "@sym:1:7"},
        {"电压互感器", "@sym:1:8"},
        {"避雷器", "@sym:1:9"},
        {"电容器", "@sym:1:10"},
        {"电抗器", "@sym:1:11"},
        {"发电机", "@sym:1:12"},
        {"直流屏", "@sym:1:27"},
        {"馈线", "@sym:1:28"},
        {"网门", "@sym:1:29"},
        {"地线", "@sym:1:30"},
        {"站用变", "@sym:1:52"},
        {"接地变", "@sym:1:53"},
        {"有载调压", "@sym:1:54"},
        {"光伏", "@sym:2:13"},
        {"风电", "@sym:2:14"},
        {"储能", "@sym:2:15"},
        {"逆变器", "@sym:2:16"},
        {"SVG", "@sym:2:17"},
        {"箱变", "@sym:2:18"},
        {"汇流箱", "@sym:2:26"},
        {"实时曲线", "@chart:realtime"},
        {"历史曲线", "@chart:history"},
        {"统计图", "@chart:statistic"},
        {"光字牌", "@sym:4:4001"},
        {"信号灯", "@sym:4:4002"},
        {"软压板", "@sym:4:4003"},
        {"硬压板", "@sym:4:4004"},
        {"远方就地", "@sym:5:5001"},
        {"网络状态", "@sym:5:5002"},
        {"遥测显示", "@sym:6:6001"},
        {"遥控", "@sym:6:6002"},
        {"遥调", "@sym:6:6003"},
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
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(2, 2, 2, 2);
    root->setSpacing(4);

    caption_->setText(tr("接线画布"));
    caption_->setWordWrap(true);
    root->addWidget(caption_);

    QGroupBox *layerBox = new QGroupBox(tr("图层"), splitter_);
    layerBox->setMinimumWidth(140);
    QVBoxLayout *layerLayout = new QVBoxLayout(layerBox);
    layerLayout->setContentsMargins(4, 4, 4, 4);
    layerLayout->setSpacing(4);
    layerView_->setModel(layerModel_);
    layerLayout->addWidget(layerView_, 1);
    QPushButton *addLayer = new QPushButton(tr("添加图层"), layerBox);
    addLayer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    layerLayout->addWidget(addLayer);
    connect(addLayer, SIGNAL(clicked()), layerModel_, SLOT(addLayer()));

    QGroupBox *canvasBox = new QGroupBox(tr("画布"), splitter_);
    QVBoxLayout *canvasLayout = new QVBoxLayout(canvasBox);
    canvasLayout->setContentsMargins(2, 4, 2, 2);
    canvasLayout->setSpacing(0);
    view_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    canvasLayout->addWidget(view_, 1);

    QGroupBox *rightBox = new QGroupBox(tr("图元与绑点"), splitter_);
    rightBox->setMinimumWidth(300);

    palette_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    palette_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    palette_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    palette_->setFixedHeight(168);

    decisionPanel_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    copyPanel_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    bindPanel_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    chartBindPanel_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    decisionPanel_->setMinimumHeight(qMax(decisionPanel_->sizeHint().height(), 240));
    copyPanel_->setMinimumHeight(qMax(copyPanel_->sizeHint().height(), 280));

    QVBoxLayout *rightBoxLayout = new QVBoxLayout(rightBox);
    rightBoxLayout->setContentsMargins(2, 2, 2, 2);
    rightBoxLayout->setSpacing(2);
    QLabel *dragHint = new QLabel(tr("拖到画布上"), rightBox);
    dragHint->setWordWrap(true);
    rightBoxLayout->addWidget(dragHint);
    rightBoxLayout->addWidget(palette_);

    QWidget *rightPage = new QWidget(rightBox);
    QVBoxLayout *rightLayout = new QVBoxLayout(rightPage);
    rightLayout->setContentsMargins(2, 2, 2, 4);
    rightLayout->setSpacing(4);
    rightLayout->setSizeConstraint(QLayout::SetMinimumSize);
    rightLayout->addWidget(bindPanel_);
    rightLayout->addWidget(chartBindPanel_);
    rightLayout->addWidget(decisionPanel_);
    rightLayout->addWidget(copyPanel_);

    QScrollArea *rightScroll = new QScrollArea(rightBox);
    rightScroll->setWidgetResizable(true);
    rightScroll->setWidget(rightPage);
    rightScroll->setFrameShape(QFrame::NoFrame);
    rightScroll->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    rightScroll->setFocusPolicy(Qt::ClickFocus);
    rightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    rightScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    new RightPaneWheelGuard(palette_, rightScroll, rightScroll);
    rightBoxLayout->addWidget(rightScroll, 1);

    splitter_->addWidget(layerBox);
    splitter_->addWidget(canvasBox);
    splitter_->addWidget(rightBox);
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 4);
    splitter_->setStretchFactor(2, 3);
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(4);
    splitter_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    root->addWidget(splitter_, 1);

    saveButton_->setMinimumWidth(260);
    saveButton_->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
    root->addWidget(saveButton_);
    setLayout(root);
}

void WiringCanvasWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (splitterSized_ || splitter_ == 0 || splitter_->width() < 1) {
        return;
    }
    splitterSized_ = true;
    const int handle = splitter_->handleWidth() * 2;
    const int inner = qMax(0, splitter_->width() - handle);
    QList<int> sizes;
    sizes << inner / 8 << inner * 4 / 8 << (inner - inner / 8 - inner * 4 / 8);
    splitter_->setSizes(sizes);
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
    bindPanel_->setSymbolBindContext(ownedMockDb_.statusColumnRows(), ownedMockDb_.sysInfoBind());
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
        caption_->setText(tr("接线画布"));
        return;
    }
    caption_->setText(tr("接线画布 — %1").arg(document_->displayTitle()));
}

} // namespace canvas
} // namespace arp
