#ifndef ARP_STUDIO_UI_H
#define ARP_STUDIO_UI_H

#include <QCoreApplication>
#include <QString>

/* Chinese source strings for every user-visible studio phrase.
 * lupdate records StudioUi::tr calls into qt/i18n/arp3000_*.ts.
 * zh_CN is the default. en_US is a translation catalog.
 */
class StudioUi {
    Q_DECLARE_TR_FUNCTIONS(StudioUi)
};

#endif
