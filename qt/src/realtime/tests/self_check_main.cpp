#include "arp/realtime/realtime_self_check.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QStringList>
#include <QTextStream>

int main(int argc, char **argv)
{
    arp::ui::Metrics::prepareHighDpi();
    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("arp_realtime_check"));
    arp::ui::Palette::applyPaper(&application);

    const QStringList args = application.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("用法：arp_realtime_check [--help] [--version]\n"
                                  "运行实时数据页自检，通过返回 0。\n");
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("arp_realtime_check 0.1.0\n");
            return 0;
        }
        if (arg == QLatin1String("--check") || arg == QLatin1String("--self-check")) {
            continue;
        }
        QTextStream err(stderr);
        err.setCodec("UTF-8");
        err << QStringLiteral("arp_realtime_check: 未知选项 ") << arg << QLatin1Char('\n');
        return 2;
    }

    return arp::runRealtimeSelfCheck();
}
