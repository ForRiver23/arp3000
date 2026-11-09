#ifndef ARP_STUDIO_UI_H
#define ARP_STUDIO_UI_H

#include <QCoreApplication>
#include <QString>

/* English source strings for every user-visible studio phrase.
 * lupdate records StudioUi::tr("...") into qt/i18n/arp3000_*.ts.
 */
class StudioUi {
    Q_DECLARE_TR_FUNCTIONS(StudioUi)
};

#endif
