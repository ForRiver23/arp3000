#include "arp/ui/about.h"

#include "arp/core/build_info.h"
#include "arp/core/version.h"

#include <QCoreApplication>
#include <QMessageBox>
#include <QStringList>
#include <QtGlobal>

namespace arp {
namespace ui {

QString aboutText(const QString &title, const QString &program, const QString &summary)
{
    QStringList lines;
    lines << title;
    if (!summary.isEmpty()) {
        lines << summary;
    }
    lines << QString();
    lines << QCoreApplication::translate("arp::ui::About", "程序：%1").arg(program);
    const QString commit = QString::fromStdString(arp::core::buildCommit());
    const QString version = QString::fromStdString(arp::core::versionString());
    lines << (commit.isEmpty()
                  ? QCoreApplication::translate("arp::ui::About", "版本：%1").arg(version)
                  : QCoreApplication::translate("arp::ui::About", "版本：%1（提交 %2）")
                        .arg(version, commit));
    const QString built = QString::fromStdString(arp::core::buildTime());
    lines << QCoreApplication::translate("arp::ui::About", "编译时间：%1")
                 .arg(built.isEmpty() ? QCoreApplication::translate("arp::ui::About", "未记录")
                                      : built);
    lines << QCoreApplication::translate("arp::ui::About", "Qt 版本：%1")
                 .arg(QString::fromLatin1(qVersion()));
    return lines.join(QLatin1Char('\n'));
}

void showAbout(QWidget *parent, const QString &title, const QString &program,
               const QString &summary)
{
    QMessageBox::about(parent, QCoreApplication::translate("arp::ui::About", "关于%1").arg(title),
                       aboutText(title, program, summary));
}

} // namespace ui
} // namespace arp
