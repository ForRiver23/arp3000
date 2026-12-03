#include "arp/realtime/realtime_page.h"
#include "arp/realtime/realtime_self_check.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QDir>
#include <QTextStream>

#if !defined(_MSC_VER)  /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
static_assert(__cplusplus >= 201103L && __cplusplus < 201402L,
              "arp_realtime is locked to C++11");
#endif

namespace {

int saveShots(arp::RealtimeWindow *window, const QString &directory)
{
    QDir().mkpath(directory);
    window->page()->setPumpEnabled(false);
    window->resize(1280, 800);
    window->show();
    for (int i = 0; i < 8; ++i) {
        QApplication::processEvents();
    }

    const char *names[] = {"analog", "digital", "power", "control", "calc", "break", "check"};
    const int tabCount = qMin(window->page()->tabCount(), int(sizeof(names) / sizeof(names[0])));
    for (int index = 0; index < tabCount; ++index) {
        window->page()->setCurrentTab(index);
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
        }
        const QString path = directory + QLatin1Char('/') + QString::fromLatin1(names[index]) + QStringLiteral(".png");
        if (!window->grab().save(path)) {
            QTextStream err(stderr);
            err.setCodec("UTF-8");
            err << QStringLiteral("截图失败 ") << path << '\n';
            return 1;
        }
    }

    window->resize(480, 720);
    for (int i = 0; i < 4; ++i) {
        QApplication::processEvents();
    }
    if (!window->grab().save(directory + QStringLiteral("/control-narrow.png"))) {
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    arp::ui::Metrics::prepareHighDpi();
    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("arp_realtime_demo"));
    arp::ui::Palette::applyPaper(&application);

    bool selfCheck = false;
    QString shotDir;
    const QStringList args = application.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--self-check") || args.at(i) == QLatin1String("--check")) {
            selfCheck = true;
        } else if (args.at(i) == QLatin1String("--screenshot-dir") && i + 1 < args.size()) {
            shotDir = args.at(i + 1);
            ++i;
        } else if (args.at(i) == QLatin1String("--help")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("用法：arp_realtime_demo [--check] [--screenshot-dir 目录] [--version]\n"
                                  "  --check                 离屏自检，自己退出，通过返回 0（别名 --self-check）\n"
                                  "  --screenshot-dir 目录   保存各页签截图到指定目录后退出\n"
                                  "  --version               显示版本号并退出\n");
            return 0;
        } else if (args.at(i) == QLatin1String("--version")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("arp_realtime_demo 0.1.0\n");
            return 0;
        }
    }

    if (selfCheck) {
        const int rc = arp::runRealtimeSelfCheck();
        if (rc != 0 || shotDir.isEmpty()) {
            return rc;
        }
    }

    arp::RealtimeWindow window;
    if (!shotDir.isEmpty()) {
        return saveShots(&window, shotDir);
    }
    window.show();
    return application.exec();
}
