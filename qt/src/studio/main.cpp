#include "self_check.h"
#include "studio_style.h"
#include "studio_window.h"
#include "textutil.h"

#include <QApplication>

int main(int argc, char** argv) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 1, 0)
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
    QApplication app(argc, argv);
    StudioStyle::apply(&app);
    app.setApplicationName(zh("维护配置"));

    const QStringList args = app.arguments();
    if (args.contains(QString::fromLatin1("--check"))) {
        QString snap;
        const int pos = args.indexOf(QString::fromLatin1("--snap"));
        if (pos >= 0 && pos + 1 < args.size()) {
            snap = args.at(pos + 1);
        }
        return runStudioSelfCheck(snap);
    }

    StudioWindow window;
    window.show();
    return app.exec();
}
