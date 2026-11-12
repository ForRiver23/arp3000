#include "realtime_page.h"
#include "realtime_self_check.h"
#include "realtime_style.h"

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

    const char *names[] = {"analog", "digital", "power", "control", "calc", "break"};
    const int tabCount = window->page()->tabCount();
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

    window->page()->selectFirstControlRow();
    window->page()->submitCurrentCommand(arp::CommandStep::Select);
    for (int i = 0; i < 4; ++i) {
        QApplication::processEvents();
    }
    if (!window->grab().save(directory + QStringLiteral("/control-command.png"))) {
        return 1;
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
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("arp_realtime_demo"));
    arp::applyRealtimeChrome(&application);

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
            out << QStringLiteral("用法：arp_realtime_demo [--check] [--screenshot-dir 目录]\n"
                                  "  --check  离屏自检，自己退出，通过返回 0（别名 --self-check）\n");
            return 0;
        }
    }

    if (selfCheck) {
        return arp::runRealtimeSelfCheck();
    }

    arp::RealtimeWindow window;
    if (!shotDir.isEmpty()) {
        return saveShots(&window, shotDir);
    }
    window.show();
    return application.exec();
}
