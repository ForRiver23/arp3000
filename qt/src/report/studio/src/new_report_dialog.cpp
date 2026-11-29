#include "new_report_dialog.h"

#include "arp/report/report_cell.h"
#include "arp/report/report_constants.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>

namespace arp {
namespace report {

NewReportDialog::NewReportDialog(const QList<SiteChoice> &sites,
                                 const QList<ReportTemplateSummary> &templates, int reportType,
                                 qint64 templateId, qint64 siteId, QWidget *parent)
    : QDialog(parent)
    , m_templates(templates)
    , m_site(new QComboBox(this))
    , m_type(new QComboBox(this))
    , m_template(new QComboBox(this))
    , m_name(new QLineEdit(this))
    , m_ok(nullptr)
    , m_nameEdited(false)
{
    setObjectName(QStringLiteral("report.newDialog"));
    setWindowTitle(tr("新建报表"));
    m_site->setObjectName(QStringLiteral("report.newSite"));
    m_type->setObjectName(QStringLiteral("report.newType"));
    m_template->setObjectName(QStringLiteral("report.newTemplate"));
    m_name->setObjectName(QStringLiteral("report.newName"));
    for (int i = 0; i < sites.size(); ++i) {
        m_site->addItem(sites.at(i).name, sites.at(i).id);
    }
    if (sites.isEmpty()) {
        m_site->addItem(tr("不分厂站"), 0);
    }
    m_site->setCurrentIndex(qMax(0, m_site->findData(siteId)));
    // 同原工具的新建窗：日报、月报、年报、日报(时刻)（15 分钟一行，存成日报）。
    const int types[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly,
                         kReportTypeDailyLegacy20};
    for (int i = 0; i < 4; ++i) {
        m_type->addItem(reportTypeTitle(types[i]), types[i]);
    }
    const int initial =
        reportType == kReportTypeDailyLegacy20 ? reportType : normalizeReportType(reportType);
    m_type->setCurrentIndex(qMax(0, m_type->findData(initial)));
    QFormLayout *form = new QFormLayout(this);
    form->addRow(tr("所属厂站"), m_site);
    form->addRow(tr("报表类型"), m_type);
    form->addRow(tr("模板"), m_template);
    form->addRow(tr("报表名称"), m_name);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setText(tr("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    form->addRow(buttons);
    onTypeChanged();
    m_template->setCurrentIndex(qMax(0, m_template->findData(templateId)));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_type, SIGNAL(currentIndexChanged(int)), this, SLOT(onTypeChanged()));
    connect(m_site, SIGNAL(currentIndexChanged(int)), this, SLOT(onSiteChanged()));
    connect(m_name, &QLineEdit::textEdited, this, &NewReportDialog::onNameEdited);
}

qint64 NewReportDialog::siteId() const
{
    return m_site->currentData().toLongLong();
}

int NewReportDialog::reportType() const
{
    return m_type->currentData().toInt();
}

qint64 NewReportDialog::templateId() const
{
    return m_template->currentData().toLongLong();
}

QString NewReportDialog::reportName() const
{
    return m_name->text().trimmed();
}

/* 换类型：模板只列这个周期的（内置的在前），名称跟着换。 */
void NewReportDialog::onTypeChanged()
{
    const int type = reportType();
    m_template->clear();
    m_template->addItem(tr("%1（内置）").arg(reportTypeTitle(type)), qint64(0));
    for (int i = 0; i < m_templates.size(); ++i) {
        if (m_templates.at(i).REPORTTYPE == type) {
            m_template->addItem(m_templates.at(i).REPORTNAME, m_templates.at(i).REPORTID);
        }
    }
    suggestName();
}

void NewReportDialog::onSiteChanged()
{
    suggestName();
}

void NewReportDialog::onNameEdited()
{
    m_nameEdited = true;
    m_ok->setEnabled(!reportName().isEmpty());
}

/* 名称缺省是厂站名加类型（「不分厂站」时只写类型），自己改过以后不再跟着变。 */
void NewReportDialog::suggestName()
{
    if (!m_nameEdited) {
        const QString site = siteId() > 0 ? m_site->currentText() : QString();
        m_name->setText(site + reportTypeTitle(reportType()));
    }
    m_ok->setEnabled(!reportName().isEmpty());
}

} // namespace report
} // namespace arp
