#include "design_page.h"

#include "arp/report/page.h"
#include "arp/studio/studio_context.h"

#include "page_key.h"

#include <QCoreApplication>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

QString trPage(const char *text)
{
    return QCoreApplication::translate("arp::report::DesignPage", text);
}

} // namespace

DesignPage::DesignPage(arp::studio::StudioContext *context, QWidget *parent)
    : ConfigPage(parent)
    , m_context(context)
    , m_page(new Page(Page::Role::Designer, this))
{
    setObjectName(QStringLiteral("page.report"));
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_page);
    m_page->setFrameCommands(true);
    m_page->setDatabase(context->database());
    connect(m_page, &Page::modifiedChanged, this, &DesignPage::modifiedChanged);
    connect(m_page, &Page::titleChanged, this, &DesignPage::titleChanged);
    // 保存、另存为、另存为模板以后导航里的清单跟着变。
    const auto refreshNavigator = [this]() {
        m_context->notifyPagesChanged(QStringLiteral("report"));
    };
    connect(m_page, &Page::reportSaved, this, refreshNavigator);
    connect(m_page, &Page::templateSaved, this, refreshNavigator);
}

bool DesignPage::open(const QString &key, QString *error)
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

Page *DesignPage::page() const
{
    return m_page;
}

QString DesignPage::pageKey() const
{
    if (!m_page->isTemplate()) {
        return reportPageKey(m_page->document()->meta().REPORTID);
    }
    return m_page->templateId() > 0 ? templatePageKey(m_page->templateId())
                                    : builtInPageKey(m_page->document()->reportType());
}

QString DesignPage::pageTitle() const
{
    return m_page->pageTitle();
}

bool DesignPage::isModified() const
{
    return m_page->isModified();
}

bool DesignPage::save(QString *error)
{
    return m_page->saveReport(error);
}

QUndoStack *DesignPage::undoStack()
{
    return m_page->undoStack();
}

void DesignPage::setEditable(bool editable)
{
    ConfigPage::setEditable(editable);
    m_page->setEditable(editable);
}

} // namespace report
} // namespace arp
