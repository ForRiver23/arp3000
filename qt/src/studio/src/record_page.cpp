#include "arp/studio/record_page.h"

#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/tool_bar.h"
#include "column_labels.h"
#include "field_rules.h"
#include "studio_ui.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QToolBar>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>

namespace arp {
namespace studio {

RecordPage::RecordPage(const QString &pageKey, const QString &title, const QString &module,
                       StudioContext *context, QWidget *parent)
    : ConfigPage(parent),
      m_key(pageKey),
      m_title(title),
      m_module(module),
      m_context(context),
      m_undo(new QUndoStack(this)),
      m_tabs(new QTabWidget(this)),
      m_toolbar(nullptr),
      m_inspector(new QTableWidget(nullptr)),
      m_addAction(nullptr),
      m_copyRowAction(nullptr),
      m_removeAction(nullptr),
      m_recordAction(nullptr),
      m_exportAction(nullptr),
      m_modified(false),
      m_saving(false),
      m_deleted(false) {
    setObjectName(QStringLiteral("page.") + pageKey);
    m_tabs->setTabPosition(QTabWidget::South);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabBarAutoHide(true);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(m_tabs, 1);

    m_inspector->setObjectName(QStringLiteral("inspector.") + pageKey);
    m_inspector->setColumnCount(2);
    m_inspector->setHorizontalHeaderLabels(QStringList() << StudioUi::tr("字段") << StudioUi::tr("值"));
    m_inspector->verticalHeader()->setVisible(false);
    m_inspector->setAlternatingRowColors(true);
    m_inspector->setWordWrap(true);
    m_inspector->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_inspector->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_inspector->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_inspector->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_inspector->verticalHeader()->setMinimumSectionSize(
        arp::ui::Metrics::rowHeight(m_inspector->fontMetrics()));

    buildToolBar();
    connect(m_undo, &QUndoStack::indexChanged, this, &RecordPage::refreshModified);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int) {
        updateActions();
        refreshInspector();
        emit statusHintChanged();
    });
    if (context != nullptr && context->store() != nullptr) {
        connect(context->store(), &StudioStore::changed, this, &RecordPage::onStoreChanged);
    }
}

RecordPage::~RecordPage() {
    // 撤销栈是本页的子对象，要到 QWidget 一层的析构才删；它析构时清空命令还会发 indexChanged，
    // 那时本页已经拆了一半（连接要到 QObject 一层才自动断开）。先断开，不让槽落在半个对象上。
    disconnect(m_undo, nullptr, this, nullptr);
    delete m_inspector;
}

void RecordPage::buildToolBar() {
    using arp::ui::IconKind;
    arp::ui::ToolBar *bar = new arp::ui::ToolBar(StudioUi::tr("记录"), QStringLiteral("toolbar.records"), this);
    m_addAction = bar->addCommand(StudioUi::tr("新增行"), IconKind::AddRow);
    m_copyRowAction = bar->addCommand(StudioUi::tr("复制行"), IconKind::CopyRow);
    m_removeAction = bar->addCommand(StudioUi::tr("删除行"), IconKind::RemoveRow);
    m_recordAction = bar->addCommand(StudioUi::tr("记录详情"), IconKind::RecordDetail);
    bar->addSeparator();
    m_exportAction = bar->addCommand(StudioUi::tr("导出 CSV"), IconKind::Export);
    // 页工具条由外框在本页到前台时挂上并显示；没挂上时不能作为本页的子控件露在页面左上角。
    bar->hide();
    m_toolbar = bar;
    connect(m_addAction, &QAction::triggered, this, [this]() { triggerEdit(EditAction::New); });
    connect(m_copyRowAction, &QAction::triggered, this, [this]() {
        if (currentGrid() != nullptr) {
            currentGrid()->copyRows();
        }
    });
    connect(m_removeAction, &QAction::triggered, this, [this]() { triggerEdit(EditAction::Delete); });
    connect(m_recordAction, &QAction::triggered, this, [this]() {
        if (currentGrid() != nullptr) {
            currentGrid()->editRecord();
        }
    });
    connect(m_exportAction, &QAction::triggered, this, &RecordPage::exportCurrent);
    updateActions();
}

