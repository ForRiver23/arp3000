#include "sld_view.h"

#include "arp_canvas/mock_canvas_data.h"

#include <QGraphicsView>
#include <QVBoxLayout>

namespace arp {
namespace client {

SldView::SldView(QWidget *parent)
    : QWidget(parent),
      m_scene(new arp::canvas::WiringScene(this)),
      m_view(new arp::canvas::WiringCanvasView(this))
{
    setObjectName(QStringLiteral("sld.view"));
    m_view->setObjectName(QStringLiteral("sld.canvas"));
    m_view->setWiringScene(m_scene);
    m_view->setAcceptDrops(false);
    m_view->setDragMode(QGraphicsView::ScrollHandDrag);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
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

void SldView::applyDisplayState(const arp::canvas::DisplayState &state)
{
    using arp::canvas::Credibility;
    using arp::canvas::SwitchPosition;
    arp::symbols::SymbolState shown = arp::symbols::SymbolState::Normal;
    if (state.credibility != Credibility::Normal || state.grey) {
        shown = arp::symbols::SymbolState::CommBreak;
    } else if (state.position == SwitchPosition::Open) {
        shown = arp::symbols::SymbolState::Open;
    } else if (state.position == SwitchPosition::Closed) {
        shown = arp::symbols::SymbolState::Closed;
    } else if (state.position == SwitchPosition::Indeterminate) {
        shown = arp::symbols::SymbolState::Indeterminate;
    }
    m_scene->setElementState(state.elementId, shown);
}

} // namespace client
} // namespace arp
