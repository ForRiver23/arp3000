#include "arp/studio/record_grid.h"

#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "arp/studio/record_buffer.h"
#include "cell_batch.h"
#include "record_dialog.h"
#include "record_model.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/csv_text.h"
#include "studio_ui.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDialog>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTextStream>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>

namespace arp {
namespace studio {

namespace {

/* 选项列的编辑：下拉列出选项，选项里没有这一列的空白值（blankValue）时另加一项「（无）」；其余列照常是文本框。
 * 提交时 Ctrl/Shift 多选了同一列的几格，就一起改成这个值（cell_batch.h）。
 */
class ChoiceDelegate : public QStyledItemDelegate {
public:
    ChoiceDelegate(RecordModel *model, QAbstractItemView *view, QUndoStack *undo, QObject *parent)
        : QStyledItemDelegate(parent), m_model(model), m_view(view), m_undo(undo) {}

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override {
        if (!m_model->hasChoices(index.column())) {
            return QStyledItemDelegate::createEditor(parent, option, index);
        }
        QComboBox *box = new QComboBox(parent);
        const QVector<ParamChoice> choices = m_model->choicesAt(index.column());
        // NOT NULL 的数值列（例如 RTDIGITAL.EQUIPID）「（无）」写 0，写空保存时会被拒。
        const QString blank = m_model->blankValueAt(index.column());
        bool hasBlank = false;
        for (int i = 0; i < choices.size(); ++i) {
            hasBlank = hasBlank || choices.at(i).value == blank;
        }
        if (!hasBlank) {
            box->addItem(StudioUi::tr("（无）"), blank);
        }
        for (int i = 0; i < choices.size(); ++i) {
            box->addItem(choices.at(i).value.isEmpty() && choices.at(i).text.isEmpty()
                             ? StudioUi::tr("（无）")
                             : choices.at(i).text,
                         choices.at(i).value);
        }
        return box;
    }

    void setEditorData(QWidget *editor, const QModelIndex &index) const override {
        QComboBox *box = qobject_cast<QComboBox *>(editor);
        if (box == nullptr) {
            QStyledItemDelegate::setEditorData(editor, index);
            return;
        }
        const QString value = index.data(Qt::EditRole).toString();
        for (int i = 0; i < box->count(); ++i) {
            if (box->itemData(i).toString() == value ||
                (!value.isEmpty() && sameKey(box->itemData(i).toString(), value))) {
                box->setCurrentIndex(i);
                return;
            }
        }
    }

    void setModelData(QWidget *editor, QAbstractItemModel *,
                      const QModelIndex &index) const override {
        commitToColumnSelection(m_view, index, editorValue(editor), m_undo);
    }

private:
    RecordModel *m_model;
    QAbstractItemView *m_view;
    QUndoStack *m_undo;
};

}  // namespace

RecordGrid::RecordGrid(RecordBuffer *buffer, QUndoStack *undo, QWidget *parent)
    : QWidget(parent),
      m_buffer(buffer),
      m_undo(undo),
      m_model(new RecordModel(buffer, undo, this)),
      m_proxy(new QSortFilterProxyModel(this)),
      m_view(new arp::ui::DataTable(this)),
      m_filterColumn(new QComboBox(this)),
      m_filterText(new QLineEdit(this)),
      m_count(new QLabel(this)),
      m_fitColumns(false),
      m_allowAdd(true) {
    setObjectName(QStringLiteral("table.") + buffer->table());
    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setSortRole(Qt::EditRole);
    m_view->setObjectName(QStringLiteral("grid.") + buffer->table());
    m_view->setModel(m_proxy);
    m_view->setItemDelegate(new ChoiceDelegate(m_model, m_view, m_undo, this));
    m_view->setSortingEnabled(true);
    m_view->sortByColumn(-1, Qt::AscendingOrder);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_view->verticalHeader()->setVisible(true);
    m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_view->horizontalHeader()->setDefaultSectionSize(fontMetrics().averageCharWidth() * 14);

    fillFilterColumns();
    m_filterColumn->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    const QString table = buffer->table();
    const bool isPointTable = table == QLatin1String("RTANALOG") ||
                              table == QLatin1String("RTDIGITAL") ||
                              table == QLatin1String("RTCONTROL") ||
                              table == QLatin1String("RTPOWER") ||
                              table == QLatin1String("ARPSET");
    m_filterText->setPlaceholderText(isPointTable ? StudioUi::tr("筛选：名称或点号")
                                                  : StudioUi::tr("筛选：关键字"));
    m_filterText->setClearButtonEnabled(true);

    QLabel *filterLabel = new QLabel(StudioUi::tr("筛选"), this);
    QHBoxLayout *bar = new QHBoxLayout;
    bar->setSpacing(arp::ui::Metrics::gap());
    bar->addWidget(filterLabel);
    bar->addWidget(m_filterColumn);
    bar->addWidget(m_filterText, 1);
    bar->addWidget(m_count);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(arp::ui::Metrics::gap(), arp::ui::Metrics::gap(),
                             arp::ui::Metrics::gap(), arp::ui::Metrics::gap());
    root->setSpacing(arp::ui::Metrics::gap());
    root->addLayout(bar);
    root->addWidget(m_view, 1);

    connect(m_filterText, &QLineEdit::textChanged, this, &RecordGrid::onFilterChanged);
    connect(m_filterColumn, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, &RecordGrid::onFilterChanged);
    connect(m_proxy, &QAbstractItemModel::rowsInserted, this, &RecordGrid::updateCount);
    connect(m_proxy, &QAbstractItemModel::rowsRemoved, this, &RecordGrid::updateCount);
    connect(m_proxy, &QAbstractItemModel::modelReset, this, &RecordGrid::updateCount);
    connect(m_proxy, &QAbstractItemModel::layoutChanged, this, &RecordGrid::updateCount);
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &RecordGrid::selectionChanged);
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
            &RecordGrid::selectionChanged);
    connect(m_view, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex &index) {
        if (m_proxy->flags(index) & Qt::ItemIsEditable) {
            return;
        }
        if (m_activateHandler) {
            const int line = lineOfProxyRow(index.row());
            if (line >= 0) {
                m_activateHandler(m_buffer->keyOf(line));
            }
            return;
        }
        editRecord();
    });
    connect(m_proxy, &QAbstractItemModel::modelReset, this, [this]() {
        if (m_fitColumns) {
            fitColumns();
        }
    });
    setEditable(false);
    updateCount();
}

