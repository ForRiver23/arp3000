#ifndef ARP_REPORT_NEW_REPORT_DIALOG_H
#define ARP_REPORT_NEW_REPORT_DIALOG_H

#include "arp/report/report_template.h"

#include <QDialog>
#include <QList>
#include <QString>
#include <QtGlobal>

class QComboBox;
class QLineEdit;
class QPushButton;

namespace arp {
namespace report {

/* 选厂站用的一项：CFGSITE.SITEID 和 SITENAME。 */
struct SiteChoice {
    qint64 id = 0;
    QString name;
};

/*
 * 新建报表（同原报表工具的「新建报表」对话框）：所属厂站、报表类型、模板、报表名称。名称缺省是
 * 厂站名加类型，换厂站、类型时跟着变，自己改过以后不再跟。模板按类型列：内置的在前，库里的在后。
 */
class NewReportDialog : public QDialog {
    Q_OBJECT

public:
    /* sites 为空时只有一项「不分厂站」。templateId 为 0 时选内置模板，siteId 是缺省选的厂站。 */
    NewReportDialog(const QList<SiteChoice> &sites, const QList<ReportTemplateSummary> &templates,
                    int reportType, qint64 templateId, qint64 siteId, QWidget *parent = nullptr);

    qint64 siteId() const;
    int reportType() const;
    /* 选的模板：REPORTMODEL.REPORTID，内置的为 0。 */
    qint64 templateId() const;
    QString reportName() const;

private slots:
    void onTypeChanged();
    void onSiteChanged();
    void onNameEdited();

private:
    void suggestName();

    QList<ReportTemplateSummary> m_templates;
    QComboBox *m_site;
    QComboBox *m_type;
    QComboBox *m_template;
    QLineEdit *m_name;
    QPushButton *m_ok;
    bool m_nameEdited;
};

} // namespace report
} // namespace arp

#endif
