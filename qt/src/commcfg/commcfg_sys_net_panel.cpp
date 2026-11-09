#include "commcfg_sys_net_panel.h"
#include "commcfg_style.h"

#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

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
    CommCfgStyle::polish(root);
    QGroupBox *box = new QGroupBox(tr("系统网络 (SYSINFOTABLE)"), this);
    QGridLayout *grid = new QGridLayout(box);

    grid->addWidget(new QLabel(tr("NETMODE"), box), 0, 0);
    m_netMode = new QSpinBox(box);
    m_netMode->setRange(0, 9);
    grid->addWidget(m_netMode, 0, 1);

    grid->addWidget(new QLabel(tr("ANETYXID"), box), 0, 2);
    m_aNetYxId = new QSpinBox(box);
    m_aNetYxId->setRange(0, 2147483647);
    grid->addWidget(m_aNetYxId, 0, 3);

    grid->addWidget(new QLabel(tr("BNETYXID"), box), 0, 4);
    m_bNetYxId = new QSpinBox(box);
    m_bNetYxId->setRange(0, 2147483647);
    grid->addWidget(m_bNetYxId, 0, 5);

    m_abHint = new QLabel(box);
    m_abHint->setWordWrap(true);
    grid->addWidget(m_abHint, 1, 0, 1, 6);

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
    m_abHint->setText(tr("A/B 网状态遥信：ANETYXID=%1，BNETYXID=%2")
                          .arg(m_snapshot->sysInfo.aNetYxId)
                          .arg(m_snapshot->sysInfo.bNetYxId));
}

} // namespace commcfg
