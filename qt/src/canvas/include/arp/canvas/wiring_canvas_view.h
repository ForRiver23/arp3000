#ifndef ARP_CANVAS_WIRING_CANVAS_VIEW_H
#define ARP_CANVAS_WIRING_CANVAS_VIEW_H

#include "arp/canvas/export.h"

#include "wiring_scene.h"

#include <QGraphicsView>

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT WiringCanvasView : public QGraphicsView {
    Q_OBJECT

public:
    explicit WiringCanvasView(QWidget *parent = 0);

    void setWiringScene(WiringScene *scene);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void fitCanvasToView();

    WiringScene *wiringScene_;
    bool framed_;
};

} // namespace canvas
} // namespace arp

#endif
