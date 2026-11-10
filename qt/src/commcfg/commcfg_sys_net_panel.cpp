#include "commcfg_sys_net_panel.h"
#include "commcfg_style.h"

#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

namespace arp {
namespace commcfg {

CommCfgSysNetPanel::CommCfgSysNetPanel(QWidget *parent)
    : QWidget(parent),
      m_snapshot(0),
      m_netMode(0),
      m_aNetYxId(0),
      m_bNetYxId(0),
      m_abHint(0)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(0);
    root->setContentsMargins(0, 0, 0, 0);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    QGroupBox *box = new QGroupBox(tr("系统网络"), this);
    box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    QGridLayout *grid = new QGridLayout(box);
    CommCfgStyle::polish(grid);

    grid->addWidget(new QLabel(tr("网络模式"), box), 0, 0);
    m_netMode = new QSpinBox(box);
    m_netMode->setRange(0, 9);
    m_netMode->setMaximumWidth(64);
    grid->addWidget(m_netMode, 0, 1);

    grid->addWidget(new QLabel(tr("A网遥信"), box), 0, 2);
    m_aNetYxId = new QSpinBox(box);
    m_aNetYxId->setRange(0, 2147483647);
    m_aNetYxId->setMaximumWidth(96);
    grid->addWidget(m_aNetYxId, 0, 3);

    grid->addWidget(new QLabel(tr("B网遥信"), box), 0, 4);
    m_bNetYxId = new QSpinBox(box);
    m_bNetYxId->setRange(0, 2147483647);
    m_bNetYxId->setMaximumWidth(96);
    grid->addWidget(m_bNetYxId, 0, 5);

    m_abHint = new QLabel(box);
    m_abHint->setWordWrap(false);
    m_abHint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    grid->addWidget(m_abHint, 0, 6);
    grid->setColumnStretch(6, 1);

    CommCfgStyle::tightenGroup(box);
    root->addWidget(box);

    connect(m_netMode, SIGNAL(valueChanged(int)), this, SLOT(onFieldEdited()));
    connect(m_aNetYxId, SIGNAL(valueChanged(int)), this, SLOT(onFieldEdited()));
    connect(m_bNetYxId, SIGNAL(valueChanged(int)), this, SLOT(onFieldEdited()));
}

void CommCfgSysNetPanel::bindSnapshot(CommCfgSnapshot *snapshot)
{
    m_snapshot = snapshot;
    refresh();
}

void CommCfgSysNetPanel::refresh()
{
    if (!m_snapshot) {
        return;
    }
    m_netMode->blockSignals(true);
    m_aNetYxId->blockSignals(true);
    m_bNetYxId->blockSignals(true);

    m_netMode->setValue(m_snapshot->sysInfo.netMode);
    m_aNetYxId->setValue(m_snapshot->sysInfo.aNetYxId);
    m_bNetYxId->setValue(m_snapshot->sysInfo.bNetYxId);

    m_netMode->blockSignals(false);
    m_aNetYxId->blockSignals(false);
    m_bNetYxId->blockSignals(false);

    updateHint();
}

void CommCfgSysNetPanel::onFieldEdited()
{
    if (!m_snapshot) {
        return;
    }
    m_snapshot->sysInfo.netMode = m_netMode->value();
    m_snapshot->sysInfo.aNetYxId = m_aNetYxId->value();
    m_snapshot->sysInfo.bNetYxId = m_bNetYxId->value();
    updateHint();
}

void CommCfgSysNetPanel::updateHint()
{
    if (!m_snapshot) {
        m_abHint->clear();
        return;
    }
    m_abHint->setText(tr("A/B 网状态遥信：A网 %1，B网 %2")
                          .arg(m_snapshot->sysInfo.aNetYxId)
                          .arg(m_snapshot->sysInfo.bNetYxId));
}

} // namespace commcfg
} // namespace arp
