#ifndef ARP_COMMCFG_NODE_PANEL_H
#define ARP_COMMCFG_NODE_PANEL_H

#include <QWidget>

#include "commcfg_records.h"

class QGroupBox;
class QListWidget;
class QSpinBox;
class QCheckBox;
class QLabel;
class QLineEdit;

namespace arp {
namespace commcfg {

class CommCfgNodePanel : public QWidget
{
    Q_OBJECT

public:
    explicit CommCfgNodePanel(QWidget *parent = 0);

    void bindSnapshot(CommCfgSnapshot *snapshot);
    QWidget *formWidget() const;

private slots:
    void onNodeSelectionChanged();
    void onNodeFieldEdited();

private:
    void loadNode(int row);
    void updateStatusHint();

    CommCfgSnapshot *m_snapshot;
    QListWidget *m_nodeList;
    QGroupBox *m_formBox;
    QLineEdit *m_nodeName;
    QLineEdit *m_nodeIp1;
    QLineEdit *m_nodeIp2;
    QCheckBox *m_bDoubleNet;
    QSpinBox *m_card1Status;
    QSpinBox *m_card2Status;
    QLabel *m_statusHint;
    int m_currentRow;
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_NODE_PANEL_H
