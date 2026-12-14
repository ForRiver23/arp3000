#include "design_page.h"

#include "arp/report/cell.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"
#include "arp/report/formula_sheet.h"
#include "arp/report/page.h"
#include "arp/report/repository.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"

#include "page_key.h"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QHash>
#include <QItemSelectionModel>
#include <QSet>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

QString trPage(const char *text)
{
    return QCoreApplication::translate("arp::report::DesignPage", text);
}

bool parseCellCoord(const QString &raw, int *outRow, int *outCol)
{
    QString key = raw.trimmed();
    if (key.startsWith(QLatin1String("cell:"), Qt::CaseInsensitive)) {
        key = key.mid(5).trimmed();
    }
    int pos = 0;
    int col = 0;
    while (pos < key.size() && key.at(pos).isLetter()) {
        const QChar ch = key.at(pos).toUpper();
        if (ch < QLatin1Char('A') || ch > QLatin1Char('Z')) {
            return false;
        }
        col = col * 26 + (ch.unicode() - QLatin1Char('A').unicode() + 1);
        ++pos;
    }
    if (pos == 0 || pos >= key.size()) {
        return false;
    }
    bool ok = false;
    const int row1 = key.mid(pos).toInt(&ok);
    if (!ok || row1 <= 0 || col <= 0) {
        return false;
    }
    if (outRow != nullptr) {
        *outRow = row1 - 1;
    }
    if (outCol != nullptr) {
        *outCol = col - 1;
    }
    return true;
}

} // namespace