RecordBuffer *RecordGrid::buffer() const {
    return m_buffer;
}

RecordModel *RecordGrid::model() const {
    return m_model;
}

QTableView *RecordGrid::view() const {
    return m_view;
}

void RecordGrid::setEditable(bool editable) {
    m_model->setEditable(editable);
    m_view->setEditTriggers(editable ? QAbstractItemView::DoubleClicked |
                                           QAbstractItemView::EditKeyPressed |
                                           QAbstractItemView::AnyKeyPressed
                                     : QAbstractItemView::NoEditTriggers);
}

void RecordGrid::setRowDefaults(const QHash<QString, QString> &defaults) {
    m_defaults = defaults;
}

void RecordGrid::setColumnChoices(const QString &column, const ChoiceProvider &provider) {
    const bool first = m_choiceProviders.isEmpty();
    m_choiceProviders.insert(column, provider);
    m_model->setChoices(column, provider());
    if (first) {
        connect(m_buffer->store(), &StudioStore::changed, this, [this]() { refreshChoices(); });
    }
}

void RecordGrid::refreshChoices() {
    for (QHash<QString, ChoiceProvider>::const_iterator it = m_choiceProviders.constBegin();
         it != m_choiceProviders.constEnd(); ++it) {
        m_model->setChoices(it.key(), it.value()());
    }
}

void RecordGrid::setAllowAdd(bool allow) { m_allowAdd = allow; }

bool RecordGrid::allowAdd() const { return m_allowAdd; }

void RecordGrid::setColumns(const QStringList &columns, const QHash<QString, QString> &titles) {
    m_model->setColumns(columns, titles);
    fillFilterColumns();
    m_fitColumns = true;
    fitColumns();
}

void RecordGrid::setColumnNotes(const QHash<QString, QString> &notes) {
    m_model->setColumnNotes(notes);
}

void RecordGrid::setFilterPlaceholder(const QString &text) {
    m_filterText->setPlaceholderText(text);
}

void RecordGrid::fillFilterColumns() {
    const QSignalBlocker blocker(m_filterColumn);
    m_filterColumn->clear();
    m_filterColumn->addItem(StudioUi::tr("全部列"), -1);
    for (int s = 0; s < m_model->columnCount(); ++s) {
        m_filterColumn->addItem(m_model->headerData(s, Qt::Horizontal).toString(), s);
    }
    onFilterChanged();
}

/* 列宽按内容（与 DataTable 的其他表格一致），表格右边多出来的宽度留空。 */
void RecordGrid::fitColumns() {
    arp::ui::DataTable::fitColumns(m_view, 8, 40);
}

void RecordGrid::addRow() {
    if (!m_model->isEditable() || !m_allowAdd) {
        return;
    }
    const int at = m_buffer->count();
    m_undo->push(RecordBuffer::makeInsert(m_buffer, at, m_buffer->newRow(m_defaults)));
    focusKey(m_buffer->keyOf(at));
}

