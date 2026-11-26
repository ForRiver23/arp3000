#ifndef ARP_CANVAS_CANVAS_WINDOW_H
#define ARP_CANVAS_CANVAS_WINDOW_H

#include "arp/canvas/export.h"

#include "canvas_document.h"
#include "wiring_canvas_widget.h"

#include <QMainWindow>

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT CanvasWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit CanvasWindow(QWidget *parent = 0);

    void openSampleDocument();

private slots:
    void onOpenSample();
    void onAbout();

private:
    CanvasDocument document_;
    WiringCanvasWidget *canvasWidget_;
};

} // namespace canvas
} // namespace arp

#endif
