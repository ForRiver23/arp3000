#include "arp_canvas/canvas_window.h"

#include "arp_canvas/mock_canvas_data.h"

#include <QAction>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>

namespace arp {
namespace canvas {

CanvasWindow::CanvasWindow(QWidget *parent) : QMainWindow(parent), canvasWidget_(new WiringCanvasWidget(this))
{
    setWindowTitle(tr("Wiring Canvas"));
    setCentralWidget(canvasWidget_);
    statusBar()->showMessage(tr("Ready"));
    setMinimumSize(1000, 640);

    QMenu *fileMenu = menuBar()->addMenu(tr("File"));
    QAction *openSample = fileMenu->addAction(tr("Open Sample Diagram"));
    connect(openSample, SIGNAL(triggered()), this, SLOT(onOpenSample()));
    fileMenu->addSeparator();
    QAction *quit = fileMenu->addAction(tr("Quit"));
    connect(quit, SIGNAL(triggered()), this, SLOT(close()));

    QMenu *helpMenu = menuBar()->addMenu(tr("Help"));
    QAction *about = helpMenu->addAction(tr("About"));
    connect(about, SIGNAL(triggered()), this, SLOT(onAbout()));

    resize(1180, 720);
    openSampleDocument();
}

void CanvasWindow::openSampleDocument()
{
    MockCanvasData::fillSampleDocument(&document_);
    canvasWidget_->setDocument(&document_);
    statusBar()->showMessage(tr("Sample diagram loaded"));
}

void CanvasWindow::onOpenSample()
{
    openSampleDocument();
}

void CanvasWindow::onAbout()
{
    QMessageBox::information(
        this,
        tr("Wiring Canvas"),
        tr("Drag-and-drop symbols, wiring, layers, and point-table bindings.\n"
           "Uses only existing PICFILEINFO / SCENEFILEINFO / PICENGINEERINFO columns "
           "and the five telecontrol point tables."));
}

} // namespace canvas
} // namespace arp
