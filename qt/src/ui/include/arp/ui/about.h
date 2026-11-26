#ifndef ARP_UI_ABOUT_H
#define ARP_UI_ABOUT_H

#include "arp/ui/export.h"

#include <QString>

class QWidget;

namespace arp {
namespace ui {

/* 「关于」的正文：产品名、简介、程序名、版本与提交号、编译时间、Qt 版本。
 * 版本、提交号、编译时间与命令行 -v 同一份（arp/core/build_info.h）；没登记编译时间时写「未记录」。
 */
ARP_UI_EXPORT QString aboutText(const QString &title, const QString &program, const QString &summary);

/* 弹出「关于」（模态）。标题「关于<产品名>」。 */
ARP_UI_EXPORT void showAbout(QWidget *parent, const QString &title, const QString &program,
               const QString &summary);

} // namespace ui
} // namespace arp

#endif
