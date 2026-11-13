#include "commcfg_page.h"

#include "commcfg_fake_data.h"
#include "commcfg_header_view.h"
#include "commcfg_node_panel.h"
#include "commcfg_port_table_model.h"
#include "commcfg_protocol_delegate.h"
#include "commcfg_style.h"
#include "commcfg_sys_net_panel.h"
#include "commcfg_unit_table_model.h"

#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QShowEvent>
#include <QSizePolicy>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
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
    setObjectName(QString::fromLatin1("page.commcfg"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(1);
    root->setContentsMargins(0, 0, 0, 0);

    m_nodePanel = new CommCfgNodePanel(this);
    m_sysPanel = new CommCfgSysNetPanel(this);
    m_sysPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);

    QSplitter *tables = new QSplitter(Qt::Vertical, this);
    tables->setObjectName(QString::fromLatin1("split.commcfg.tables"));
    tables->setHandleWidth(2);
    tables->setChildrenCollapsible(false);
    tables->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QGroupBox *portBox = new QGroupBox(tr("通讯端口"), tables);
    QVBoxLayout *portLayout = new QVBoxLayout(portBox);
    CommCfgStyle::polish(portLayout);
    CommCfgStyle::tightenGroup(portBox);

    QHBoxLayout *portToolbar = new QHBoxLayout();
    portToolbar->setSpacing(2);
    portToolbar->setContentsMargins(0, 0, 0, 0);
    portToolbar->addWidget(new QLabel(tr("端口模板："), portBox));
    m_portModelCombo = new QComboBox(portBox);
    m_portModelCombo->setMaximumWidth(240);
    portToolbar->addWidget(m_portModelCombo, 0);
    m_portModelHint = new QLabel(portBox);
    m_portModelHint->setWordWrap(false);
    m_portModelHint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    portToolbar->addWidget(m_portModelHint, 1);
    portLayout->addLayout(portToolbar);

    m_portView = new QTableView(portBox);
    m_portView->setObjectName(QString::fromLatin1("grid.CFGCOMMPORT"));
    m_portView->setHorizontalHeader(new CommCfgHeaderView(m_portView));
    CommCfgStyle::prepareDataGrid(m_portView);
    m_portView->setEditTriggers(QAbstractItemView::DoubleClicked
                                | QAbstractItemView::SelectedClicked
                                | QAbstractItemView::EditKeyPressed);
    portLayout->addWidget(m_portView, 1);

    QGroupBox *unitBox = new QGroupBox(tr("装置与通道遥信"), tables);
    QVBoxLayout *unitLayout = new QVBoxLayout(unitBox);
    CommCfgStyle::polish(unitLayout);
    CommCfgStyle::tightenGroup(unitBox);
    QLabel *unitHint = new QLabel(tr("主备端口区段、A/B 通道占用遥信和遥信状态可编辑。"), unitBox);
    unitHint->setWordWrap(false);
    unitHint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    unitLayout->addWidget(unitHint);

    m_unitView = new QTableView(unitBox);
    m_unitView->setObjectName(QString::fromLatin1("grid.RTUNITINFO"));
    m_unitView->setHorizontalHeader(new CommCfgHeaderView(m_unitView));
    CommCfgStyle::prepareDataGrid(m_unitView);
    m_unitView->setEditTriggers(QAbstractItemView::DoubleClicked
                                | QAbstractItemView::SelectedClicked
                                | QAbstractItemView::EditKeyPressed);
    unitLayout->addWidget(m_unitView, 1);

    tables->addWidget(portBox);
    tables->addWidget(unitBox);
    tables->setStretchFactor(0, 1);
    tables->setStretchFactor(1, 1);

    QWidget *summary = new QWidget(this);
    summary->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    QVBoxLayout *summaryLayout = new QVBoxLayout(summary);
    summaryLayout->setSpacing(0);
    summaryLayout->setContentsMargins(0, 0, 0, 0);
    summaryLayout->addWidget(m_sysPanel);
    summaryLayout->addWidget(m_nodePanel->formWidget());

    QWidget *top = new QWidget(this);
    top->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    QHBoxLayout *topLayout = new QHBoxLayout(top);
    topLayout->setSpacing(1);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->addWidget(m_nodePanel, 0, Qt::AlignTop);
    topLayout->addWidget(summary, 1);

    root->addWidget(top, 0);
    root->addWidget(tables, 1);

    m_portModel = new CommCfgPortTableModel(this);
    m_unitModel = new CommCfgUnitTableModel(this);
    m_protocolDelegate = new CommCfgProtocolDelegate(this);

    m_portView->setModel(m_portModel);
    m_unitView->setModel(m_unitModel);

    connect(m_portModelCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPortModelChanged(int)));

    loadFakeData();
}

void CommCfgPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    CommCfgHeaderView *portHeader = qobject_cast<CommCfgHeaderView *>(m_portView->horizontalHeader());
    CommCfgHeaderView *unitHeader = qobject_cast<CommCfgHeaderView *>(m_unitView->horizontalHeader());
    if (portHeader) {
        portHeader->applyColumnPolicy();
    }
    if (unitHeader) {
        unitHeader->applyColumnPolicy();
    }
}

QSize CommCfgPage::sizeHint() const
{
    return QSize(1480, 920);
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
        m_portModelHint->setText(tr("选择端口模板可查看字段说明。"));
        return;
    }
    const int row = m_portModelCombo->itemData(index).toInt();
    if (row < 0 || row >= m_snapshot.portModels.size()) {
        return;
    }
    const PortModelRow &pm = m_snapshot.portModels.at(row);
    m_portModelHint->setText(tr("模板「%1」：类型 %2，规约号 %3。")
                                 .arg(pm.portName)
                                 .arg(pm.portType)
                                 .arg(pm.portProtocolId));
}

} // namespace commcfg
} // namespace arp
