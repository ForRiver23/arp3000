#include "arp/canvas/canvas_window.h"

#include <QApplication>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling, true);

    arp::canvas::CanvasWindow window;
    window.show();
  return app.exec();
}
