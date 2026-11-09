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
    setWindowTitle(tr("接线画布"));
    setCentralWidget(canvasWidget_);
    statusBar()->showMessage(tr("就绪"));

    QMenu *fileMenu = menuBar()->addMenu(tr("文件"));
    QAction *openSample = fileMenu->addAction(tr("打开示例画面"));
    connect(openSample, SIGNAL(triggered()), this, SLOT(onOpenSample()));
    fileMenu->addSeparator();
    QAction *quit = fileMenu->addAction(tr("退出"));
    connect(quit, SIGNAL(triggered()), this, SLOT(close()));

    QMenu *helpMenu = menuBar()->addMenu(tr("帮助"));
    QAction *about = helpMenu->addAction(tr("关于"));
    connect(about, SIGNAL(triggered()), this, SLOT(onAbout()));

    resize(1100, 700);
    openSampleDocument();
}

void CanvasWindow::openSampleDocument()
{
    MockCanvasData::fillSampleDocument(&document_);
    canvasWidget_->setDocument(&document_);
    statusBar()->showMessage(tr("已加载示例画面"));
}

void CanvasWindow::onOpenSample()
{
    openSampleDocument();
}

void CanvasWindow::onAbout()
{
    QMessageBox::information(
        this,
        tr("接线画布"),
        tr("拖放图元、连线、图层与点表绑点写回。\n仅使用 PICFILEINFO / SCENEFILEINFO / PICENGINEERINFO 与五遥点表已有列。"));
}

} // namespace canvas
} // namespace arp