ParamForm *RecordPage::addForm(const RecordFormSpec &spec) {
    const TableDef *def = findTable(spec.table);
    RecordBuffer *buffer = new RecordBuffer(m_context->store(), spec.table,
                                            spec.key.isEmpty() || def == nullptr ? QString() : def->primaryKey,
                                            spec.key, this);
    ParamForm *form = new ParamForm(buffer, spec.params, m_undo, m_tabs);
    form->setEditable(isEditable());
    m_buffers.append(buffer);
    m_forms.append(form);
    if (!spec.key.isEmpty() && def != nullptr) {
        m_formRecords.append(qMakePair(spec.table, spec.key));
    }
    m_tabs->addTab(form, spec.title.isEmpty() ? tableLabel(spec.table) : spec.title);
    connect(form->view()->selectionModel(), &QItemSelectionModel::currentChanged, this, [this]() {
        refreshInspector();
        emit statusHintChanged();
    });
    connect(buffer, &RecordBuffer::cellUpdated, this, [this](int, int) { refreshInspector(); });
    if (m_tabs->currentWidget() == form) {
        refreshInspector();
    }
    return form;
}

RecordGrid *RecordPage::addGrid(const RecordGridSpec &spec) {
    RecordBuffer *buffer = new RecordBuffer(m_context->store(), spec.table, spec.filterColumn,
                                            spec.filterValue, this);
    QHash<QString, QString> defaults = spec.defaults;
    if (!spec.filterColumn.isEmpty()) {
        defaults.insert(spec.filterColumn, spec.filterValue);
    }
    for (int i = 0; i < spec.extraFilters.size(); ++i) {
        buffer->addFilter(spec.extraFilters.at(i).first, spec.extraFilters.at(i).second);
        defaults.insert(spec.extraFilters.at(i).first, spec.extraFilters.at(i).second);
    }
    if (spec.rowFilter) {
        buffer->setRowFilter(spec.rowFilter);
    }
    RecordGrid *grid = new RecordGrid(buffer, m_undo, m_tabs);
    grid->setRowDefaults(defaults);
    if (!spec.columns.isEmpty() || !spec.columnTitles.isEmpty()) {
        grid->setColumns(spec.columns, spec.columnTitles);
    }
    for (QHash<QString, std::function<QVector<ParamChoice>()> >::const_iterator it =
             spec.choices.constBegin();
         it != spec.choices.constEnd(); ++it) {
        grid->setColumnChoices(it.key(), it.value());
    }
    grid->setAllowAdd(spec.allowAdd);
    m_saveOrder.insert(buffer, spec.saveOrder);
    grid->setEditable(isEditable());
    m_buffers.append(buffer);
    m_grids.append(grid);
    m_tabs->addTab(grid, spec.title.isEmpty() ? tableLabel(spec.table) : spec.title);
    connect(grid, &RecordGrid::selectionChanged, this, [this]() {
        updateActions();
        refreshInspector();
        emit editStateChanged();
        emit statusHintChanged();
    });
    return grid;
}

void RecordPage::addTab(QWidget *widget, const QString &title) {
    m_tabs->addTab(widget, title);
}

QList<RecordGrid *> RecordPage::grids() const {
    return m_grids;
}

QList<ParamForm *> RecordPage::forms() const {
    return m_forms;
}

RecordGrid *RecordPage::currentGrid() const {
    return qobject_cast<RecordGrid *>(m_tabs->currentWidget());
}

QTabWidget *RecordPage::tabs() const {
    return m_tabs;
}

StudioContext *RecordPage::context() const {
    return m_context;
}

QToolBar *RecordPage::recordToolBar() const {
    return m_toolbar;
}

QString RecordPage::pageKey() const {
    return m_key;
}

QString RecordPage::pageTitle() const {
    return m_title;
}

void RecordPage::setPageTitle(const QString &title) {
    if (title != m_title) {
        m_title = title;
        emit titleChanged();
    }
}

bool RecordPage::isModified() const {
    // 记录已被删除的页不再算有修改：关页时不问保存（保存不了），改动随记录一起作废。
    if (m_deleted) {
        return false;
    }
    for (int i = 0; i < m_buffers.size(); ++i) {
        if (m_buffers.at(i)->isModified()) {
            return true;
        }
    }
    return false;
}

bool RecordPage::collectProblems(QStringList *problems) const {
    bool ok = true;
    for (int i = 0; i < m_forms.size(); ++i) {
        const QStringList items = m_forms.at(i)->problems();
        for (int p = 0; p < items.size(); ++p) {
            const QString column = items.at(p).section(QStringLiteral(": "), 0, 0);
            const QString reason = items.at(p).section(QStringLiteral(": "), 1);
            problems->append(m_forms.at(i)->buffer()->table() + QLatin1Char('#') + column +
                             QLatin1Char('\t') + reason);
            ok = false;
        }
    }
    for (int i = 0; i < m_grids.size(); ++i) {
        QStringList items;
        QList<int> lines;
        RecordBuffer *buffer = m_grids.at(i)->buffer();
        if (!buffer->validateAll(&items, &lines)) {
            ok = false;
            for (int p = 0; p < items.size(); ++p) {
                const QString key = lines.value(p) >= 0 ? buffer->keyOf(lines.value(p)) : QString();
                problems->append(buffer->table() + QLatin1Char(':') + key + QLatin1Char('\t') +
                                 tableLabel(buffer->table()) + QStringLiteral(" ") + items.at(p));
            }
        }
    }
    return ok;
}

