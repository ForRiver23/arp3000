#include "commcfg_page.h"
#include "commcfg_style.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    arp::commcfg::CommCfgStyle::apply(&app);

    arp::commcfg::CommCfgPage page;
    page.setWindowTitle(QObject::tr("通讯配置"));
    page.resize(1480, 920);
    page.show();

    return app.exec();
}
