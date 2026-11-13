#include "sld_view.h"

#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/sld_binding.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QFont>
#include <QGraphicsObject>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QPainter>
#include <QPalette>
#include <QResizeEvent>
#include <QShowEvent>
#include <QVBoxLayout>

namespace arp {
namespace client {

namespace {

/* 「定位」的框：比白底块再大一圈的空心框。 */
class LocateFrame : public QGraphicsObject {
public:
    explicit LocateFrame(const QRectF &rect) : m_rect(rect) {}

    QRectF boundingRect() const override { return m_rect.adjusted(-4.0, -4.0, 4.0, 4.0); }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option,
               QWidget *widget) override {
        Q_UNUSED(option);
        Q_UNUSED(widget);
        QPen pen(arp::ui::SymbolColors::locateFrame(), 3.0);
        pen.setCosmetic(true);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(m_rect);
    }

private:
    QRectF m_rect;
};

}  // namespace

SldView::SldView(QWidget *parent)
    : QWidget(parent),
      m_scene(new arp::canvas::WiringScene(this)),
      m_view(new QGraphicsView(this)),
      m_offline(new QLabel(tr("实时数据中断"), this)),
      m_interruptBar(new QWidget(this)),
      m_interruptText(new QLabel(m_interruptBar)),
      m_locate(new QPushButton(tr("定位"), m_interruptBar)),
      m_connected(true),
      m_interruptedPoints(0),
      m_locateIndex(-1),
      m_frameTimer(new QTimer(this)),
      m_frameTicks(0) {
    setObjectName(QStringLiteral("sld.view"));
    connect(m_scene, SIGNAL(elementSelectionChanged(QString)), this, SIGNAL(elementClicked(QString)));
    m_view->setObjectName(QStringLiteral("sld.canvas"));
    m_view->setScene(m_scene);
    m_view->setRenderHint(QPainter::Antialiasing, true);
    m_view->setRenderHint(QPainter::TextAntialiasing, true);
    m_view->setAcceptDrops(false);
    m_view->setDragMode(QGraphicsView::NoDrag);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // 画面四周留出的空白也是黑色（sld-style 第 1 节：居中留黑边）。
    m_view->setBackgroundBrush(QBrush(QColor(0, 0, 0)));
    m_view->setFrameShape(QFrame::NoFrame);
    m_scene->setRuntimeLook(true);

    // 断链提示：红底白字，放在画面顶部，正常时隐藏（sld-runtime 第 2 节）。
    m_offline->setObjectName(QStringLiteral("sld.offline"));
    m_offline->setAlignment(Qt::AlignCenter);
    m_offline->setAutoFillBackground(true);
    QPalette offlinePalette = m_offline->palette();
    offlinePalette.setColor(QPalette::Window, QColor(200, 0, 0));
    offlinePalette.setColor(QPalette::WindowText, QColor(255, 255, 255));
    m_offline->setPalette(offlinePalette);
    QFont offlineFont = m_offline->font();
    offlineFont.setPointSize(16);
    offlineFont.setBold(true);
    m_offline->setFont(offlineFont);
    m_offline->setContentsMargins(0, 4, 0, 4);
    m_offline->hide();

    // 部分点通讯中断：画面顶部一条提示，状态色用「通讯中断」，旁边「定位」按钮（sld-runtime 第 2
    // 节）。
    m_interruptBar->setObjectName(QStringLiteral("sld.interrupt"));
    m_interruptText->setObjectName(QStringLiteral("sld.interruptText"));
    m_locate->setObjectName(QStringLiteral("sld.locate"));
    m_locate->setToolTip(tr("跳到下一个通讯中断的图元"));
    m_interruptBar->setAutoFillBackground(true);
    arp::ui::StatusColors::apply(m_interruptBar, arp::ui::StatusTone::CommBreak, true);
    QFont noticeFont = m_interruptText->font();
    noticeFont.setBold(true);
    m_interruptText->setFont(noticeFont);
    const int gap = arp::ui::Metrics::gap();
    QHBoxLayout *bar = new QHBoxLayout(m_interruptBar);
    bar->setContentsMargins(gap * 2, gap, gap * 2, gap);
    bar->setSpacing(gap * 2);
    bar->addStretch(1);
    bar->addWidget(m_interruptText);
    bar->addWidget(m_locate);
    bar->addStretch(1);
    m_interruptBar->hide();
    connect(m_locate, &QPushButton::clicked, this, [this]() { locateNextInterrupted(); });
    m_frameTimer->setInterval(250);
    connect(m_frameTimer, &QTimer::timeout, this, [this]() { onFrameTick(); });

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_offline);
    layout->addWidget(m_interruptBar);
    layout->addWidget(m_view, 1);
    loadSampleStation();
}