bool RecordPage::save(QString *error) {
    if (m_deleted) {
        if (error != nullptr) {
            *error =
                StudioUi::tr("「%1」对应的记录已被删除，不能保存。请关闭这一页。").arg(m_title);
        }
        return false;
    }
    QStringList problems;
    if (!collectProblems(&problems)) {
        QStringList details;
        for (int i = 0; i < problems.size(); ++i) {
            const QString objectKey = problems.at(i).section(QLatin1Char('\t'), 0, 0);
            const QString reason = problems.at(i).section(QLatin1Char('\t'), 1);
            m_context->report(MessageLevel::Error, m_module, reason, m_key, objectKey);
            if (details.size() < 8) {
                details.append(QStringLiteral("%1. %2").arg(i + 1).arg(reason));
            }
        }
        if (!problems.isEmpty()) {
            focusObject(problems.first().section(QLatin1Char('\t'), 0, 0));
        }
        if (error != nullptr) {
            QString summary = details.join(QLatin1Char('\n'));
            if (problems.size() > details.size()) {
                summary += QStringLiteral("\n") +
                           StudioUi::tr("……共 %1 处不符合要求，未保存").arg(problems.size());
            }
            *error = summary;
        }
        return false;
    }
    // 一页里的几张表（装置参数和它的五张点表……）在同一个事务里保存：任何一张失败，整页回滚，
    // 各表的记账都退回保存前，不会出现参数存进去了、点表没存进去的半截状态。
    QVector<RecordBuffer::Snapshot> before;
    for (int i = 0; i < m_buffers.size(); ++i) {
        before.append(m_buffers.at(i)->snapshot());
    }
    m_saving = true;
    StudioStore *store = m_context->store();
    store->beginBatch();
    bool ok = beforeSave(error);
    QList<RecordBuffer *> ordered = m_buffers;
    std::stable_sort(ordered.begin(), ordered.end(), [this](RecordBuffer *a, RecordBuffer *b) {
        return m_saveOrder.value(a, 0) < m_saveOrder.value(b, 0);
    });
    for (int i = 0; ok && i < ordered.size(); ++i) {
        if (ordered.at(i)->isModified()) {
            ok = ordered.at(i)->save(error);
        }
    }
    if (ok) {
        ok = afterBuffersSaved(error);
    }
    if (!ok) {
        store->failBatch(error != nullptr ? *error : QString());
    }
    QString commitError;
    if (!store->endBatch(&commitError) && ok) {
        ok = false;
        if (error != nullptr) {
            *error = commitError;
        }
    }
    if (!ok) {
        for (int i = 0; i < m_buffers.size(); ++i) {
            m_buffers.at(i)->restore(before.at(i));
        }
    }
    m_saving = false;
    if (ok) {
        m_undo->clear();
        afterSave();
    }
    refreshModified();
    return ok;
}

bool RecordPage::beforeSave(QString *) { return true; }

bool RecordPage::afterBuffersSaved(QString *) { return true; }

void RecordPage::afterSave() {}

QUndoStack *RecordPage::undoStack() {
    return m_undo;
}

QList<QToolBar *> RecordPage::pageToolBars() {
    QList<QToolBar *> bars;
    if (!m_grids.isEmpty()) {
        bars.append(m_toolbar);
    }
    return bars;
}

QWidget *RecordPage::propertyWidget() {
    return m_grids.isEmpty() ? nullptr : m_inspector;
}

bool RecordPage::supportsEdit(EditAction action) const {
    RecordGrid *grid = currentGrid();
    switch (action) {
    case EditAction::New:
        if (grid != nullptr) {
            return isEditable() && grid->allowAdd();
        }
        for (int i = 0; i < m_forms.size(); ++i) {
            if (m_tabs->currentWidget() == m_forms.at(i)) {
                return isEditable() && m_forms.at(i)->buffer()->count() == 0;
            }
        }
        return false;
    case EditAction::Copy:
        return grid != nullptr && !grid->selectedLines().isEmpty();
    case EditAction::Cut:
    case EditAction::Delete:
        return grid != nullptr && isEditable() && !grid->selectedLines().isEmpty();
    case EditAction::Paste:
        return grid != nullptr && isEditable() &&
               !QApplication::clipboard()->text().isEmpty();
    case EditAction::SelectAll:
        return grid != nullptr;
    }
    return false;
}

