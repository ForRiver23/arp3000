#include "record_model.h"

#include "column_labels.h"
#include "field_rules.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "studio_ui.h"

#include <QFont>
#include <QUndoStack>

namespace arp {
namespace studio {

RecordModel::RecordModel(RecordBuffer *buffer, QUndoStack *undo, QObject *parent)
    : QAbstractTableModel(parent), m_buffer(buffer), m_undo(undo), m_editable(false) {
    resetColumns(QStringList());
    connect(buffer, &RecordBuffer::cellUpdated, this, &RecordModel::onCellUpdated);
    connect(buffer, &RecordBuffer::aboutToInsert, this, &RecordModel::onAboutToInsert);
    connect(buffer, &RecordBuffer::inserted, this, &RecordModel::onInserted);
    connect(buffer, &RecordBuffer::aboutToRemove, this, &RecordModel::onAboutToRemove);
    connect(buffer, &RecordBuffer::removed, this, &RecordModel::onRemoved);
    connect(buffer, &RecordBuffer::reloaded, this, &RecordModel::onReloaded);
}

RecordBuffer *RecordModel::buffer() const {
    return m_buffer;
}

void RecordModel::setEditable(bool editable) {
    if (m_editable == editable) {
        return;
    }
    beginResetModel();
    m_editable = editable;
    endResetModel();
}

bool RecordModel::isEditable() const {
    return m_editable;
}

void RecordModel::setColumns(const QStringList &columns, const QHash<QString, QString> &titles) {
    beginResetModel();
    resetColumns(columns);
    m_titles = titles;
    endResetModel();
}

void RecordModel::setColumnNotes(const QHash<QString, QString> &notes) {
    m_notes = notes;
}

void RecordModel::resetColumns(const QStringList &columns) {
    m_columns.clear();
    const TableDef *def = m_buffer->definition();
    if (def == nullptr) {
        return;
    }
    if (columns.isEmpty()) {
        for (int i = 0; i < def->columns.size(); ++i) {
            if (def->columns.at(i).kind != ColumnKind::Blob) {
                m_columns.append(i);
            }
        }
        return;
    }
    for (int i = 0; i < columns.size(); ++i) {
        const int c = def->indexOf(columns.at(i));
        if (c >= 0 && def->columns.at(c).kind != ColumnKind::Blob && !m_columns.contains(c)) {
            m_columns.append(c);
        }
    }
}

int RecordModel::tableColumn(int section) const {
    return section >= 0 && section < m_columns.size() ? m_columns.at(section) : -1;
}

int RecordModel::sectionOf(const QString &column) const {
    const TableDef *def = m_buffer->definition();
    const int c = def == nullptr ? -1 : def->indexOf(column);
    return m_columns.indexOf(c);
}

QString RecordModel::columnName(int section) const {
    const TableDef *def = m_buffer->definition();
    const int c = tableColumn(section);
    return def == nullptr || c < 0 ? QString() : def->columns.at(c).name;
}

int RecordModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_buffer->count();
}

int RecordModel::columnCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_columns.size();
}

QVariant RecordModel::data(const QModelIndex &index, int role) const {
    const TableDef *def = m_buffer->definition();
    if (!index.isValid() || def == nullptr || index.row() >= m_buffer->count()) {
        return QVariant();
    }
    const int c = tableColumn(index.column());
    const ColumnDef &column = def->columns.at(c);
    const QString stored = m_buffer->value(index.row(), c);
    switch (role) {
    case Qt::DisplayRole:
        if (m_choices.contains(c)) {
            const QVector<ParamChoice> &choices = m_choices[c];
            for (int i = 0; i < choices.size(); ++i) {
                if (choices.at(i).value == stored ||
                    (!stored.isEmpty() && sameKey(choices.at(i).value, stored))) {
                    return choices.at(i).text;
                }
            }
            // 不在选项里的空白值（如 EQUIPID 的 0）就是没关联。
            if (!stored.isEmpty() && stored == blankValue(column)) {
                return StudioUi::tr("（无）");
            }
        }
        return presentationText(column, m_buffer->table(), stored);
    case Qt::ToolTipRole: {
        const QString note = m_notes.value(columnName(index.column()));
        return note.isEmpty() ? QVariant() : QVariant(note);
    }
    case Qt::EditRole:
        return stored;
    case Qt::FontRole:
        if (m_buffer->cellChanged(index.row(), c)) {
            QFont font;
            font.setBold(true);
            return font;
        }
        return QVariant();
    case Qt::TextAlignmentRole:
        return column.kind == ColumnKind::Number ? int(Qt::AlignRight | Qt::AlignVCenter)
                                                 : int(Qt::AlignLeft | Qt::AlignVCenter);
    default:
        return QVariant();
    }
}

