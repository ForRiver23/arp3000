#include "report_design_page.h"

#include "arp/report/report_page.h"
#include "arp/studio/studio_context.h"

#include "report_page_key.h"

#include <QCoreApplication>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

QString trPage(const char *text)
{
    return QCoreApplication::translate("arp::report::ReportDesignPage", text);
}

} // namespace

ReportDesignPage::ReportDesignPage(arp::studio::StudioContext *context, QWidget *parent)
    : ConfigPage(parent)
    , m_context(context)
    , m_page(new ReportPage(ReportPage::Role::Designer, this))
{
    setObjectName(QStringLiteral("page.report"));
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_page);
    m_page->setFrameCommands(true);
    m_page->setDatabase(context->database());
    connect(m_page, &ReportPage::modifiedChanged, this, &ReportDesignPage::modifiedChanged);
    connect(m_page, &ReportPage::titleChanged, this, &ReportDesignPage::titleChanged);
    // 保存、另存为、另存为模板以后导航里的清单跟着变。
    const auto refreshNavigator = [this]() {
        m_context->notifyPagesChanged(QStringLiteral("report"));
    };
    connect(m_page, &ReportPage::reportSaved, this, refreshNavigator);
    connect(m_page, &ReportPage::templateSaved, this, refreshNavigator);
}

bool ReportDesignPage::open(const QString &key, QString *error)
{
    const PageKey parsed = parsePageKey(key);
    if (parsed.kind == PageKind::Unknown) {
        *error = trPage("打不开「%1」：认不出的页。").arg(key);
        return false;
    }
    // 内置模板不在库里，没有接库也能打开来看。
    if (parsed.kind == PageKind::BuiltIn) {
        return m_page->openTemplate(0, static_cast<int>(parsed.id), error);
    }
    if (m_context->database() == nullptr) {
        *error = trPage("没有连接配置库，打不开「%1」。").arg(key);
        return false;
    }
    if (parsed.kind == PageKind::Template) {
        return m_page->openTemplate(parsed.id, 0, error);
    }
    const qint64 id = parsed.id;
    // 打开报表时读出的坐标越界、重号行等写到信息输出，页照样打开。
    QString notes;
    if (!m_page->openReport(id, &notes)) {
        *error = notes;
        return false;
    }
    if (!notes.isEmpty()) {
        m_context->report(arp::studio::MessageLevel::Warning, trPage("报表组态"), notes, key);
    }
    return true;
}

ReportPage *ReportDesignPage::page() const
{
    return m_page;
}

QString ReportDesignPage::pageKey() const
{
    if (!m_page->isTemplate()) {
        return reportPageKey(m_page->document()->meta().REPORTID);
    }
    return m_page->templateId() > 0 ? templatePageKey(m_page->templateId())
                                    : builtInPageKey(m_page->document()->reportType());
}

QString ReportDesignPage::pageTitle() const
{
    return m_page->pageTitle();
}

bool ReportDesignPage::isModified() const
{
    return m_page->isModified();
}

bool ReportDesignPage::save(QString *error)
{
    return m_page->saveReport(error);
}

QUndoStack *ReportDesignPage::undoStack()
{
    return m_page->undoStack();
}

QWidget *ReportDesignPage::propertyWidget()
{
    return m_page->propertyPanel();
}

void ReportDesignPage::setEditable(bool editable)
{
    ConfigPage::setEditable(editable);
    m_page->setEditable(editable);
}

} // namespace report
} // namespace arp