QVector<arp::studio::ValidationIssue> validateReportDocument(
    const Document &document, bool isTemplate, const arp::studio::StudioStore *store,
    const QString &pageKey, const QString &title)
{
    using arp::studio::MessageLevel;
    using arp::studio::ValidationIssue;
    QVector<ValidationIssue> issues;
    const QString mod = trPage("报表组态");
    const QString caption = title.trimmed().isEmpty() ? document.meta().REPORTNAME : title;

    const QStringList metaProblems = Repository::validate(document);
    for (int i = 0; i < metaProblems.size(); ++i) {
        ValidationIssue it;
        it.level = MessageLevel::Error;
        it.ruleId = QStringLiteral("RPT.META");
        it.module = mod;
        it.text = trPage("%1：%2").arg(caption, metaProblems.at(i));
        it.pageKey = pageKey;
        issues.append(it);
    }

    QSet<qint64> ycIds;
    QSet<qint64> ymIds;
    QHash<qint64, QPair<qint64, qint64> > htLinks; // HTDAYSTORE.ID -> (SIGNALTYPE, SIGNALID)
    if (store != nullptr) {
        for (int r = 0; r < store->rowCount(QStringLiteral("RTANALOG")); ++r) {
            ycIds.insert(store->primaryKeyOf(QStringLiteral("RTANALOG"), r).toLongLong());
        }
        for (int r = 0; r < store->rowCount(QStringLiteral("RTPOWER")); ++r) {
            ymIds.insert(store->primaryKeyOf(QStringLiteral("RTPOWER"), r).toLongLong());
        }
        const QString hTable = QStringLiteral("HTDAYSTORE");
        for (int r = 0; r < store->rowCount(hTable); ++r) {
            const qint64 id = store->primaryKeyOf(hTable, r).toLongLong();
            const qint64 sigType = store->cell(hTable, r, QStringLiteral("SIGNALTYPE")).toLongLong();
            const qint64 sigId = store->cell(hTable, r, QStringLiteral("SIGNALID")).toLongLong();
            if (id > 0) {
                htLinks.insert(id, qMakePair(sigType, sigId));
            }
        }
    }

    // 用带虚拟信号数值的副本对全部公式单元格做一次静态求值，捕获语法错误、#REF! 与循环引用。
    Document probe = document;
    for (int r = 0; r < probe.rowCount(); ++r) {
        for (int c = 0; c < probe.colCount(); ++c) {
            Cell &cell = probe.cellAt(r, c);
            if (cell.cellType == kCellTypeSignal) {
                cell.hasRunValue = true;
                cell.runValue = 1.0;
            }
        }
    }
    FormulaSheet sheet(&probe);
    sheet.evaluateAll();

    for (int r = 0; r < probe.rowCount(); ++r) {
        for (int c = 0; c < probe.colCount(); ++c) {
            const Cell &cell = probe.cellAt(r, c);
            const QString coord = cell.cellKey();
            if (cell.cellType == kCellTypeFormula) {
                if (cell.formula.contains(QStringLiteral("#REF!"), Qt::CaseInsensitive)) {
                    ValidationIssue it;
                    it.level = MessageLevel::Error;
                    it.ruleId = QStringLiteral("RPT.FORMULA");
                    it.module = mod;
                    it.text = trPage("%1：单元格 %2 公式包含失效引用 #REF!（%3）")
                                  .arg(caption, coord, cell.formula);
                    it.pageKey = pageKey;
                    it.objectKey = coord;
                    issues.append(it);
                } else if (cell.hasError) {
                    ValidationIssue it;
                    it.level = MessageLevel::Error;
                    it.ruleId = QStringLiteral("RPT.FORMULA");
                    it.module = mod;
                    it.text = trPage("%1：单元格 %2 公式错误（%3）")
                                  .arg(caption, coord,
                                       cell.runMessage.isEmpty() ? cell.formula : cell.runMessage);
                    it.pageKey = pageKey;
                    it.objectKey = coord;
                    issues.append(it);
                }
            } else if (cell.cellType == kCellTypeSignal && !isTemplate && store != nullptr) {
                if (cell.linkId > 0 && !htLinks.contains(cell.linkId)) {
                    ValidationIssue it;
                    it.level = MessageLevel::Error;
                    it.ruleId = QStringLiteral("RPT.SIGNAL");
                    it.module = mod;
                    it.text = trPage("%1：单元格 %2 关联的历史存储登记（ID=%3）不存在")
                                  .arg(caption, coord)
                                  .arg(cell.linkId);
                    it.pageKey = pageKey;
                    it.objectKey = coord;
                    issues.append(it);
                } else if (cell.signalId > 0) {
                    const bool exists =
                        (cell.sigType == 3) ? ymIds.contains(cell.signalId)
                        : (cell.sigType == 1)
                            ? ycIds.contains(cell.signalId)
                            : (ycIds.contains(cell.signalId) || ymIds.contains(cell.signalId));
                    if (!exists) {
                        ValidationIssue it;
                        it.level = MessageLevel::Error;
                        it.ruleId = QStringLiteral("RPT.SIGNAL");
                        it.module = mod;
                        it.text = trPage("%1：单元格 %2 关联的测点（ID=%3）已不存在")
                                      .arg(caption, coord)
                                      .arg(cell.signalId);
                        it.pageKey = pageKey;
                        it.objectKey = coord;
                        issues.append(it);
                    }
                }
            }
        }
    }
    return issues;
}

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

void DesignPage::focusObject(const QString &objectKey)
{
    int row = -1;
    int col = -1;
    if (!parseCellCoord(objectKey, &row, &col)) {
        return;
    }
    QTableView *view = m_page->findChild<QTableView *>();
    if (view == nullptr || view->model() == nullptr) {
        return;
    }
    if (row >= 0 && row < view->model()->rowCount() && col >= 0 &&
        col < view->model()->columnCount()) {
        const QModelIndex idx = view->model()->index(row, col);
        view->setCurrentIndex(idx);
        view->scrollTo(idx);
        view->setFocus();
    }
}

void DesignPage::runCheck(arp::studio::StudioContext *context)
{
    if (context == nullptr || m_page == nullptr || m_page->document() == nullptr) {
        return;
    }
    const QVector<arp::studio::ValidationIssue> issues =
        validateReportDocument(*m_page->document(), m_page->isTemplate(), context->checkStore(),
                               pageKey(), pageTitle());
    arp::studio::reportValidationIssues(context, trPage("报表组态"), issues,
                                        trPage("%1：检查通过").arg(pageTitle()));
}

void DesignPage::setEditable(bool editable)
{
    ConfigPage::setEditable(editable);
    m_page->setEditable(editable);
}

} // namespace report
} // namespace arp
