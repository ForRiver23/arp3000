#include "client_check.h"
#include "palette.h"
#include "run_window.h"

#include <QApplication>
#include <QStringList>
#include <QTextStream>

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_client"));
    arp::client::Palette::apply(&app);

    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--check")) {
            return arp::client::runClientCheck();
        }
        if (args.at(i) == QLatin1String("--help")) {
            QTextStream(stdout) << QStringLiteral("用法：arp_client [--check]\n"
                                                  "  --check  离屏自检，自己退出，通过返回 0\n");
            return 0;
        }
    }

    arp::client::RunWindow window;
    window.show();
    return app.exec();
}
