#ifndef ARP_COMMCFG_SYS_NET_PANEL_H
#define ARP_COMMCFG_SYS_NET_PANEL_H

#include <QWidget>

#include "commcfg_records.h"

class QSpinBox;
class QLabel;

namespace arp {
namespace commcfg {

class CommCfgSysNetPanel : public QWidget
{
    Q_OBJECT

public:
    explicit CommCfgSysNetPanel(QWidget *parent = 0);

    void bindSnapshot(CommCfgSnapshot *snapshot);
    void refresh();

private slots:
    void onFieldEdited();

private:
    void updateHint();

    CommCfgSnapshot *m_snapshot;
    QSpinBox *m_netMode;
    QSpinBox *m_aNetYxId;
    QSpinBox *m_bNetYxId;
    QLabel *m_abHint;
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_SYS_NET_PANEL_H
