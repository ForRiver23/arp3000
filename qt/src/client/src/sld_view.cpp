#include "sld_view.h"

#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/sld_binding.h"

#include <QFont>
#include <QGraphicsView>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QResizeEvent>
#include <QShowEvent>
#include <QVBoxLayout>

namespace arp {
namespace client {

SldView::SldView(QWidget *parent)
    : QWidget(parent),
      m_scene(new arp::canvas::WiringScene(this)),
      m_view(new QGraphicsView(this)),
      m_offline(new QLabel(tr("实时数据中断"), this))
{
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

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_offline);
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
    m_offline->setVisible(!connected);
}

void SldView::setPointNames(const arp::canvas::RuntimeCatalog &catalog) {
    m_scene->setPointNames(arp::canvas::PointTableKind::RtDigital, catalog.digitalNames);
    m_scene->setPointNames(arp::canvas::PointTableKind::RtAnalog, catalog.analogNames);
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