void RecordGrid::copyRows() {
    QList<int> lines = selectedLines();
    if (!m_model->isEditable() || !m_allowAdd || lines.isEmpty()) {
        return;
    }
    m_undo->beginMacro(StudioUi::tr("复制行"));
    QString last;
    for (int i = 0; i < lines.size(); ++i) {
        const int at = m_buffer->count();
        m_undo->push(RecordBuffer::makeInsert(m_buffer, at, m_buffer->copyRow(lines.at(i))));
        last = m_buffer->keyOf(at);
    }
    m_undo->endMacro();
    focusKey(last);
}

void RecordGrid::removeRows() {
    QList<int> lines = selectedLines();
    if (!m_model->isEditable() || lines.isEmpty()) {
        return;
    }
    std::sort(lines.begin(), lines.end());
    m_undo->beginMacro(StudioUi::tr("删除 %1 行").arg(lines.size()));
    for (int i = lines.size() - 1; i >= 0; --i) {
        m_undo->push(RecordBuffer::makeRemove(m_buffer, lines.at(i)));
    }
    m_undo->endMacro();
}

void RecordGrid::editRecord() {
    const QList<int> lines = selectedLines();
    if (lines.isEmpty()) {
        return;
    }
    const int line = lines.first();
    RecordDialog dialog(m_buffer->table(), m_buffer->line(line).values,
                        !m_buffer->line(line).originalKey.isEmpty(), m_model->isEditable(), this);
    if (dialog.exec() != QDialog::Accepted || !m_model->isEditable()) {
        return;
    }
    const RecordRow values = dialog.values();
    m_undo->beginMacro(StudioUi::tr("编辑记录"));
    for (int c = 0; c < values.size(); ++c) {
        if (values.at(c) != m_buffer->value(line, c)) {
            m_undo->push(RecordBuffer::makeSetCell(m_buffer, line, c, values.at(c)));
        }
    }
    m_undo->endMacro();
}

bool RecordGrid::exportCsv(const QString &path, QString *error) const {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != nullptr) {
            *error = StudioUi::tr("无法写入 %1：%2").arg(path, file.errorString());
        }
        return false;
    }
    /* UTF-8 无 BOM。第一行是原列名，便于再导入；行顺序与当前排序、筛选一致。 */
    QTextStream out(&file);
    out.setCodec("UTF-8");
    QStringList header;
    for (int s = 0; s < m_model->columnCount(); ++s) {
        header.append(arp::ui::csvField(m_model->columnName(s)));
    }
    out << header.join(QLatin1Char(',')) << '\n';
    for (int r = 0; r < m_proxy->rowCount(); ++r) {
        QStringList fields;
        for (int s = 0; s < m_proxy->columnCount(); ++s) {
            fields.append(arp::ui::csvField(m_proxy->index(r, s).data(Qt::EditRole).toString()));
        }
        out << fields.join(QLatin1Char(',')) << '\n';
    }
    out.flush();
    if (!file.commit()) {
        if (error != nullptr) {
            *error = StudioUi::tr("无法写入 %1：%2").arg(path, file.errorString());
        }
        return false;
    }
    return true;
}

QString RecordGrid::selectionText() const {
    QModelIndexList indexes = m_view->selectionModel()->selectedIndexes();
    if (indexes.isEmpty()) {
        return QString();
    }
    std::sort(indexes.begin(), indexes.end(), [](const QModelIndex &a, const QModelIndex &b) {
        return a.row() != b.row() ? a.row() < b.row() : a.column() < b.column();
    });
    QStringList lines;
    QStringList cells;
    int row = indexes.first().row();
    for (int i = 0; i < indexes.size(); ++i) {
        if (indexes.at(i).row() != row) {
            lines.append(cells.join(QLatin1Char('\t')));
            cells.clear();
            row = indexes.at(i).row();
        }
        cells.append(indexes.at(i).data(Qt::EditRole).toString());
    }
    lines.append(cells.join(QLatin1Char('\t')));
    return lines.join(QLatin1Char('\n'));
}

void RecordGrid::pasteText(const QString &text) {
    const QModelIndex start = m_view->currentIndex();
    if (!m_model->isEditable() || !start.isValid() || text.isEmpty()) {
        return;
    }
    QStringList rows = text.split(QLatin1Char('\n'));
    if (!rows.isEmpty() && rows.last().isEmpty()) {
        rows.removeLast();
    }
    // 只复制了一个值、选中了好几格：选中的格都填这个值（像表格软件那样批量填一列）。
    const QModelIndexList selected = m_view->selectionModel()->selectedIndexes();
    if (rows.size() == 1 && !rows.first().contains(QLatin1Char('\t')) && selected.size() > 1) {
        setCells(m_view, selected, rows.first().trimmed(), m_undo, StudioUi::tr("粘贴到 %1 格"));
        return;
    }
    m_undo->beginMacro(StudioUi::tr("粘贴"));
    for (int r = 0; r < rows.size() && start.row() + r < m_proxy->rowCount(); ++r) {
        const QStringList cells = rows.at(r).split(QLatin1Char('\t'));
        for (int c = 0; c < cells.size() && start.column() + c < m_proxy->columnCount(); ++c) {
            m_proxy->setData(m_proxy->index(start.row() + r, start.column() + c),
                             cells.at(c).trimmed(), Qt::EditRole);
        }
    }
    m_undo->endMacro();
}

