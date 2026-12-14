#include "arp/report/register_studio.h"

#include "arp/report/cell.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"
#include "arp/report/page.h"
#include "arp/report/repository.h"
#include "arp/report/source_panel.h"
#include "arp/report/template_store.h"
#include "arp/studio/navigator_section.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_validator.h"
#include "arp/ui/widgets.h"

#include "new_report_dialog.h"
#include "design_page.h"
#include "page_key.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHash>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QPoint>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>

#include <memory>

namespace arp {
namespace report {

namespace {

QString trNav(const char *text)
{
    return QCoreApplication::translate("arp::report::ReportSection", text);
}

QString moduleName()
{
    return trNav("报表组态");
}

/* 新建模板：周期和名称。名称缺省是「周期名 + 模板」。 */
bool askTemplate(QWidget *parent, int *type, QString *name)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(trNav("新建模板"));
    QFormLayout *form = new QFormLayout(&dialog);
    QComboBox *types = new QComboBox(&dialog);
    const int periods[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
    for (int i = 0; i < 3; ++i) {
        types->addItem(reportTypeTitle(periods[i]), periods[i]);
    }
    types->setCurrentIndex(qMax(0, types->findData(*type)));
    QLineEdit *edit = new QLineEdit(trNav("%1模板").arg(types->currentText()), &dialog);
    form->addRow(trNav("周期"), types);
    form->addRow(trNav("模板名称"), edit);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(trNav("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(trNav("取消"));
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(edit, &QLineEdit::textChanged, &dialog, [buttons](const QString &text) {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.trimmed().isEmpty());
    });
    QObject::connect(types, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
                     &dialog,
                     [types, edit]() { edit->setText(trNav("%1模板").arg(types->currentText())); });
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    *type = types->currentData().toInt();
    *name = edit->text().trimmed();
    return true;
}

/*
 * 报表组态的导航树：「模板」下是内置的日报、月报、年报模板和库里的模板，下面按日报、月报、年报列
 * 报表（只在旧表里的标「旧版」）。双击打开编辑页；新建报表、新建模板、另存为模板、删除在右键
 * 菜单里，同原报表工具编辑程序的「文件」菜单。
 */
class ReportTree : public arp::studio::NavigatorTree {
public:
    ReportTree(arp::studio::StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context)
    {
        setObjectName(QStringLiteral("nav.reports"));
        setSearchPlaceholder(trNav("搜索报表或模板"));
        connect(context, &arp::studio::StudioContext::pagesChanged, this,
                [this](const QString &prefix) {
                    if (prefix == QLatin1String("report")) {
                        rebuild();
                    }
                });
        connect(context->store(), &arp::studio::StudioStore::changed, this,
                [this]() { rebuild(); });
        connect(this, &NavigatorTree::contextMenuRequested, this,
                [this](QTreeWidgetItem *item, const QPoint &pos) { showMenu(item, pos); });
        rebuild();
    }

private:
    void rebuild()
    {
        beginRebuild();
        m_types.clear();
        arp::db::Database *db = m_context->database();
        // 没有接库时只有内置模板能打开来看，报表和库里的模板都在库里。
        if (db == nullptr) {
            addModels();
            addNode(nullptr, trNav("没有连接配置库"), QString(), QStringLiteral("report.offline"));
            endRebuild();
            return;
        }
        QString error;
        QList<TemplateSummary> templates;
        QList<ReportSummary> reports;
        if (!TemplateStore(db).list(&templates, &error)
            || !Repository(db).listReports(&reports, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
        }
        QTreeWidgetItem *models = addModels();
        for (int i = 0; i < templates.size(); ++i) {
            addNode(models, templates.at(i).REPORTNAME, templatePageKey(templates.at(i).REPORTID));
            m_types.insert(templatePageKey(templates.at(i).REPORTID),
                           static_cast<int>(templates.at(i).REPORTTYPE));
        }
        models->setExpanded(true);
        // 同原报表工具的树：厂站 → 日报、月报、年报 → 报表。厂站都列出来，好在下面新建。
        QList<ReportSite> siteList;
        const QList<SiteChoice> choices = sites();
        for (int i = 0; i < choices.size(); ++i) {
            ReportSite site;
            site.SITEID = choices.at(i).id;
            site.SITENAME = choices.at(i).name;
            siteList.append(site);
        }
        const QList<ReportSiteGroup> groups = groupReportsBySite(siteList, reports);
        const int periods[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
        for (int g = 0; g < groups.size(); ++g) {
            const qint64 siteId = groups.at(g).SITEID;
            QTreeWidgetItem *site = addNode(nullptr, groups.at(g).SITENAME, QString(),
                                            QStringLiteral("report.site:%1").arg(siteId));
            m_sites.insert(NavigatorTree::nodeKeyOf(site), siteId);
            for (int t = 0; t < 3; ++t) {
                QTreeWidgetItem *group =
                    addNode(site, reportTypeTitle(periods[t]), QString(),
                            QStringLiteral("report.group:%1:%2").arg(siteId).arg(periods[t]));
                m_types.insert(NavigatorTree::nodeKeyOf(group), periods[t]);
                const QList<ReportSummary> &list = groups.at(g).reports;
                for (int i = 0; i < list.size(); ++i) {
                    if (list.at(i).REPORTTYPE != periods[t]) {
                        continue;
                    }
                    const QString name = list.at(i).legacy
                                             ? trNav("%1（旧版）").arg(list.at(i).REPORTNAME)
                                             : list.at(i).REPORTNAME;
                    addNode(group, name, reportPageKey(list.at(i).REPORTID));
                    m_types.insert(reportPageKey(list.at(i).REPORTID), periods[t]);
                }
                group->setExpanded(true);
            }
            site->setExpanded(true);
        }
        endRebuild();
    }

    /* 「模板」和下面的内置模板（日报、月报、年报）。 */
    QTreeWidgetItem *addModels()
    {
        QTreeWidgetItem *models =
            addNode(nullptr, trNav("模板"), QString(), QStringLiteral("report.models"));
        const QList<TemplateSummary> builtIns = TemplateStore::builtIns();
        for (int i = 0; i < builtIns.size(); ++i) {
            const int type = static_cast<int>(builtIns.at(i).REPORTTYPE);
            addNode(models, trNav("%1（内置）").arg(builtIns.at(i).REPORTNAME),
                    builtInPageKey(type));
            m_types.insert(builtInPageKey(type), type);
        }
        models->setExpanded(true);
        return models;
    }

    /* 节点所在的周期：报表、模板、周期分组各自的，别的节点按日报。 */
    int typeOf(QTreeWidgetItem *item) const
    {
        for (QTreeWidgetItem *up = item; up != nullptr; up = up->parent()) {
            const QString key = nodeKeyOf(up);
            if (m_types.contains(key)) {
                return m_types.value(key);
            }
        }
        return kReportTypeDaily;
    }

    /* 节点所在的厂站（新建报表时缺省选它），不在厂站下时是 0。 */
    qint64 siteOf(QTreeWidgetItem *item) const
    {
        for (QTreeWidgetItem *up = item; up != nullptr; up = up->parent()) {
            const QString key = nodeKeyOf(up);
            if (m_sites.contains(key)) {
                return m_sites.value(key);
            }
        }
        return 0;
    }

    void showMenu(QTreeWidgetItem *item, const QPoint &pos)
    {
        const QString page = pageKeyOf(item);
        const PageKey key = parsePageKey(page);
        const qint64 id = key.id;
        const int type = typeOf(item);
        const qint64 siteId = siteOf(item);
        QMenu menu;
        QList<QAction *> edits;
        if (!page.isEmpty()) {
            menu.addAction(trNav("打开"), [this, page]() { m_context->requestOpen(page); });
            menu.addSeparator();
        }
        const qint64 templateId = key.kind == PageKind::Template ? id : 0;
        edits << menu.addAction(trNav("新建报表…"), [this, type, templateId, siteId]() {
            createReport(type, templateId, siteId);
        });
        edits << menu.addAction(trNav("新建模板…"), [this, type]() { createTemplate(type); });
        if (key.kind == PageKind::Report) {
            edits << menu.addAction(trNav("另存为模板…"),
                                    [this, id, item]() { saveAsTemplate(id, item->text(0)); });
            menu.addSeparator();
            edits << menu.addAction(trNav("删除报表"),
                                    [this, id, item]() { removeReport(id, item->text(0)); });
        } else if (key.kind == PageKind::Template) {
            menu.addSeparator();
            edits << menu.addAction(trNav("删除模板"),
                                    [this, id, item]() { removeTemplate(id, item->text(0)); });
        }
        menu.addSeparator();
        menu.addAction(trNav("刷新"), [this]() { rebuild(); });
        for (int i = 0; i < edits.size(); ++i) {
            edits.at(i)->setEnabled(m_context->canEdit() && m_context->database() != nullptr);
        }
        menu.exec(pos);
    }

    QList<SiteChoice> sites() const
    {
        const arp::studio::StudioStore *store = m_context->store();
        QList<SiteChoice> out;
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGSITE")); ++r) {
            SiteChoice site;
            site.id =
                store->cell(QStringLiteral("CFGSITE"), r, QStringLiteral("SITEID")).toLongLong();
            site.name =
                store->cell(QStringLiteral("CFGSITE"), r, QStringLiteral("SITENAME")).trimmed();
            out.append(site);
        }
        return out;
    }

    /* 同原工具：按模板生成以后马上存进库，再打开来改。 */
    void createReport(int type, qint64 templateId, qint64 siteId)
    {
        arp::db::Database *db = m_context->database();
        QList<TemplateSummary> templates;
        QString error;
        if (!TemplateStore(db).list(&templates, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        NewReportDialog dialog(sites(), templates, type, templateId, siteId, this);
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
        Document layout;
        if (!TemplateStore(db).load(dialog.templateId(), dialog.reportType(), &layout,
                                          &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        Document report =
            TemplateStore::createReport(layout, dialog.reportName(), dialog.siteId());
        if (!Repository(db).saveReport(&report, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                          trNav("已新建报表「%1」").arg(report.meta().REPORTNAME),
                          reportPageKey(report.meta().REPORTID));
        m_context->notifyPagesChanged(QStringLiteral("report"));
        m_context->requestOpen(reportPageKey(report.meta().REPORTID));
    }

    void createTemplate(int type)
    {
        QString name;
        if (!askTemplate(this, &type, &name)) {
            return;
        }
        qint64 id = 0;
        QString error;
        if (!TemplateStore(m_context->database())
                 .save(TemplateStore::builtInLayout(type, name), &id, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        m_context->notifyPagesChanged(QStringLiteral("report"));
        m_context->requestOpen(templatePageKey(id));
    }

    void saveAsTemplate(qint64 reportId, const QString &reportName)
    {
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, trNav("另存为模板"), trNav("模板的名称（信号关联不带进模板）："),
            QLineEdit::Normal, trNav("%1模板").arg(reportName), &ok);
        if (!ok) {
            return;
        }
        arp::db::Database *db = m_context->database();
        Document report;
        qint64 id = 0;
        QString error;
        if (!Repository(db).loadReport(reportId, &report, &error)
            || !TemplateStore(db).save(
                TemplateStore::templateOf(report, name.trimmed()), &id, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error,
                              reportPageKey(reportId));
            return;
        }
        m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                          trNav("已把「%1」存成模板「%2」").arg(reportName, name.trimmed()),
                          templatePageKey(id));
        m_context->notifyPagesChanged(QStringLiteral("report"));
    }

    /* 删报表前先关它的页（有未保存修改照常问），免得删了以后再保存又写回去。 */
    void removeReport(qint64 reportId, const QString &name)
    {
        if (!arp::ui::Notice::confirmAction(
                this, trNav("删除报表"),
                trNav("删除报表「%1」？它的单元格、时间单元格和版面一起删掉，"
                      "不能恢复。")
                    .arg(name),
                trNav("删除"))
            || !m_context->closePages(QStringList() << reportPageKey(reportId))) {
            return;
        }
        QString error;
        if (!Repository(m_context->database()).deleteReport(reportId, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        m_context->notifyPagesChanged(QStringLiteral("report"));
    }

    void removeTemplate(qint64 templateId, const QString &name)
    {
        if (!arp::ui::Notice::confirmAction(
                this, trNav("删除模板"),
                trNav("删除模板「%1」？用它建好的报表不受影响。").arg(name), trNav("删除"))
            || !m_context->closePages(QStringList() << templatePageKey(templateId))) {
            return;
        }
        QString error;
        if (!TemplateStore(m_context->database()).remove(templateId, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        m_context->notifyPagesChanged(QStringLiteral("report"));
    }

    arp::studio::StudioContext *m_context;
    QHash<QString, int> m_types; // 节点键 → 周期（REPORTTYPE）
    QHash<QString, qint64> m_sites; // 厂站节点键 → CFGSITE.SITEID
};

/* 「数据」页签：时间项和历史存储信号，拖到报表编辑页网格的列上关联（用户 2026-11-30「报表组态改为
 * 列拖动关联时间与信号点」）。登记跟着配置库刷新。 */
SourcePanel *sourcePanel(arp::studio::StudioContext *context, QWidget *parent)
{
    SourcePanel *panel = new SourcePanel(parent);
    const auto reload = [context, panel]() {
        QString error;
        if (!panel->loadRegistrations(context->database(), &error) && !error.isEmpty()) {
            context->report(arp::studio::MessageLevel::Warning, moduleName(),
                            trNav("读历史存储登记没有成功：%1").arg(error));
        }
    };
    QObject::connect(context->store(), &arp::studio::StudioStore::changed, panel, reload);
    reload();
    return panel;
}

/* 报表组态分区：「报表」页签是报表与模板的导航树，「数据」页签是拖放用的时间项与信号（仿图形组态的
 * 「图形 | 信号 | 设备 | 模板」），网格占满编辑页，不另开侧栏。 */
class ReportSection : public arp::studio::NavigatorSection {
public:
    QString title() const override { return moduleName(); }

    QWidget *createWidget(arp::studio::StudioContext *context, QWidget *parent) override
    {
        QTabWidget *tabs = new QTabWidget(parent);
        tabs->setObjectName(QStringLiteral("nav.reportTabs"));
        tabs->setDocumentMode(true);
        tabs->addTab(new ReportTree(context, tabs), trNav("报表"));
        tabs->addTab(sourcePanel(context, tabs), trNav("数据"));
        return tabs;
    }

    QString selectedPageKey(QWidget *widget) const override
    {
        arp::studio::NavigatorTree *tree =
            widget == nullptr ? nullptr : widget->findChild<arp::studio::NavigatorTree *>();
        return tree == nullptr ? QString() : tree->selectedPageKey();
    }
};

arp::studio::ConfigPage *createDesignPage(const QString &key, arp::studio::StudioContext *context,
                                          QWidget *parent)
{
    std::unique_ptr<DesignPage> page(new DesignPage(context, parent));
    QString error;
    if (!page->open(key, &error)) {
        context->report(arp::studio::MessageLevel::Error, moduleName(), error, key);
        return nullptr;
    }
    return page.release();
}

} // namespace

/* 报表组态排在图形组态后面：报表同画面一样是运行界面上看的东西。 */
void registerStudio(arp::studio::StudioRegistry *registry)
{
    registry->addSection(arp::studio::SectionOrder::kGraphics + 50, new ReportSection);
    registry->addPageFactory(QStringLiteral("report"), createDesignPage);
    registry->addFullCheck(
        arp::studio::SectionOrder::kGraphics + 50, [](arp::studio::StudioContext *context) {
            if (context == nullptr) {
                return;
            }
            const arp::studio::StudioStore *store = context->checkStore();
            QVector<arp::studio::ValidationIssue> issues;

            arp::db::Database *db = context->database();
            if (db != nullptr) {
                Repository repo(db);
                QList<ReportSummary> reports;
                QString listErr;
                if (!repo.listReports(&reports, &listErr)) {
                    arp::studio::ValidationIssue errIt;
                    errIt.level = arp::studio::MessageLevel::Error;
                    errIt.ruleId = QStringLiteral("RPT.LOAD");
                    errIt.module = moduleName();
                    errIt.text = trNav("读取报表目录失败：%1").arg(listErr);
                    issues.append(errIt);
                } else {
                    for (int i = 0; i < reports.size(); ++i) {
                        const ReportSummary &sum = reports.at(i);
                        const QString key = reportPageKey(sum.REPORTID);
                        DesignPage *openPage =
                            qobject_cast<DesignPage *>(context->findOpenPage(key));
                        if (openPage != nullptr && openPage->page() != nullptr &&
                            openPage->page()->document() != nullptr) {
                            issues += validateReportDocument(
                                *openPage->page()->document(), false, store, key,
                                openPage->pageTitle());
                            continue;
                        }
                        Document doc;
                        QString loadErr;
                        QStringList warnings;
                        if (!repo.loadReport(sum.REPORTID, &doc, &loadErr, &warnings)) {
                            arp::studio::ValidationIssue errIt;
                            errIt.level = arp::studio::MessageLevel::Error;
                            errIt.ruleId = QStringLiteral("RPT.LOAD");
                            errIt.module = moduleName();
                            errIt.text = trNav("报表「%1」读取失败：%2")
                                             .arg(sum.REPORTNAME, loadErr);
                            errIt.pageKey = key;
                            issues.append(errIt);
                            continue;
                        }
                        for (int w = 0; w < warnings.size(); ++w) {
                            arp::studio::ValidationIssue warnIt;
                            warnIt.level = arp::studio::MessageLevel::Warning;
                            warnIt.ruleId = QStringLiteral("RPT.LAYOUT");
                            warnIt.module = moduleName();
                            warnIt.text = trNav("报表「%1」：%2")
                                              .arg(sum.REPORTNAME, warnings.at(w));
                            warnIt.pageKey = key;
                            issues.append(warnIt);
                        }
                        issues += validateReportDocument(doc, false, store, key, sum.REPORTNAME);
                    }
                }

                TemplateStore tplStore(db);
                QList<TemplateSummary> tpls;
                if (tplStore.list(&tpls, nullptr)) {
                    for (int i = 0; i < tpls.size(); ++i) {
                        const TemplateSummary &tpl = tpls.at(i);
                        const QString key = templatePageKey(tpl.REPORTID);
                        DesignPage *openPage =
                            qobject_cast<DesignPage *>(context->findOpenPage(key));
                        if (openPage != nullptr && openPage->page() != nullptr &&
                            openPage->page()->document() != nullptr) {
                            issues += validateReportDocument(
                                *openPage->page()->document(), true, store, key,
                                openPage->pageTitle());
                            continue;
                        }
                        Document doc;
                        QString loadErr;
                        if (tplStore.load(tpl.REPORTID, static_cast<int>(tpl.REPORTTYPE), &doc,
                                          &loadErr)) {
                            issues += validateReportDocument(doc, true, store, key, tpl.REPORTNAME);
                        }
                    }
                }
            } else {
                const int periods[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
                for (int i = 0; i < 3; ++i) {
                    const QString key = builtInPageKey(periods[i]);
                    DesignPage *openPage = qobject_cast<DesignPage *>(context->findOpenPage(key));
                    if (openPage != nullptr && openPage->page() != nullptr &&
                        openPage->page()->document() != nullptr) {
                        issues += validateReportDocument(*openPage->page()->document(), true, store,
                                                         key, openPage->pageTitle());
                    }
                }
            }

            arp::studio::reportValidationIssues(context, moduleName(), issues,
                                                trNav("报表配置校验通过，未发现问题"));
        });
}

} // namespace report
} // namespace arp
