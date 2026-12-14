#ifndef ARP_REPORT_REPORT_DESIGN_PAGE_H
#define ARP_REPORT_REPORT_DESIGN_PAGE_H

#include "arp/studio/config_page.h"
#include "arp/studio/studio_validator.h"

#include <QString>
#include <QVector>

namespace arp {

namespace studio {
class StudioContext;
class StudioStore;
}

namespace report {

class Document;
class Page;

/* 报表或模板的静态配置检查：基本元数据、公式语法/循环引用、信号单元格引用的历史存储登记与测点是否存在。 */
QVector<arp::studio::ValidationIssue> validateReportDocument(
    const Document &document, bool isTemplate, const arp::studio::StudioStore *store,
    const QString &pageKey, const QString &title);

/*
 * 组态工具里的一页报表或模板：编辑态的 Page 挂成 ConfigPage。保存、撤销、重做交给外框，
 * 单元格属性放进外框的属性栏；登录的不是维护角色时只读。存了以后通知导航刷新。
 */
class DesignPage : public arp::studio::ConfigPage {
    Q_OBJECT

public:
    DesignPage(arp::studio::StudioContext *context, QWidget *parent);

    /* 按键打开（见 report_page_key.h）。打不开时返回假。 */
    bool open(const QString &key, QString *error);
    Page *page() const;

    /* 存了以后键会变：内置模板存成库里的模板，另存为以后是新的那份。 */
    QString pageKey() const override;
    QString pageTitle() const override;
    bool isModified() const override;
    bool save(QString *error) override;
    QUndoStack *undoStack() override;
    void focusObject(const QString &objectKey) override;
    void runCheck(arp::studio::StudioContext *context) override;
    void setEditable(bool editable) override;

private:
    arp::studio::StudioContext *m_context;
    Page *m_page;
};

} // namespace report
} // namespace arp

#endif
