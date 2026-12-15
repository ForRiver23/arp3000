#include "overview_page.h"

#include "arp/studio/record_buffer.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_validator.h"
#include "arp/ui/metrics.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "cell_batch.h"
#include "overview_model.h"
#include "studio_ui.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QTableView>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>

namespace arp {
namespace studio {

OverviewPage::OverviewPage(StudioContext *context, OverviewModel *model, const QString &viewName,
                           const QString &barTitle, const QString &barName, QWidget *parent)
    : ConfigPage(parent),
      m_context(context),
      m_model(model),
      m_view(new arp::ui::DataTable(this)),
      m_undo(new QUndoStack(this)),
      m_bar(new arp::ui::ToolBar(barTitle, barName, this)),
      m_modified(false) {
    m_model->setParent(this);
    m_model->setUndoStack(m_undo);
    m_view->setObjectName(viewName);
    m_view->setModel(m_model);
    m_view->verticalHeader()->setVisible(true);
    m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setSelectionBehavior(QAbstractItemView::SelectItems);
    OverviewModel *source = m_model;
    m_view->setItemDelegate(new OverviewDelegate(
        [source](const QModelIndex &index) {
            return source->choicesAt(index.row(), index.column());
        },
        [source](const QModelIndex &index) { return source->column(index.column()).perRow; },
        m_view, m_undo, this));
    m_view->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                            QAbstractItemView::AnyKeyPressed);
    m_bar->hide();

    QVBoxLayout *root = new QVBoxLayout(this);
    const int gap = arp::ui::Metrics::gap();
    root->setContentsMargins(gap, gap, gap, gap);
    root->addWidget(m_view, 1);

    connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
        if (!(m_model->flags(index) & Qt::ItemIsEditable)) {
            activateRow(m_model->keyAt(index.row()));
        }
    });
    connect(m_view, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) { showMenu(pos); });
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this]() { updateActions(); });
    connect(m_undo, &QUndoStack::indexChanged, this, [this](int) { refreshModified(); });
    connect(context->store(), &StudioStore::changed, this, [this]() { onStoreChanged(); });
    arp::ui::DataTable::fitColumns(m_view, 4, 32);
}

bool OverviewPage::isModified() const { return m_model->buffer()->isModified(); }

QUndoStack *OverviewPage::undoStack() { return m_undo; }

QList<QToolBar *> OverviewPage::pageToolBars() { return QList<QToolBar *>() << m_bar; }

/* 只改过的格按参数说明校验，再加子类的检查；都通过才一个事务写库。 */
bool OverviewPage::save(QString *error) {
    if (m_context == nullptr || !m_context->canEdit()) {
        if (error != nullptr) {
            *error = StudioUi::tr("当前为只读模式，登录维护角色后才能保存");
        }
        return false;
    }
    if (!isModified()) {
        return true;
    }
    const QStringList problems = m_model->problems() + extraProblems();
    if (!problems.isEmpty()) {
        if (error != nullptr) {
            *error = problems.join(QLatin1Char('\n'));
        }
        return false;
    }
    const bool ok = saveOverviewBuffer(m_context->store(), m_model->buffer(), error);
    if (ok) {
        m_undo->clear();
        onStoreChanged();
    }
    refreshModified();
    return ok;
}

void OverviewPage::setEditable(bool editable) {
    ConfigPage::setEditable(editable);
    m_model->setEditable(editable);
    updateActions();
}

void OverviewPage::focusObject(const QString &objectKey) {
    selectKey(objectKey.contains(QLatin1Char(':')) ? objectKey.section(QLatin1Char(':'), -1)
                                                   : objectKey);
}

QList<const RecordBuffer *> OverviewPage::checkBuffers() const {
    QList<const RecordBuffer *> list;
    if (m_model != nullptr && m_model->buffer() != nullptr) {
        list.append(m_model->buffer());
    }
    return list;
}

