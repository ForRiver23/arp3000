#include "commcfg_page.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    commcfg::CommCfgPage page;
    page.setWindowTitle(QObject::tr("通讯配置"));
    page.resize(1100, 720);
    page.show();

    return app.exec();
}
