#ifndef ARP_CLIENT_SLD_VIEW_H
#define ARP_CLIENT_SLD_VIEW_H

#include "arp_canvas/canvas_document.h"
#include "arp_canvas/wiring_canvas_view.h"
#include "arp_canvas/sld_decision.h"
#include "arp_canvas/wiring_scene.h"

#include <QWidget>

namespace arp {
namespace client {

/* 运行态主接线图：复用 WiringCanvasView / WiringScene，只读展示，不含编辑侧栏。 */
class SldView : public QWidget {
    Q_OBJECT

public:
    explicit SldView(QWidget *parent = nullptr);

    void loadSampleStation();
    int itemCount() const;
    const arp::canvas::CanvasDocument &document() const;
    /* 刷新器给出的图元状态：非正常可信度显示为通讯中断，否则按开关位置显示。 */
    void applyDisplayState(const arp::canvas::DisplayState &state);

private:
    arp::canvas::CanvasDocument m_document;
    arp::canvas::WiringScene *m_scene;
    arp::canvas::WiringCanvasView *m_view;
};

} // namespace client
} // namespace arp

#endif