void RecordPage::triggerEdit(EditAction action) {
    RecordGrid *grid = currentGrid();
    switch (action) {
    case EditAction::New:
        if (grid != nullptr) {
            grid->addRow();
            return;
        }
        for (int i = 0; i < m_forms.size(); ++i) {
            RecordBuffer *buffer = m_forms.at(i)->buffer();
            if (m_tabs->currentWidget() == m_forms.at(i) && buffer->count() == 0 && isEditable()) {
                m_undo->push(RecordBuffer::makeInsert(buffer, 0, buffer->newRow(QHash<QString, QString>())));
            }
        }
        return;
    case EditAction::Copy:
        if (grid != nullptr) {
            QApplication::clipboard()->setText(grid->selectionText());
        }
        return;
    case EditAction::Cut:
        if (grid != nullptr) {
            QApplication::clipboard()->setText(grid->selectionText());
            grid->clearSelectedCells();
        }
        return;
    case EditAction::Paste:
        if (grid != nullptr) {
            grid->pasteText(QApplication::clipboard()->text());
        }
        return;
    case EditAction::Delete:
        if (grid != nullptr) {
            grid->removeRows();
        }
        return;
    case EditAction::SelectAll:
        if (grid != nullptr) {
            grid->selectAll();
        }
        return;
    }
}

void RecordPage::focusObject(const QString &objectKey) {
    const int hash = objectKey.indexOf(QLatin1Char('#'));
    if (hash > 0) {
        const QString table = objectKey.left(hash);
        for (int i = 0; i < m_forms.size(); ++i) {
            if (m_forms.at(i)->buffer()->table() == table) {
                m_tabs->setCurrentWidget(m_forms.at(i));
                m_forms.at(i)->focusColumn(objectKey.mid(hash + 1));
                return;
            }
        }
    }
    const int colon = objectKey.indexOf(QLatin1Char(':'));
    const QString table = colon > 0 ? objectKey.left(colon) : objectKey;
    for (int i = 0; i < m_grids.size(); ++i) {
        if (m_grids.at(i)->buffer()->table() == table) {
            m_tabs->setCurrentWidget(m_grids.at(i));
            if (colon > 0) {
                m_grids.at(i)->focusKey(objectKey.mid(colon + 1));
            }
            return;
        }
    }
}

void RecordPage::runCheck(StudioContext *context) {
    QStringList problems;
    collectProblems(&problems);
    for (int i = 0; i < problems.size(); ++i) {
        context->report(MessageLevel::Warning, m_module, problems.at(i).section(QLatin1Char('\t'), 1),
                        m_key, problems.at(i).section(QLatin1Char('\t'), 0, 0));
    }
    if (problems.isEmpty()) {
        context->report(MessageLevel::Info, m_module, StudioUi::tr("%1：检查通过").arg(m_title), m_key);
    }
}

void RecordPage::setEditable(bool editable) {
    editable = editable && !m_deleted;
    for (int i = 0; i < m_forms.size(); ++i) {
        m_forms.at(i)->setEditable(editable);
    }
    for (int i = 0; i < m_grids.size(); ++i) {
        m_grids.at(i)->setEditable(editable);
    }
    ConfigPage::setEditable(editable);
    updateActions();
}

QString RecordPage::statusHint() const {
    RecordGrid *grid = currentGrid();
    if (grid == nullptr) {
        return m_tabs->tabText(m_tabs->currentIndex());
    }
    const int selected = grid->selectedLines().size();
    const QString base = StudioUi::tr("%1 共 %2 条").arg(tableLabel(grid->buffer()->table()))
                             .arg(grid->buffer()->count());
    return selected > 0 ? base + StudioUi::tr("，选中 %1 条").arg(selected) : base;
}

bool RecordPage::recordDeleted() const { return m_deleted; }

bool RecordPage::formRecordGone() const {
    for (int i = 0; i < m_formRecords.size(); ++i) {
        const TableDef *def = findTable(m_formRecords.at(i).first);
        if (def != nullptr &&
            m_context->store()->findRow(m_formRecords.at(i).first, def->primaryKey,
                                        m_formRecords.at(i).second) < 0) {
            return true;
        }
    }
    return false;
}

/* 主记录在别处被删掉了（另一页、导航树、切库重读）：页面转只读、标题注明已删除，
 * 免得之后保存时改过的行写不回去，或者把新加的点挂到不存在的装置上。 */
