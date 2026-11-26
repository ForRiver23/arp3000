#ifndef ARP_STUDIO_STUDIO_UI_H
#define ARP_STUDIO_STUDIO_UI_H

#include "arp/studio/export.h"

#include <QCoreApplication>
#include <QString>

/* 可见文案的 tr() 源串直接写简体中文。没有装上译文时，界面就是这些源串。
 * qt/i18n 里的 en_US 目录只是可选英文，不是中文的显示路径。
 */
namespace arp {
namespace studio {

class ARP_STUDIO_CORE_EXPORT StudioUi {
    Q_DECLARE_TR_FUNCTIONS(StudioUi)
};


}  // namespace studio
}  // namespace arp

#endif
