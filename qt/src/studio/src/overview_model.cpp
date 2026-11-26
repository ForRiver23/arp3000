#include "overview_model.h"

#include "arp/studio/record_buffer.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "cell_batch.h"
#include "studio_ui.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QUndoStack>

namespace arp {
namespace studio {

namespace {

/* 选项里 value 对应的文字；不在选项里时为空。 */
QString choiceTextOf(const QVector<ParamChoice> &choices, const QString &value) {
    for (int i = 0; i < choices.size(); ++i) {
        if (choices.at(i).value == value ||
            (!value.trimmed().isEmpty() && sameKey(choices.at(i).value, value))) {
            return choices.at(i).text;
        }
    }
    return QString();
}

}  // namespace

OverviewModel::OverviewModel(StudioStore *store, const QString &table, const QString &filterColumn,
                             const QString &filterValue, const QVector<OverviewColumn> &columns,
                             QObject *parent)
    : QAbstractTableModel(parent),
      m_store(store),
      m_columns(columns),
      m_buffer(new RecordBuffer(store, table, filterColumn, filterValue, this)),
      m_undo(nullptr),
      m_editable(false) {
    connect(m_buffer, &RecordBuffer::cellUpdated, this, [this](int line, int) {
        if (line >= 0 && line < rowCount()) {
            emit dataChanged(index(line, 0), index(line, columnCount() - 1));
        }
    });
}

void OverviewModel::setEditable(bool editable) {
    m_editable = editable;
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    }
}

void OverviewModel::reload() {
    if (m_buffer->isModified()) {
        return;
    }
    beginResetModel();
    m_buffer->reload();
    endResetModel();
}

int OverviewModel::sectionOf(const QString &name) const {
    for (int i = 0; i < m_columns.size(); ++i) {
        if (m_columns.at(i).spec.column == name) {
            return i;
        }
    }
    return -1;
}

QString OverviewModel::rawAt(int row, const QString &column) const {
    const TableDef *def = m_buffer->definition();
    const int c = def == nullptr ? -1 : def->indexOf(column);
    if (row < 0 || row >= m_buffer->count() || c < 0) {
        return QString();
    }
    return m_buffer->value(row, c);
}

QString OverviewModel::keyAt(int row) const {
    return row < 0 || row >= m_buffer->count() ? QString() : m_buffer->keyOf(row);
}

int OverviewModel::rowOfKey(const QString &key) const {
    for (int i = 0; i < m_buffer->count(); ++i) {
        if (sameKey(m_buffer->keyOf(i), key)) {
            return i;
        }
    }
    return -1;
}

QVector<ParamChoice> OverviewModel::choicesAt(int row, int section) const {
    if (section < 0 || section >= m_columns.size()) {
        return QVector<ParamChoice>();
    }
    const OverviewColumn &column = m_columns.at(section);
    if (column.choices) {
        return column.choices(keyAt(row));
    }
    if (column.spec.kind == ParamKind::Choice) {
        return choicesOf(column.spec, m_store);
    }
    return QVector<ParamChoice>();
}

QString OverviewModel::displayAt(int row, int section) const {
    const OverviewColumn &column = m_columns.at(section);
    const QString raw = rawAt(row, column.spec.column);
    if (column.display) {
        return column.display(raw);
    }
    if (!column.choices && column.spec.kind != ParamKind::Choice) {
        return raw;
    }
    const QString text = choiceTextOf(choicesAt(row, section), raw);
    if (!text.isEmpty() || raw.trimmed().isEmpty()) {
        return text;
    }
    return StudioUi::tr("%1（不在选项中）").arg(raw);
}

bool OverviewModel::numeric(int section) const {
    const OverviewColumn &column = m_columns.at(section);
    if (column.display || column.choices || column.spec.kind == ParamKind::Choice) {
        return false;
    }
    const TableDef *def = m_buffer->definition();
    const int c = def == nullptr ? -1 : def->indexOf(column.spec.column);
    return c >= 0 && def->columns.at(c).kind == ColumnKind::Number;
}

QStringList OverviewModel::problems() const {
    QStringList found;
    const TableDef *def = m_buffer->definition();
    for (int row = 0; def != nullptr && row < m_buffer->count(); ++row) {
        if (!m_buffer->lineChanged(row)) {
            continue;
        }
        for (int s = 0; s < m_columns.size(); ++s) {
            const int c = def->indexOf(m_columns.at(s).spec.column);
            if (c < 0 || !m_buffer->cellChanged(row, c)) {
                continue;
            }
            const QString problem =
                checkParam(m_columns.at(s).spec, m_buffer->table(), m_buffer->value(row, c));
            if (!problem.isEmpty()) {
                found.append(StudioUi::tr("第 %1 行：%2").arg(row + 1).arg(problem));
            }
        }
    }
    return found;
}

int OverviewModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_buffer->count();
}

