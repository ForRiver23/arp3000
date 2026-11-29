#ifndef ARP_REPORT_REPORT_DESIGN_PAGE_H
#define ARP_REPORT_REPORT_DESIGN_PAGE_H

#include "arp/studio/config_page.h"

#include <QString>

namespace arp {

namespace studio {
class StudioContext;
}

namespace report {

class ReportPage;

/*
 * 组态工具里的一页报表或模板：编辑态的 ReportPage 挂成 ConfigPage。保存、撤销、重做交给外框，
 * 单元格属性放进外框的属性栏；登录的不是维护角色时只读。存了以后通知导航刷新。
 */
class ReportDesignPage : public arp::studio::ConfigPage {
    Q_OBJECT

public:
    ReportDesignPage(arp::studio::StudioContext *context, QWidget *parent);

    /* 按键打开（见 report_page_key.h）。打不开时返回假。 */
    bool open(const QString &key, QString *error);
    ReportPage *page() const;

    /* 存了以后键会变：内置模板存成库里的模板，另存为以后是新的那份。 */
    QString pageKey() const override;
    QString pageTitle() const override;
    bool isModified() const override;
    bool save(QString *error) override;
    QUndoStack *undoStack() override;
    QWidget *propertyWidget() override;
    void setEditable(bool editable) override;

private:
    arp::studio::StudioContext *m_context;
    ReportPage *m_page;
};

} // namespace report
} // namespace arp

#endif
