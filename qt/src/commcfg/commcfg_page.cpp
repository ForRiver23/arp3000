#include "commcfg_page.h"

#include "commcfg_fake_data.h"
#include "commcfg_node_panel.h"
#include "commcfg_port_table_model.h"
#include "commcfg_protocol_delegate.h"
#include "commcfg_sys_net_panel.h"
#include "commcfg_unit_table_model.h"

#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QHeaderView>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

namespace commcfg {

CommCfgPage::CommCfgPage(QWidget *parent)
    : QWidget(parent),
      m_sysPanel(0),
      m_nodePanel(0),
      m_portModel(0),
      m_unitModel(0),
      m_protocolDelegate(0),
      m_portView(0),
      m_unitView(0),
      m_portModelCombo(0),
      m_portModelHint(0)
{
    QVBoxLayout *root = new QVBoxLayout(this);

    m_sysPanel = new CommCfgSysNetPanel(this);
    root->addWidget(m_sysPanel);

    QSplitter *topSplit = new QSplitter(Qt::Horizontal, this);
    m_nodePanel = new CommCfgNodePanel(topSplit);
    topSplit->addWidget(m_nodePanel);
    topSplit->setStretchFactor(0, 1);
    root->addWidget(topSplit);

    QSplitter *tables = new QSplitter(Qt::Vertical, this);

    QGroupBox *portBox = new QGroupBox(tr("通讯端口 (CFGCOMMPORT)"), tables);
    QVBoxLayout *portLayout = new QVBoxLayout(portBox);

    QHBoxLayout *portToolbar = new QHBoxLayout();
    portToolbar->addWidget(new QLabel(tr("PORTMODEL 参考："), portBox));
    m_portModelCombo = new QComboBox(portBox);
    portToolbar->addWidget(m_portModelCombo, 1);
    portLayout->addLayout(portToolbar);

    m_portModelHint = new QLabel(portBox);
    m_portModelHint->setWordWrap(true);
    portLayout->addWidget(m_portModelHint);

    m_portView = new QTableView(portBox);
    m_portView->horizontalHeader()->setStretchLastSection(true);
    m_portView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_portView->setAlternatingRowColors(true);
    portLayout->addWidget(m_portView);

    QGroupBox *unitBox = new QGroupBox(tr("装置与通道遥信 (RTUNITINFO)"), tables);
    QVBoxLayout *unitLayout = new QVBoxLayout(unitBox);
    QLabel *unitHint = new QLabel(tr("主备端口区段、A/B 通道占用遥信与 AYX/BYX 状态可编辑。"), unitBox);
    unitHint->setWordWrap(true);
    unitLayout->addWidget(unitHint);

    m_unitView = new QTableView(unitBox);
    m_unitView->horizontalHeader()->setStretchLastSection(true);
    m_unitView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_unitView->setAlternatingRowColors(true);
    unitLayout->addWidget(m_unitView);

    tables->addWidget(portBox);
    tables->addWidget(unitBox);
    tables->setStretchFactor(0, 3);
    tables->setStretchFactor(1, 4);

    topSplit->addWidget(tables);
    topSplit->setStretchFactor(1, 3);

    m_portModel = new CommCfgPortTableModel(this);
    m_unitModel = new CommCfgUnitTableModel(this);
    m_protocolDelegate = new CommCfgProtocolDelegate(this);

    m_portView->setModel(m_portModel);
    m_unitView->setModel(m_unitModel);

    connect(m_portModelCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPortModelChanged(int)));

    loadFakeData();
}

void CommCfgPage::loadFakeData()
{
    m_snapshot = buildFakeCommCfgSnapshot();

    m_sysPanel->bindSnapshot(&m_snapshot);
    m_nodePanel->bindSnapshot(&m_snapshot);

    m_portModel->setSnapshot(&m_snapshot);
    m_unitModel->setSnapshot(&m_snapshot);

    m_portModelCombo->clear();
    m_portModelCombo->addItem(tr("（未选择）"), -1);
    const QStringList models = m_portModel->portModelNameOptions();
    for (int i = 0; i < models.size(); ++i) {
        m_portModelCombo->addItem(models.at(i), i);
    }

    wirePortTable();
    onPortModelChanged(m_portModelCombo->currentIndex());
}

void CommCfgPage::wirePortTable()
{
    m_protocolDelegate->setProtocolOptions(m_portModel->protocolOptions());
    m_portView->setItemDelegateForColumn(m_portModel->protocolColumnIndex(), m_protocolDelegate);
}

void CommCfgPage::onPortModelChanged(int index)
{
    if (index <= 0 || !m_snapshot.portModels.size()) {
        m_portModelHint->setText(tr("选择 PORTMODEL 可查看模板中的 PARANETMASK/PARANETGATE/PARANETPORT（只读提示）。"));
        return;
    }
    const int row = m_portModelCombo->itemData(index).toInt();
    if (row < 0 || row >= m_snapshot.portModels.size()) {
        return;
    }
    const PortModelRow &pm = m_snapshot.portModels.at(row);
    m_portModelHint->setText(
        tr("模板「%1」：PARANETPORT=%2，PARANETMASK/PARANETGATE/PARANETADDR 均为占位显示。")
            .arg(pm.portName)
            .arg(pm.paraNetPort));
}

} // namespace commcfg
