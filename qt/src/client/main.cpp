#include "run_check.h"
#include "run_palette.h"
#include "run_window.h"

#include <QApplication>
#include <QTextStream>

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_client"));
    run_palette::apply(&app);

    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--check") || args.at(i) == QLatin1String("--self-check")) {
            return runMainProgramCheck();
        }
        if (args.at(i) == QLatin1String("--help")) {
            QTextStream(stdout) << QStringLiteral("用法：arp_client [--check]\n"
                                                  "  --check  离屏自检，通过返回 0\n");
            return 0;
        }
    }

    RunWindow window;
    window.show();
    return app.exec();
}
