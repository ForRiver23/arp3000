#include "commcfg_node_panel.h"
#include "commcfg_style.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSizePolicy>
#include <QSpinBox>
#include <QVBoxLayout>

namespace commcfg {

CommCfgNodePanel::CommCfgNodePanel(QWidget *parent)
    : QWidget(parent),
      m_snapshot(0),
      m_nodeList(0),
      m_formBox(0),
      m_nodeName(0),
      m_nodeIp1(0),
      m_nodeIp2(0),
      m_bDoubleNet(0),
      m_card1Status(0),
      m_card2Status(0),
      m_statusHint(0),
      m_currentRow(-1)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(0);
    root->setContentsMargins(0, 0, 0, 0);

    m_nodeList = new QListWidget(this);
    m_nodeList->setMinimumWidth(72);
    m_nodeList->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    root->addWidget(m_nodeList, 1);
    setMinimumWidth(72);
    setMaximumWidth(120);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

    m_formBox = new QGroupBox(tr("节点双网"), this);
    m_formBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    QGridLayout *form = new QGridLayout(m_formBox);
    CommCfgStyle::polish(form);

    m_nodeName = new QLineEdit(m_formBox);
    m_nodeName->setReadOnly(true);
    m_nodeName->setMinimumWidth(48);
    m_nodeIp1 = new QLineEdit(m_formBox);
    m_nodeIp1->setReadOnly(true);
    m_nodeIp1->setMinimumWidth(48);
    m_nodeIp1->setProperty("role", QLatin1String("address"));
    m_nodeIp2 = new QLineEdit(m_formBox);
    m_nodeIp2->setReadOnly(true);
    m_nodeIp2->setMinimumWidth(48);
    m_nodeIp2->setProperty("role", QLatin1String("address"));
    m_bDoubleNet = new QCheckBox(tr("双网"), m_formBox);
    m_card1Status = new QSpinBox(m_formBox);
    m_card1Status->setRange(0, 1);
    m_card1Status->setMaximumWidth(52);
    m_card2Status = new QSpinBox(m_formBox);
    m_card2Status->setRange(0, 1);
    m_card2Status->setMaximumWidth(52);

    form->addWidget(new QLabel(tr("节点名"), m_formBox), 0, 0);
    form->addWidget(m_nodeName, 0, 1);
    form->addWidget(new QLabel(tr("A网地址"), m_formBox), 0, 2);
    form->addWidget(m_nodeIp1, 0, 3);
    form->addWidget(new QLabel(tr("B网地址"), m_formBox), 0, 4);
    form->addWidget(m_nodeIp2, 0, 5);
    form->addWidget(m_bDoubleNet, 0, 6);
    form->addWidget(new QLabel(tr("A网卡"), m_formBox), 1, 0);
    form->addWidget(m_card1Status, 1, 1);
    form->addWidget(new QLabel(tr("B网卡"), m_formBox), 1, 2);
    form->addWidget(m_card2Status, 1, 3);

    m_statusHint = new QLabel(m_formBox);
    m_statusHint->setWordWrap(false);
    m_statusHint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    form->addWidget(m_statusHint, 1, 4, 1, 3);
    form->setColumnStretch(1, 1);
    form->setColumnStretch(3, 1);
    form->setColumnStretch(5, 1);

    connect(m_nodeList, SIGNAL(currentRowChanged(int)), this, SLOT(onNodeSelectionChanged()));
    connect(m_bDoubleNet, SIGNAL(toggled(bool)), this, SLOT(onNodeFieldEdited()));
    connect(m_card1Status, SIGNAL(valueChanged(int)), this, SLOT(onNodeFieldEdited()));
    connect(m_card2Status, SIGNAL(valueChanged(int)), this, SLOT(onNodeFieldEdited()));
}

QWidget *CommCfgNodePanel::formWidget() const
{
    return m_formBox;
}

void CommCfgNodePanel::bindSnapshot(CommCfgSnapshot *snapshot)
{
    m_snapshot = snapshot;
    m_nodeList->clear();
    m_currentRow = -1;
    if (!m_snapshot) {
        return;
    }
    for (int i = 0; i < m_snapshot->nodes.size(); ++i) {
        m_nodeList->addItem(m_snapshot->nodes.at(i).nodeName);
    }
    if (m_nodeList->count() > 0) {
        m_nodeList->setCurrentRow(0);
    }
}

void CommCfgNodePanel::onNodeSelectionChanged()
{
    loadNode(m_nodeList->currentRow());
}

void CommCfgNodePanel::loadNode(int row)
{
    m_currentRow = row;
    if (!m_snapshot || row < 0 || row >= m_snapshot->nodes.size()) {
        m_nodeName->clear();
        m_nodeIp1->clear();
        m_nodeIp2->clear();
        m_statusHint->clear();
        return;
    }

    const RtNodeInfoRow &node = m_snapshot->nodes.at(row);

    m_nodeName->setText(node.nodeName);
    m_nodeIp1->setText(tr("占位"));
    m_nodeIp2->setText(tr("占位"));

    m_bDoubleNet->blockSignals(true);
    m_card1Status->blockSignals(true);
    m_card2Status->blockSignals(true);

    m_bDoubleNet->setChecked(node.bDoubleNet != 0);
    m_card1Status->setValue(node.card1Status);
    m_card2Status->setValue(node.card2Status);

    m_bDoubleNet->blockSignals(false);
    m_card1Status->blockSignals(false);
    m_card2Status->blockSignals(false);

    updateStatusHint();
}

void CommCfgNodePanel::onNodeFieldEdited()
{
    if (!m_snapshot || m_currentRow < 0 || m_currentRow >= m_snapshot->nodes.size()) {
        return;
    }
    RtNodeInfoRow &node = m_snapshot->nodes[m_currentRow];
    node.bDoubleNet = m_bDoubleNet->isChecked() ? 1 : 0;
    node.card1Status = m_card1Status->value();
    node.card2Status = m_card2Status->value();
    updateStatusHint();
}

void CommCfgNodePanel::updateStatusHint()
{
    if (!m_snapshot || m_currentRow < 0) {
        m_statusHint->clear();
        return;
    }
    const RtNodeInfoRow &node = m_snapshot->nodes.at(m_currentRow);
    const QString card1 = node.card1Status != 0 ? tr("正常") : tr("异常");
    const QString card2 = node.card2Status != 0 ? tr("正常") : tr("异常");
    const QString net = node.bDoubleNet != 0 ? tr("双网启用") : tr("单网");
    m_statusHint->setText(tr("网卡状态：A网卡 %1，B网卡 %2；%3")
                              .arg(card1)
                              .arg(card2)
                              .arg(net));
    CommCfgTone tone = CommCfgToneNormal;
    if (node.card1Status == 0 || node.card2Status == 0) {
        tone = CommCfgToneAlarm;
    }
    CommCfgStyle::applyTone(m_statusHint, tone);
}

} // namespace commcfg
