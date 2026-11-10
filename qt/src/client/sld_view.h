#ifndef ARP_RUN_SLD_VIEW_H
#define ARP_RUN_SLD_VIEW_H

#include "arp_canvas/canvas_document.h"
#include "arp_canvas/wiring_canvas_view.h"
#include "arp_canvas/wiring_scene.h"

#include <QWidget>

/* 运行态主接线图：复用现有 WiringCanvasView / WiringScene，只读展示，不含编辑侧栏。 */
class SldView : public QWidget {
    Q_OBJECT
public:
    explicit SldView(QWidget *parent = 0);
    void loadSampleStation();
    int itemCount() const;

private:
    arp::canvas::CanvasDocument m_document;
    arp::canvas::WiringScene *m_scene;
    arp::canvas::WiringCanvasView *m_view;
};

#endif