void OverviewPage::runCheck(StudioContext *context) {
    if (context == nullptr || m_model == nullptr || m_model->buffer() == nullptr) {
        return;
    }
    const QString module = StudioUi::tr("数据库组态");
    const QString key = pageKey();
    const QString table = m_model->buffer()->table();
    int emitted = 0;
    QSet<QString> seenTexts;

    const QStringList localProblems = m_model->problems() + extraProblems();
    for (int i = 0; i < localProblems.size(); ++i) {
        const QString text = localProblems.at(i).trimmed();
        if (text.isEmpty() || seenTexts.contains(text)) {
            continue;
        }
        seenTexts.insert(text);
        context->report(MessageLevel::Error, module, text, key);
        ++emitted;
    }

    if (context->store() != nullptr) {
        StudioStore snapshot;
        context->store()->buildCheckSnapshot(checkBuffers(), &snapshot);
        const QStringList pageRowKeys = m_model->buffer()->keys();
        const QVector<ValidationIssue> allIssues = validateDatabaseConfig(&snapshot);
        for (int i = 0; i < allIssues.size(); ++i) {
            const ValidationIssue &it = allIssues.at(i);
            bool matchesPage = (it.pageKey == key);
            if (!matchesPage && it.objectKey.startsWith(table + QLatin1Char(':'))) {
                const QString objId = it.objectKey.section(QLatin1Char(':'), 1);
                for (int k = 0; k < pageRowKeys.size(); ++k) {
                    if (sameKey(pageRowKeys.at(k), objId)) {
                        matchesPage = true;
                        break;
                    }
                }
            }
            if (!matchesPage || seenTexts.contains(it.text.trimmed())) {
                continue;
            }
            seenTexts.insert(it.text.trimmed());
            context->report(it.level, it.module.isEmpty() ? module : it.module, it.text, key,
                            it.objectKey);
            ++emitted;
        }
    }

    if (emitted == 0) {
        context->report(MessageLevel::Info, module, StudioUi::tr("%1：检查通过").arg(pageTitle()),
                        key);
    }
}

QString OverviewPage::selectedKey() const { return m_model->keyAt(m_view->currentIndex().row()); }

void OverviewPage::selectKey(const QString &key) {
    const int row = m_model->rowOfKey(key);
    if (row >= 0) {
        m_view->setCurrentIndex(m_model->index(row, 0));
        m_view->scrollTo(m_model->index(row, 0));
    }
}

bool OverviewPage::unsavedEdits(const QString &title) {
    if (!isModified()) {
        return false;
    }
    QMessageBox::information(this, title,
                             StudioUi::tr("表格里还有没保存的修改。先保存或撤销，再做这一步。"));
    return true;
}

QStringList OverviewPage::extraProblems() const { return QStringList(); }

void OverviewPage::updateActions() { emit editStateChanged(); }

void OverviewPage::fillMenu(QMenu *) {}

void OverviewPage::activateRow(const QString &) {}

bool OverviewPage::supportsEdit(EditAction action) const {
    if (action == EditAction::Copy || action == EditAction::SelectAll) {
        return m_model->rowCount() > 0;
    }
    if (action == EditAction::Cut || action == EditAction::Paste) {
        return isEditable() && m_view->currentIndex().isValid();
    }
    return false;
}

void OverviewPage::triggerEdit(EditAction action) {
    if (action == EditAction::Copy) {
        copySelection();
    } else if (action == EditAction::Cut) {
        cutSelection();
    } else if (action == EditAction::Paste) {
        pasteText(QApplication::clipboard()->text());
    } else if (action == EditAction::SelectAll) {
        m_view->selectAll();
    }
}

void OverviewPage::addEditActions(QMenu *menu) {
    const bool hasCell = m_view->currentIndex().isValid();
    const bool editable = isEditable() && hasCell;
    menu->addAction(StudioUi::tr("剪切"), [this]() { cutSelection(); })->setEnabled(editable);
    menu->addAction(StudioUi::tr("复制"), [this]() { copySelection(); })->setEnabled(hasCell);
    menu->addAction(StudioUi::tr("粘贴"),
                    [this]() { pasteText(QApplication::clipboard()->text()); })
        ->setEnabled(editable && !QApplication::clipboard()->text().isEmpty());
    menu->addAction(StudioUi::tr("查找替换…"), [this]() { openFindReplace(); })
        ->setEnabled(isEditable());
}

