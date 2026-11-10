#include "dbmaint_style.h"
#include "dbmaint_window.h"
#include "demo_data.h"
#include "self_check.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QEventLoop>
#include <QLocale>
#include <QPushButton>
#include <QMetaType>
#include <QPixmap>
#include <QTimer>
#include <QVector>

#include <cstdio>

namespace {

int capturePages(arp::dbmaint::DbMaintWindow *window, const QString &directory)
{
    QDir dir(directory);
    if (!dir.mkpath(QString::fromLatin1("."))) {
        return 1;
    }
    const char *names[] = {"import", "export", "upgrade", "backup", "cleanup", "history"};
    window->resize(1280, 800);
    window->show();
    QApplication::processEvents();
    for (int i = 0; i < 6; ++i) {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(window, &arp::dbmaint::DbMaintWindow::settled, &loop, &QEventLoop::quit);
        timer.start(4000);
        if (i == 5) {
            const QList<QComboBox *> boxes = window->findChildren<QComboBox *>();
            for (int b = 0; b < boxes.size(); ++b) {
                const int row = boxes.at(b)->findText(QString::fromUtf8("遥信变位记录"));
                if (row >= 0) {
                    boxes.at(b)->setCurrentIndex(row);
                }
            }
        }
        window->selectPage(i);
        loop.exec();
        QApplication::processEvents();
        const QPixmap shot = window->grab();
        if (shot.isNull()) {
            return 1;
        }
        const QString path = dir.filePath(QString::fromLatin1(names[i]) + QString::fromLatin1(".png"));
        if (!shot.save(path)) {
            return 1;
        }
    }
    window->resize(640, 420);
    QApplication::processEvents();
    window->selectPage(5);
    QApplication::processEvents();
    if (!window->grab().save(dir.filePath(QString::fromLatin1("compact-history.png")))) {
        return 1;
    }
    const QList<QPushButton *> buttons = window->findChildren<QPushButton *>();
    for (int i = 0; i < buttons.size(); ++i) {
        if (buttons.at(i)->text() == QString::fromUtf8("折叠导航")) {
            buttons.at(i)->click();
            break;
        }
    }
    QApplication::processEvents();
    if (!window->grab().save(dir.filePath(QString::fromLatin1("collapsed-history.png")))) {
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    arp::dbmaint::DbMaintStyle::apply(&app);
    qRegisterMetaType<QVector<QStringList> >("QVector<QStringList>");

    bool selfTest = false;
    QString shotDir;
    QString sqliteDriver;
    QString sqliteSchema;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromUtf8(argv[i]);
        if (arg == QLatin1String("--self-test")) {
            selfTest = true;
        } else if (arg == QLatin1String("--self-test-sqlite")) {
            if (i + 2 >= argc) {
                std::fprintf(stderr, "用法: arp_dbmaint_demo --self-test-sqlite <驱动路径> <01_schema.sql>\n");
                return 2;
            }
            sqliteDriver = QString::fromUtf8(argv[++i]);
            sqliteSchema = QString::fromUtf8(argv[++i]);
        } else if (arg == QLatin1String("--screenshot-dir") && i + 1 < argc) {
            shotDir = QString::fromUtf8(argv[++i]);
        }
    }
    if (!sqliteDriver.isEmpty()) {
        return arp::dbmaint::runSqliteSelfCheck(sqliteDriver, sqliteSchema);
    }
    if (selfTest) {
        return arp::dbmaint::runSelfCheck();
    }

    arp::dbmaint::MemorySession session;
    QString error;
    if (!arp::dbmaint::seedDemo(&session, &error)) {
        return 1;
    }
    arp::dbmaint::ConfigTableHooks hooks;
    arp::dbmaint::DbMaintWindow window;
    window.setSession(&session);
    window.setHooks(&hooks);
    window.start();
    if (!shotDir.isEmpty()) {
        return capturePages(&window, shotDir);
    }
    window.resize(1280, 800);
    window.show();
    window.selectPage(0);
    return app.exec();
}