void RecordGrid::clearSelectedCells() {
    const QModelIndexList indexes = m_view->selectionModel()->selectedIndexes();
    if (!m_model->isEditable() || indexes.isEmpty()) {
        return;
    }
    setCells(m_view, indexes, QString(), m_undo, StudioUi::tr("剪切 %1 格"));
}

void RecordGrid::selectAll() {
    m_view->selectAll();
}

bool RecordGrid::focusKey(const QString &key) {
    const int line = m_buffer->findKey(key);
    if (line < 0) {
        return false;
    }
    int row = proxyRowOfLine(line);
    if (row < 0) {
        m_filterText->clear();
        row = proxyRowOfLine(line);
    }
    if (row < 0) {
        return false;
    }
    const QModelIndex index = m_proxy->index(row, 0);
    m_view->setCurrentIndex(index);
    m_view->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect |
                                                QItemSelectionModel::Rows);
    m_view->scrollTo(index);
    return true;
}

QString RecordGrid::currentKey() const {
    const QModelIndex current = m_view->currentIndex();
    const int line = current.isValid() ? lineOfProxyRow(current.row()) : -1;
    return line < 0 ? QString() : m_buffer->keyOf(line);
}

QList<int> RecordGrid::selectedLines() const {
    QList<int> lines;
    const QModelIndexList indexes = m_view->selectionModel()->selectedIndexes();
    for (int i = 0; i < indexes.size(); ++i) {
        const int line = lineOfProxyRow(indexes.at(i).row());
        if (line >= 0 && !lines.contains(line)) {
            lines.append(line);
        }
    }
    if (lines.isEmpty() && m_view->currentIndex().isValid()) {
        const int line = lineOfProxyRow(m_view->currentIndex().row());
        if (line >= 0) {
            lines.append(line);
        }
    }
    return lines;
}

void RecordGrid::onFilterChanged() {
    const int section = m_filterColumn->currentData().toInt();
    m_proxy->setFilterKeyColumn(section);
    m_proxy->setFilterFixedString(m_filterText->text().trimmed());
    updateCount();
}

void RecordGrid::updateCount() {
    const int shown = m_proxy->rowCount();
    const int total = m_model->rowCount();
    m_count->setText(shown == total ? StudioUi::tr("共 %1 条").arg(total)
                                    : StudioUi::tr("显示 %1 / 共 %2 条").arg(shown).arg(total));
}

QHash<QString, QString> RecordGrid::rowDefaults() const {
    return m_defaults;
}

void RecordGrid::setActivateHandler(const ActivateHandler &handler) {
    m_activateHandler = handler;
}

void RecordGrid::acceptDrops(const QString &mimeType, const DropHandler &handler) {
    m_dropMime = mimeType;
    m_dropHandler = handler;
    m_view->setAcceptDrops(true);
    m_view->viewport()->setAcceptDrops(true);
    m_view->viewport()->installEventFilter(this);
}

bool RecordGrid::eventFilter(QObject *watched, QEvent *event) {
    if (watched != m_view->viewport() || m_dropMime.isEmpty()) {
        return QWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        QDropEvent *drag = static_cast<QDropEvent *>(event);
        if (m_model->isEditable() && drag->mimeData()->hasFormat(m_dropMime)) {
            drag->acceptProposedAction();
        } else {
            drag->ignore();
        }
        return true;
    }
    case QEvent::Drop: {
        QDropEvent *drop = static_cast<QDropEvent *>(event);
        if (m_model->isEditable() && drop->mimeData()->hasFormat(m_dropMime) && m_dropHandler) {
            drop->acceptProposedAction();
            m_dropHandler(drop->mimeData()->data(m_dropMime));
        }
        return true;
    }
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

int RecordGrid::lineOfProxyRow(int row) const {
    const QModelIndex source = m_proxy->mapToSource(m_proxy->index(row, 0));
    return source.isValid() ? source.row() : -1;
}

int RecordGrid::proxyRowOfLine(int line) const {
    const QModelIndex proxy = m_proxy->mapFromSource(m_model->index(line, 0));
    return proxy.isValid() ? proxy.row() : -1;
}

}  // namespace studio
}  // namespace arp
