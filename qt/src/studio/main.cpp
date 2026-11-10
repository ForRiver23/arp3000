#include "db_self_check.h"
#include "self_check.h"
#include "studio_i18n.h"
#include "studio_style.h"
#include "studio_window.h"

#include <QApplication>
#include <QCoreApplication>

#include <cstdio>

namespace studio = arp::studio;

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
    studio::StudioStyle::apply(&app);
    studio::StudioI18n::install(&app);

    const QStringList args = app.arguments();
    const int dbPos = args.indexOf(QString::fromLatin1("--check-db"));
    if (dbPos >= 0) {
        if (dbPos + 2 >= args.size()) {
            return 2;
        }
        return studio::runStudioDbSelfCheck(args.at(dbPos + 1), args.at(dbPos + 2));
    }
    if (args.contains(QString::fromLatin1("--check"))) {
        if (studio::StudioI18n::instance() != nullptr) {
            studio::StudioI18n::instance()->setLanguage(QLatin1String("zh_CN"));
        }
        QString snap;
        const int pos = args.indexOf(QString::fromLatin1("--snap"));
        if (pos >= 0 && pos + 1 < args.size()) {
            snap = args.at(pos + 1);
        }
        return studio::runStudioSelfCheck(snap);
    }

    /* --db-config <ini>：启动即接库，界面数据来自这个库；接库失败时不显示窗口，返回 1。 */
    QString dbConfig;
    const int cfgPos = args.indexOf(QString::fromLatin1("--db-config"));
    if (cfgPos >= 0) {
        if (cfgPos + 1 >= args.size()) {
            std::fprintf(stderr, "用法: arp_studio_main --db-config <ini>\n");
            return 2;
        }
        dbConfig = args.at(cfgPos + 1);
    }
    studio::StudioWindow window(dbConfig);
    if (!window.dbConnectError().isEmpty()) {
        std::fprintf(stderr, "无法连接数据库: %s\n", window.dbConnectError().toUtf8().constData());
        return 1;
    }
    window.show();
    return app.exec();
}