int OverviewModel::columnCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_columns.size();
}

Qt::ItemFlags OverviewModel::flags(const QModelIndex &index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags result = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (m_editable && m_undo != nullptr && m_columns.at(index.column()).editable) {
        result |= Qt::ItemIsEditable;
    }
    return result;
}

QVariant OverviewModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= rowCount() || index.column() >= m_columns.size()) {
        return QVariant();
    }
    if (role == Qt::DisplayRole) {
        return displayAt(index.row(), index.column());
    }
    if (role == Qt::EditRole) {
        return rawAt(index.row(), m_columns.at(index.column()).spec.column);
    }
    if (role == Qt::TextAlignmentRole && numeric(index.column())) {
        return int(Qt::AlignRight | Qt::AlignVCenter);
    }
    return QVariant();
}

bool OverviewModel::setData(const QModelIndex &index, const QVariant &value, int role) {
    if (!index.isValid() || role != Qt::EditRole || !(flags(index) & Qt::ItemIsEditable)) {
        return false;
    }
    const int c = m_buffer->definition()->indexOf(m_columns.at(index.column()).spec.column);
    const QString text = value.toString().trimmed();
    if (c < 0 || text == m_buffer->value(index.row(), c)) {
        return false;
    }
    m_undo->push(RecordBuffer::makeSetCell(m_buffer, index.row(), c, text));
    return true;
}

QVariant OverviewModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation == Qt::Vertical) {
        return role == Qt::DisplayRole ? QVariant(section + 1) : QVariant();
    }
    if (section < 0 || section >= m_columns.size()) {
        return QVariant();
    }
    if (role == Qt::DisplayRole) {
        return m_columns.at(section).spec.label;
    }
    if (role == Qt::ToolTipRole) {
        return m_columns.at(section).spec.column;
    }
    return QVariant();
}

OverviewDelegate::OverviewDelegate(const ChoicesOf &choicesOf, const SingleCell &singleCell,
                                   QAbstractItemView *view, QUndoStack *undo, QObject *parent)
    : QStyledItemDelegate(parent),
      m_choicesOf(choicesOf),
      m_singleCell(singleCell),
      m_view(view),
      m_undo(undo) {}

QWidget *OverviewDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                                        const QModelIndex &index) const {
    const QVector<ParamChoice> choices = m_choicesOf(index);
    if (choices.isEmpty()) {
        return QStyledItemDelegate::createEditor(parent, option, index);
    }
    QComboBox *box = new QComboBox(parent);
    for (int i = 0; i < choices.size(); ++i) {
        box->addItem(choices.at(i).text, choices.at(i).value);
    }
    return box;
}

/* 下拉按现在的值选中；空值按 0（库里 NUMBER 列空着就是没配）。 */
void OverviewDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const {
    QComboBox *box = qobject_cast<QComboBox *>(editor);
    if (box == nullptr) {
        QStyledItemDelegate::setEditorData(editor, index);
        return;
    }
    const QString value = index.data(Qt::EditRole).toString().trimmed();
    const QString wanted = value.isEmpty() ? QStringLiteral("0") : value;
    for (int i = 0; i < box->count(); ++i) {
        if (sameKey(box->itemData(i).toString(), wanted)) {
            box->setCurrentIndex(i);
            return;
        }
    }
}

void OverviewDelegate::setModelData(QWidget *editor, QAbstractItemModel *,
                                    const QModelIndex &index) const {
    if (m_singleCell && m_singleCell(index)) {
        setCells(m_view, QModelIndexList() << index, editorValue(editor), m_undo, QString());
        return;
    }
    commitToColumnSelection(m_view, index, editorValue(editor), m_undo);
}

void followStore(const StudioStore *store, RecordBuffer *buffer) {
    const TableDef *def = buffer->definition();
    for (int i = 0; def != nullptr && i < buffer->count(); ++i) {
        if (!buffer->lineChanged(i)) {
            continue;
        }
        const int row = store->findRow(buffer->table(), def->primaryKey, buffer->keyOf(i));
        for (int c = 0; row >= 0 && c < def->columns.size(); ++c) {
            const QString now = store->cell(buffer->table(), row, def->columns.at(c).name);
            if (!buffer->cellChanged(i, c) && buffer->value(i, c) != now) {
                buffer->setValue(i, c, now);
            }
        }
    }
}

bool saveOverviewBuffer(StudioStore *store, RecordBuffer *buffer, QString *error) {
    if (!buffer->isModified()) {
        return true;
    }
    followStore(store, buffer);
    const RecordBuffer::Snapshot before = buffer->snapshot();
    store->beginBatch();
    bool ok = buffer->save(error);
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
        buffer->restore(before);
    }
    return ok;
}

}  // namespace studio
}  // namespace arp