/* 选中的格按行列排成制表符分列的文字（取库里的原值，粘贴回来不走样）；没选中的格空着。 */
QString OverviewPage::selectionText() const {
    QModelIndexList indexes = m_view->selectionModel()->selectedIndexes();
    if (indexes.isEmpty() && m_view->currentIndex().isValid()) {
        indexes << m_view->currentIndex();
    }
    if (indexes.isEmpty()) {
        return QString();
    }
    int top = indexes.first().row();
    int bottom = top;
    int left = indexes.first().column();
    int right = left;
    for (int i = 0; i < indexes.size(); ++i) {
        top = std::min(top, indexes.at(i).row());
        bottom = std::max(bottom, indexes.at(i).row());
        left = std::min(left, indexes.at(i).column());
        right = std::max(right, indexes.at(i).column());
    }
    QStringList lines;
    for (int r = top; r <= bottom; ++r) {
        QStringList cells;
        for (int c = left; c <= right; ++c) {
            const QModelIndex index = m_model->index(r, c);
            cells << (indexes.contains(index) ? index.data(Qt::EditRole).toString() : QString());
        }
        lines << cells.join(QLatin1Char('\t'));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

void OverviewPage::copySelection() {
    const QString text = selectionText();
    if (!text.isEmpty()) {
        QApplication::clipboard()->setText(text);
    }
}

void OverviewPage::cutSelection() {
    copySelection();
    setCells(m_view, m_view->selectionModel()->selectedIndexes(), QString(), m_undo,
             StudioUi::tr("剪切 %1 格"));
}

int OverviewPage::applyCells(const QList<QPair<QModelIndex, QString> > &changes,
                             const QString &text) {
    QList<QPair<QModelIndex, QString> > real;
    for (int i = 0; i < changes.size(); ++i) {
        const QModelIndex index = changes.at(i).first;
        if (index.isValid() && (m_model->flags(index) & Qt::ItemIsEditable) &&
            index.data(Qt::EditRole).toString().trimmed() != changes.at(i).second.trimmed()) {
            real.append(changes.at(i));
        }
    }
    if (real.size() > 1) {
        m_undo->beginMacro(text.arg(real.size()));
    }
    int changed = 0;
    for (int i = 0; i < real.size(); ++i) {
        changed += setCells(m_view, QModelIndexList() << real.at(i).first, real.at(i).second,
                            m_undo, QString());
    }
    if (real.size() > 1) {
        m_undo->endMacro();
    }
    return changed;
}

int OverviewPage::pasteText(const QString &text) {
    QStringList lines = text.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
        lines.removeLast();
    }
    const QModelIndex start = m_view->currentIndex();
    if (lines.isEmpty() || !start.isValid() || !isEditable()) {
        return 0;
    }
    const QModelIndexList selected = m_view->selectionModel()->selectedIndexes();
    if (lines.size() == 1 && !lines.first().contains(QLatin1Char('\t')) && selected.size() > 1) {
        QString value = lines.first();
        return setCells(m_view, selected, value.remove(QLatin1Char('\r')).trimmed(), m_undo,
                        StudioUi::tr("粘贴到 %1 格"));
    }
    QList<QPair<QModelIndex, QString> > changes;
    for (int r = 0; r < lines.size(); ++r) {
        QString line = lines.at(r);
        const QStringList cells = line.remove(QLatin1Char('\r')).split(QLatin1Char('\t'));
        for (int c = 0; c < cells.size(); ++c) {
            changes.append(qMakePair(m_model->index(start.row() + r, start.column() + c),
                                     cells.at(c).trimmed()));
        }
    }
    return applyCells(changes, StudioUi::tr("粘贴 %1 格"));
}

int OverviewPage::replaceAll(const QString &needle, const QString &replacement) {
    if (needle.isEmpty()) {
        return 0;
    }
    QList<QPair<QModelIndex, QString> > changes;
    for (int r = 0; r < m_model->rowCount(); ++r) {
        for (int c = 0; c < m_model->columnCount(); ++c) {
            const QModelIndex index = m_model->index(r, c);
            QString value = index.data(Qt::EditRole).toString();
            if (!m_model->choicesAt(r, c).isEmpty() || m_model->column(c).display ||
                !value.contains(needle)) {
                continue;
            }
            changes.append(qMakePair(index, value.replace(needle, replacement)));
        }
    }
    return applyCells(changes, StudioUi::tr("替换 %1 格"));
}

/* 查找替换：查找下一个（从当前格往后逐格找显示的文字，选中找到的格）、全部替换（能改的文字列，
 * 一步撤销）。 */
void OverviewPage::openFindReplace() {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("overview.findReplace"));
    dialog.setWindowTitle(StudioUi::tr("查找替换"));
    QLineEdit *needle = new QLineEdit(&dialog);
    QLineEdit *replacement = new QLineEdit(&dialog);
    QFormLayout *form = new QFormLayout;
    form->addRow(StudioUi::tr("查找"), needle);
    form->addRow(StudioUi::tr("替换为"), replacement);
    QDialogButtonBox *buttons = new QDialogButtonBox(&dialog);
    QPushButton *next =
        buttons->addButton(StudioUi::tr("查找下一个"), QDialogButtonBox::ActionRole);
    QPushButton *all = buttons->addButton(StudioUi::tr("全部替换"), QDialogButtonBox::ActionRole);
    buttons->addButton(StudioUi::tr("关闭"), QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(next, &QPushButton::clicked, &dialog, [this, needle]() { findNext(needle->text()); });
    connect(all, &QPushButton::clicked, &dialog, [this, needle, replacement, &dialog]() {
        const int changed = replaceAll(needle->text(), replacement->text());
        QMessageBox::information(&dialog, StudioUi::tr("查找替换"),
                                 StudioUi::tr("替换了 %1 格，保存后写库。").arg(changed));
    });
    QVBoxLayout *root = new QVBoxLayout(&dialog);
    root->addLayout(form);
    root->addWidget(buttons);
    dialog.exec();
}

bool OverviewPage::findNext(const QString &needle) {
    const int columns = m_model->columnCount();
    const int total = m_model->rowCount() * columns;
    const QModelIndex current = m_view->currentIndex();
    const int from = current.isValid() ? current.row() * columns + current.column() : -1;
    for (int step = 1; step <= total && !needle.isEmpty(); ++step) {
        const int at = (from + step) % total;
        const QModelIndex index = m_model->index(at / columns, at % columns);
        if (index.data(Qt::DisplayRole).toString().contains(needle, Qt::CaseInsensitive)) {
            m_view->setCurrentIndex(index);
            m_view->scrollTo(index);
            return true;
        }
    }
    return false;
}

void OverviewPage::refreshModified() {
    const bool modified = isModified();
    if (modified != m_modified) {
        m_modified = modified;
        emit modifiedChanged(modified);
    }
    updateActions();
}

/* 库变了（别的页保存、新建删除了行）：表格重读，选中的行留着，状态栏的个数跟着变。 */
void OverviewPage::onStoreChanged() {
    const QString keep = selectedKey();
    m_model->reload();
    m_undo->clear();
    if (!keep.isEmpty()) {
        selectKey(keep);
    }
    arp::ui::DataTable::fitColumns(m_view, 4, 32);
    refreshModified();
    emit statusHintChanged();
}

void OverviewPage::showMenu(const QPoint &pos) {
    const QModelIndex hit = m_view->indexAt(pos);
    // 点在已选中的格上时不改选中（Ctrl/Shift 多选后右键不打散）。
    if (hit.isValid() && !m_view->selectionModel()->isSelected(hit)) {
        m_view->setCurrentIndex(hit);
    }
    QMenu menu(this);
    fillMenu(&menu);
    if (!menu.actions().isEmpty()) {
        menu.exec(m_view->viewport()->mapToGlobal(pos));
    }
}

}  // namespace studio
}  // namespace arp
