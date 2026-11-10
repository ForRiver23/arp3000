#ifndef ARP_COMMCFG_PAGE_H
#define ARP_COMMCFG_PAGE_H

#include <QShowEvent>
#include <QSize>
#include <QWidget>

#include "commcfg_records.h"

class QTableView;
class QComboBox;
class QLabel;

namespace arp {
namespace commcfg {

class CommCfgPortTableModel;
class CommCfgUnitTableModel;
class CommCfgProtocolDelegate;
class CommCfgSysNetPanel;
class CommCfgNodePanel;

// 嵌入 studio 壳时假定 QApplication 已套用与 studio_style 一致的 QSS；
// 本页通过 CommCfgStyle::polish / prepareDataGrid 与 objectName（page.commcfg、grid.*）对齐壳约定。
class CommCfgPage : public QWidget
{
    Q_OBJECT

public:
    explicit CommCfgPage(QWidget *parent = 0);

    void loadFakeData();
    QSize sizeHint() const;

protected:
    void showEvent(QShowEvent *event);

private slots:
    void onPortModelChanged(int index);

private:
    void wirePortTable();

    CommCfgSnapshot m_snapshot;
    CommCfgSysNetPanel *m_sysPanel;
    CommCfgNodePanel *m_nodePanel;
    CommCfgPortTableModel *m_portModel;
    CommCfgUnitTableModel *m_unitModel;
    CommCfgProtocolDelegate *m_protocolDelegate;
    QTableView *m_portView;
    QTableView *m_unitView;
    QComboBox *m_portModelCombo;
    QLabel *m_portModelHint;
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_PAGE_H
