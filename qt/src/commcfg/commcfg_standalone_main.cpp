#include "commcfg_page.h"
#include "commcfg_style.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    commcfg::CommCfgStyle::apply(&app);

    commcfg::CommCfgPage page;
    page.setWindowTitle(QObject::tr("通讯配置"));
    page.resize(1100, 720);
    page.show();

    return app.exec();
}