void RecordPage::markDeleted() {
    m_deleted = true;
    m_undo->clear();
    for (int i = 0; i < m_buffers.size(); ++i) {
        m_buffers.at(i)->reload();
    }
    setEditable(false);
    const QString base = m_title;
    setPageTitle(StudioUi::tr("%1（已删除）").arg(base));
    m_context->report(
        MessageLevel::Warning, m_module,
        StudioUi::tr("「%1」对应的记录已被删除，这一页不能再保存，请关闭。").arg(base), m_key);
    refreshInspector();
    refreshModified();
}

void RecordPage::onStoreChanged() {
    if (m_saving) {
        return;
    }
    if (!m_deleted && formRecordGone()) {
        markDeleted();
        return;
    }
    if (m_deleted || isModified()) {
        return;
    }
    m_undo->clear();
    for (int i = 0; i < m_buffers.size(); ++i) {
        m_buffers.at(i)->reload();
    }
    refreshInspector();
}

void RecordPage::refreshModified() {
    const bool modified = isModified();
    if (modified != m_modified) {
        m_modified = modified;
        emit modifiedChanged(modified);
    }
    updateActions();
    emit editStateChanged();
    emit statusHintChanged();
}

void RecordPage::refreshInspector() {
    m_inspector->setRowCount(0);
    if (ParamForm *form = qobject_cast<ParamForm *>(m_tabs->currentWidget())) {
        const QList<QPair<QString, QString> > details = form->currentFieldDetails();
        for (int i = 0; i < details.size(); ++i) {
            const int row = m_inspector->rowCount();
            m_inspector->insertRow(row);
            m_inspector->setItem(row, 0, new QTableWidgetItem(details.at(i).first));
            QTableWidgetItem *val = new QTableWidgetItem(details.at(i).second);
            val->setToolTip(details.at(i).second);
            m_inspector->setItem(row, 1, val);
        }
        return;
    }
    RecordGrid *grid = currentGrid();
    if (grid == nullptr) {
        return;
    }
    RecordBuffer *buffer = grid->buffer();
    if (grid->selectedLines().isEmpty()) {
        m_inspector->insertRow(0);
        m_inspector->setItem(0, 0, new QTableWidgetItem(StudioUi::tr("数据表")));
        m_inspector->setItem(0, 1, new QTableWidgetItem(tableLabel(buffer->table())));
        m_inspector->insertRow(1);
        m_inspector->setItem(1, 0, new QTableWidgetItem(StudioUi::tr("记录数")));
        m_inspector->setItem(1, 1, new QTableWidgetItem(QString::number(buffer->count())));
        return;
    }
    const TableDef *def = buffer->definition();
    const int line = grid->selectedLines().first();
    if (def == nullptr || line < 0 || line >= buffer->count()) {
        return;
    }
    for (int c = 0; c < def->columns.size(); ++c) {
        const ColumnDef &column = def->columns.at(c);
        if (column.kind == ColumnKind::Blob) {
            continue;
        }
        const int row = m_inspector->rowCount();
        m_inspector->insertRow(row);
        QTableWidgetItem *name = new QTableWidgetItem(columnLabel(column.name));
        name->setToolTip(column.name);
        m_inspector->setItem(row, 0, name);
        const QString text = presentationText(column, buffer->table(), buffer->value(line, c));
        QTableWidgetItem *val = new QTableWidgetItem(text);
        val->setToolTip(text);
        m_inspector->setItem(row, 1, val);
    }
}

void RecordPage::exportCurrent() {
    RecordGrid *grid = currentGrid();
    if (grid == nullptr) {
        return;
    }
    const QString path = QFileDialog::getSaveFileName(
        this, StudioUi::tr("导出 CSV"), grid->buffer()->table() + QStringLiteral(".csv"),
        StudioUi::tr("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (grid->exportCsv(path, &error)) {
        m_context->report(MessageLevel::Info, m_module,
                          StudioUi::tr("已导出 %1 到 %2").arg(tableLabel(grid->buffer()->table()), path), m_key);
    } else {
        m_context->report(MessageLevel::Error, m_module, error, m_key);
    }
}

void RecordPage::updateActions() {
    RecordGrid *grid = currentGrid();
    const bool editable = isEditable() && grid != nullptr;
    const bool selected = grid != nullptr && !grid->selectedLines().isEmpty();
    if (m_addAction != nullptr) {
        m_addAction->setEnabled(editable && grid->allowAdd());
        m_copyRowAction->setEnabled(editable && selected && grid->allowAdd());
        m_removeAction->setEnabled(editable && selected);
        m_recordAction->setEnabled(selected);
        m_exportAction->setEnabled(grid != nullptr);
    }
}

}  // namespace studio
}  // namespace arp