void SldView::loadSampleStation()
{
    arp::canvas::MockCanvasData::fillSampleDocument(&m_document);
    m_scene->setDocument(&m_document);
    const QMap<QString, arp::symbols::SymbolState> states =
        arp::canvas::MockCanvasData::sampleElementStates(m_document.sceneData());
    for (QMap<QString, arp::symbols::SymbolState>::const_iterator it = states.constBegin();
         it != states.constEnd(); ++it) {
        m_scene->setElementState(it.key(), it.value());
    }
}

int SldView::itemCount() const
{
    return m_scene != nullptr ? m_scene->items().size() : 0;
}

const arp::canvas::CanvasDocument &SldView::document() const
{
    return m_document;
}

void SldView::setFlashPhase(bool on)
{
    m_scene->setFlashPhase(on);
}

void SldView::setConnected(bool connected)
{
    m_connected = connected;
    m_offline->setVisible(!connected);
    updateInterruptBar();
}

void SldView::setInterruption(int points, const QStringList &elements) {
    m_interruptedPoints = points;
    m_interruptedElements = elements;
    if (m_locateIndex >= elements.size()) {
        m_locateIndex = -1;
    }
    updateInterruptBar();
}

/* 整库断链时只显示「实时数据中断」；连着库且有点中断时显示点数和「定位」；全部恢复后收起。 */
void SldView::updateInterruptBar() {
    const bool show = m_connected && m_interruptedPoints > 0;
    m_interruptText->setText(tr("本画面 %1 个点通讯中断").arg(m_interruptedPoints));
    m_locate->setEnabled(!m_interruptedElements.isEmpty());
    m_interruptBar->setVisible(show);
}

bool SldView::interruptNoticeVisible() const { return !m_interruptBar->isHidden(); }

QString SldView::interruptNoticeText() const { return m_interruptText->text(); }

QString SldView::locateNextInterrupted() {
    if (m_interruptedElements.isEmpty()) {
        return QString();
    }
    m_locateIndex = (m_locateIndex + 1) % m_interruptedElements.size();
    const QString id = m_interruptedElements.at(m_locateIndex);
    QRectF target;
    const QList<QGraphicsItem *> all = m_scene->items();
    for (int i = 0; i < all.size(); ++i) {
        const arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == id) {
            target = node->mapRectToScene(node->symbolRect());
        }
    }
    if (target.isNull()) {
        return QString();
    }
    // 看得见：整幅铺满时本来就在视图里；放大看局部时滚过去。框比白底块再大一圈，闪两下（亮灭各两次）。
    m_view->ensureVisible(target, 40, 40);
    delete m_frame.data();
    m_frame = new LocateFrame(target.adjusted(-10.0, -10.0, 10.0, 10.0));
    m_frame->setZValue(1.0e9);
    m_scene->addItem(m_frame);
    m_framedElement = id;
    m_frameTicks = 0;
    m_frameTimer->start();
    return id;
}

QString SldView::framedElement() const { return m_framedElement; }

void SldView::onFrameTick() {
    ++m_frameTicks;
    if (m_frameTicks >= 4 || m_frame.isNull()) {
        m_frameTimer->stop();
        delete m_frame.data();
        m_framedElement.clear();
        return;
    }
    m_frame->setVisible(m_frameTicks % 2 == 0);
}

void SldView::setPointNames(const arp::canvas::RuntimeCatalog &catalog) {
    m_scene->setPointNames(arp::canvas::PointTableKind::RtDigital, catalog.digitalNames);
    m_scene->setPointNames(arp::canvas::PointTableKind::RtAnalog, catalog.analogNames);
}

arp::canvas::NodeGraphicsItem *SldView::nodeOf(const QString &elementId) const {
    const QList<QGraphicsItem *> all = m_scene->items();
    for (int i = 0; i < all.size(); ++i) {
        arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == elementId) {
            return node;
        }
    }
    return nullptr;
}

QString SldView::toolTipOf(const QString &elementId) const {
    const QList<QGraphicsItem *> all = m_scene->items();
    for (int i = 0; i < all.size(); ++i) {
        const arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == elementId) {
            return node->toolTip();
        }
    }
    return QString();
}

bool SldView::offlineNoticeVisible() const
{
    return !m_offline->isHidden();
}

void SldView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fitDiagram();
}

void SldView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    fitDiagram();
}

void SldView::fitDiagram()
{
    // 整张图按比例铺满视图，居中留黑边（sld-style 第 1 节）。
    const QRectF bounds = m_scene->itemsBoundingRect().adjusted(-24.0, -24.0, 24.0, 24.0);
    if (bounds.isValid()) {
        m_scene->setSceneRect(bounds);
        m_view->fitInView(bounds, Qt::KeepAspectRatio);
    }
}

void SldView::applyDisplayState(const arp::canvas::DisplayState &state)
{
    m_scene->applyDisplayState(state);
}


} // namespace client
} // namespace arp