bool RecordModel::setData(const QModelIndex &index, const QVariant &value, int role) {
    if (!index.isValid() || role != Qt::EditRole || !(flags(index) & Qt::ItemIsEditable)) {
        return false;
    }
    const int c = tableColumn(index.column());
    const QString text = value.toString().trimmed();
    if (text == m_buffer->value(index.row(), c)) {
        return false;
    }
    m_undo->push(RecordBuffer::makeSetCell(m_buffer, index.row(), c, text));
    return true;
}

void RecordModel::setChoices(const QString &column, const QVector<ParamChoice> &choices) {
    const TableDef *def = m_buffer->definition();
    const int c = def == nullptr ? -1 : def->indexOf(column);
    if (c < 0) {
        return;
    }
    m_choices.insert(c, choices);
    const int section = m_columns.indexOf(c);
    if (section >= 0 && rowCount() > 0) {
        emit dataChanged(index(0, section), index(rowCount() - 1, section));
    }
}

bool RecordModel::hasChoices(int section) const { return m_choices.contains(tableColumn(section)); }

QVector<ParamChoice> RecordModel::choicesAt(int section) const {
    return m_choices.value(tableColumn(section));
}

QString RecordModel::blankValueAt(int section) const {
    const int c = tableColumn(section);
    const TableDef *def = m_buffer->definition();
    return def == nullptr || c < 0 ? QString() : blankValue(def->columns.at(c));
}

QVariant RecordModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation == Qt::Vertical) {
        return role == Qt::DisplayRole ? QVariant(section + 1) : QVariant();
    }
    const QString name = columnName(section);
    if (role == Qt::DisplayRole) {
        return m_titles.value(name, columnLabel(name));
    }
    if (role == Qt::ToolTipRole) {
        return name;
    }
    return QVariant();
}

Qt::ItemFlags RecordModel::flags(const QModelIndex &index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags result = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    const TableDef *def = m_buffer->definition();
    const QString name = columnName(index.column());
    /* 已保存的行不改主键：主键改了等于换一条记录，用「复制行」再删旧行。 */
    const bool keyLocked = def != nullptr && name == def->primaryKey &&
                           !m_buffer->line(index.row()).originalKey.isEmpty();
    if (m_editable && !keyLocked && !isPasswordColumn(m_buffer->table(), name)) {
        result |= Qt::ItemIsEditable;
    }
    return result;
}

void RecordModel::onCellUpdated(int index, int column) {
    if (column < 0) {
        emit dataChanged(this->index(index, 0), this->index(index, columnCount() - 1));
        return;
    }
    const int section = m_columns.indexOf(column);
    if (section >= 0) {
        emit dataChanged(this->index(index, section), this->index(index, section));
    }
}

void RecordModel::onAboutToInsert(int at) {
    beginInsertRows(QModelIndex(), at, at);
}

void RecordModel::onInserted(int at) {
    Q_UNUSED(at);
    endInsertRows();
}

void RecordModel::onAboutToRemove(int at) {
    beginRemoveRows(QModelIndex(), at, at);
}

void RecordModel::onRemoved(int at) {
    Q_UNUSED(at);
    endRemoveRows();
}

void RecordModel::onReloaded() {
    beginResetModel();
    endResetModel();
}

}  // namespace studio
}  // namespace arp
