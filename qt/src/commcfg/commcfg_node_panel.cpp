#include "commcfg_node_panel.h"
#include "commcfg_style.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QSizePolicy>
#include <QSpinBox>
#include <QVBoxLayout>

namespace arp {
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
    m_nodeList->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_nodeList->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_nodeList->setTextElideMode(Qt::ElideRight);
    m_nodeList->setSpacing(0);
    m_nodeList->setUniformItemSizes(true);
    root->addWidget(m_nodeList, 0, Qt::AlignTop);
    setFixedWidth(112);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Maximum);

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
    ui::TextRoles::apply(m_nodeIp1, ui::TextRole::Hint);
    m_nodeIp2 = new QLineEdit(m_formBox);
    m_nodeIp2->setReadOnly(true);
    m_nodeIp2->setMinimumWidth(48);
    ui::TextRoles::apply(m_nodeIp2, ui::TextRole::Hint);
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
    CommCfgStyle::tightenGroup(m_formBox);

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
        const QString name = m_snapshot->nodes.at(i).nodeName;
        QListWidgetItem *item = new QListWidgetItem(name, m_nodeList);
        item->setToolTip(name);
    }
    if (m_nodeList->count() > 0) {
        m_nodeList->setCurrentRow(0);
    }
    const int rows = m_nodeList->count() > 0 ? m_nodeList->count() : 1;
    const int visible = rows < 4 ? rows : 4;
    int rowH = m_nodeList->fontMetrics().height() + 8;
    int widest = 72;
    for (int i = 0; i < m_nodeList->count(); ++i) {
        const int textW = m_nodeList->fontMetrics().boundingRect(m_nodeList->item(i)->text()).width() + 18;
        if (textW > widest) {
            widest = textW;
        }
    }
    if (widest > 128) {
        widest = 128;
    }
    const int height = rowH * visible + 2 * m_nodeList->frameWidth() + 4;
    m_nodeList->setFixedHeight(height);
    setFixedWidth(widest);
    setFixedHeight(height);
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
    m_nodeIp1->setText(tr("未设置"));
    m_nodeIp2->setText(tr("未设置"));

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
    const bool cardFault = node.card1Status == 0 || node.card2Status == 0;
    ui::StatusColors::apply(m_statusHint, cardFault ? ui::StatusTone::Alarm : ui::StatusTone::Normal);
}

} // namespace commcfg
} // namespace arp
