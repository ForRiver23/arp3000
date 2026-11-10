#include "db_self_check.h"
#include "self_check.h"
#include "studio_i18n.h"
#include "studio_style.h"
#include "studio_window.h"

#include <QApplication>
#include <QCoreApplication>

int main(int argc, char** argv) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 1, 0)
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QLatin1String("arp3000"));
    QCoreApplication::setApplicationName(QLatin1String("studio"));
    StudioStyle::apply(&app);
    StudioI18n::install(&app);

    const QStringList args = app.arguments();
    const int dbPos = args.indexOf(QString::fromLatin1("--check-db"));
    if (dbPos >= 0) {
        if (dbPos + 2 >= args.size()) {
            return 2;
        }
        return runStudioDbSelfCheck(args.at(dbPos + 1), args.at(dbPos + 2));
    }
    if (args.contains(QString::fromLatin1("--check"))) {
        if (StudioI18n::instance() != nullptr) {
            StudioI18n::instance()->setLanguage(QLatin1String("zh_CN"));
        }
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
