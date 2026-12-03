#include "dbmaint_window.h"
#include "demo_data.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QEventLoop>
#include <QHBoxLayout>
#include <QListWidget>
#include <QLocale>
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
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    arp::ui::Palette::applyPaper(&app);
    qRegisterMetaType<QVector<QStringList> >("QVector<QStringList>");

    QString shotDir;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromUtf8(argv[i]);
        if (arg == QLatin1String("--screenshot-dir") && i + 1 < argc) {
            shotDir = QString::fromUtf8(argv[++i]);
        }
    }

    arp::dbmaint::MemorySession session;
    QString error;
    if (!arp::dbmaint::seedDemo(&session, &error)) {
        return 1;
    }
    // 演示框先于窗口建：窗口嵌进去后先析构，从框的子对象里摘掉自己，不会被删两次。
    QWidget frame;
    arp::dbmaint::DbMaintWindow window;
    window.setSession(&session);
    window.start();
    if (!shotDir.isEmpty()) {
        return capturePages(&window, shotDir);
    }
    // 单独演示时没有系统维护的配置导航，左边放一列项目名代替。
    QHBoxLayout *layout = new QHBoxLayout(&frame);
    QListWidget *pages = new QListWidget(&frame);
    pages->addItems(arp::dbmaint::DbMaintWindow::pageTitles());
    pages->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Expanding);
    layout->addWidget(pages);
    layout->addWidget(&window, 1);
    QObject::connect(pages, &QListWidget::currentRowChanged, &window,
                     [&window](int row) { window.selectPage(row); });
    pages->setCurrentRow(0);
    frame.resize(1280, 800);
    frame.show();
    return app.exec();
}
