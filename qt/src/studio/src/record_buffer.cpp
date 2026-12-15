#include "arp/studio/record_buffer.h"

#include "column_labels.h"
#include "arp/studio/schema.h"
#include "studio_ui.h"

#include <QUndoCommand>

namespace arp {
namespace studio {

namespace {

class SetCellCommand : public QUndoCommand {
public:
    SetCellCommand(RecordBuffer *buffer, int index, int column, const QString &value,
                   QUndoCommand *parent)
        : QUndoCommand(parent),
          m_buffer(buffer),
          m_index(index),
          m_column(column),
          m_after(value),
          m_before(buffer->value(index, column)) {
        const TableDef *def = buffer->definition();
        const QString name = def == nullptr ? QString() : def->columns.at(column).name;
        setText(StudioUi::tr("修改%1").arg(columnLabel(name)));
    }

    void redo() override { m_buffer->setValue(m_index, m_column, m_after); }
    void undo() override { m_buffer->setValue(m_index, m_column, m_before); }

private:
    RecordBuffer *m_buffer;
    int m_index;
    int m_column;
    QString m_after;
    QString m_before;
};

class InsertLineCommand : public QUndoCommand {
public:
    InsertLineCommand(RecordBuffer *buffer, int at, const RecordRow &values, QUndoCommand *parent)
        : QUndoCommand(StudioUi::tr("新增行"), parent), m_buffer(buffer), m_at(at) {
        m_line.values = values;
    }

    void redo() override { m_buffer->insertLine(m_at, m_line); }
    void undo() override { m_line = m_buffer->takeLine(m_at); }

private:
    RecordBuffer *m_buffer;
    int m_at;
    RecordBuffer::Line m_line;
};

class RemoveLineCommand : public QUndoCommand {
public:
    RemoveLineCommand(RecordBuffer *buffer, int at, QUndoCommand *parent)
        : QUndoCommand(StudioUi::tr("删除行"), parent), m_buffer(buffer), m_at(at) {}

    void redo() override { m_line = m_buffer->takeLine(m_at); }
    void undo() override { m_buffer->insertLine(m_at, m_line); }

private:
    RecordBuffer *m_buffer;
    int m_at;
    RecordBuffer::Line m_line;
};

}  // namespace

RecordBuffer::RecordBuffer(StudioStore *store, const QString &table, const QString &filterColumn,
                           const QString &filterValue, QObject *parent)
    : QObject(parent), m_store(store), m_table(table) {
    if (!filterColumn.isEmpty()) {
        m_filterColumns.append(filterColumn);
        m_filterValues.append(filterValue);
    }
    reload();
}

void RecordBuffer::addFilter(const QString &column, const QString &value) {
    m_filterColumns.append(column);
    m_filterValues.append(value);
    reload();
}

void RecordBuffer::setRowFilter(const RowFilter &filter) {
    m_rowFilter = filter;
    reload();
}

QString RecordBuffer::table() const {
    return m_table;
}

const TableDef *RecordBuffer::definition() const {
    return findTable(m_table);
}

StudioStore *RecordBuffer::store() const {
    return m_store;
}

void RecordBuffer::reload() {
    m_lines.clear();
    m_loadedKeys.clear();
    QList<int> filters;
    for (int f = 0; f < m_filterColumns.size(); ++f) {
        filters.append(m_store->columnIndex(m_table, m_filterColumns.at(f)));
    }
    const int rows = m_store->rowCount(m_table);
    for (int r = 0; r < rows; ++r) {
        bool keep = true;
        for (int f = 0; keep && f < filters.size(); ++f) {
            keep = filters.at(f) >= 0 && sameKey(m_store->cell(m_table, r, filters.at(f)), m_filterValues.at(f));
        }
        if (keep && m_rowFilter) {
            keep = m_rowFilter(m_store, r);
        }
        if (!keep) {
            continue;
        }
        Line line;
        line.values = m_store->row(m_table, r);
        line.original = line.values;
        line.originalKey = m_store->primaryKeyOf(m_table, r);
        m_loadedKeys.append(line.originalKey);
        m_lines.append(line);
    }
    emit reloaded();
}

int RecordBuffer::count() const {
    return m_lines.size();
}

const RecordBuffer::Line &RecordBuffer::line(int index) const {
    return m_lines.at(index);
}

QString RecordBuffer::value(int index, int column) const {
    if (index < 0 || index >= m_lines.size() || column < 0 ||
        column >= m_lines.at(index).values.size()) {
        return QString();
    }
    return m_lines.at(index).values.at(column);
}

QString RecordBuffer::keyOf(int index) const {
    const TableDef *def = definition();
    return def == nullptr ? QString() : value(index, def->indexOf(def->primaryKey));
}

int RecordBuffer::findKey(const QString &key) const {
    for (int i = 0; i < m_lines.size(); ++i) {
        if (sameKey(keyOf(i), key)) {
            return i;
        }
    }
    return -1;
}

bool RecordBuffer::lineChanged(int index) const {
    const Line &item = m_lines.at(index);
    return item.originalKey.isEmpty() || item.values != item.original;
}

bool RecordBuffer::cellChanged(int index, int column) const {
    const Line &item = m_lines.at(index);
    return item.originalKey.isEmpty() || item.values.value(column) != item.original.value(column);
}

bool RecordBuffer::isModified() const {
    int kept = 0;
    for (int i = 0; i < m_lines.size(); ++i) {
        if (lineChanged(i)) {
            return true;
        }
        ++kept;
    }
    return kept != m_loadedKeys.size();
}

QStringList RecordBuffer::keys() const {
    QStringList result;
    for (int i = 0; i < m_lines.size(); ++i) {
        result.append(keyOf(i));
    }
    return result;
}

RecordRow RecordBuffer::newRow(const QHash<QString, QString> &defaults) const {
    RecordRow values = m_store->blankRow(m_table);
    const TableDef *def = definition();
    if (def == nullptr) {
        return values;
    }
    for (QHash<QString, QString>::const_iterator it = defaults.constBegin();
         it != defaults.constEnd(); ++it) {
        const int c = def->indexOf(it.key());
        if (c >= 0) {
            values[c] = it.value();
        }
    }
    values[def->indexOf(def->primaryKey)] = m_store->suggestId(m_table, keys());
    return values;
}

RecordRow RecordBuffer::copyRow(int index) const {
    RecordRow values = m_lines.at(index).values;
    const TableDef *def = definition();
    if (def != nullptr) {
        values[def->indexOf(def->primaryKey)] = m_store->suggestId(m_table, keys());
    }
    return values;
}

void RecordBuffer::setValue(int index, int column, const QString &value) {
    if (index < 0 || index >= m_lines.size()) {
        return;
    }
    m_lines[index].values[column] = value;
    emit cellUpdated(index, column);
}

void RecordBuffer::insertLine(int at, const Line &line) {
    const int pos = qBound(0, at, m_lines.size());
    emit aboutToInsert(pos);
    m_lines.insert(pos, line);
    emit inserted(pos);
}

RecordBuffer::Line RecordBuffer::takeLine(int at) {
    emit aboutToRemove(at);
    const Line taken = m_lines.at(at);
    m_lines.removeAt(at);
    emit removed(at);
    return taken;
}

/* 按过滤列新增的行挂在哪条上级记录下：点表按装置、间隔、厂站、一次设备过滤时，上级记录要还在。
 * 这几列以外的过滤列（端口、板卡……）不查。 */
RecordBuffer::Snapshot RecordBuffer::snapshot() const {
    Snapshot result;
    result.lines = m_lines;
    result.loadedKeys = m_loadedKeys;
    return result;
}

void RecordBuffer::restore(const Snapshot &snapshot) {
    m_lines = snapshot.lines;
    m_loadedKeys = snapshot.loadedKeys;
    for (int i = 0; i < m_lines.size(); ++i) {
        emit cellUpdated(i, -1);
    }
}

bool RecordBuffer::parentsPresent(QString *error) const {
    bool adding = false;
    for (int i = 0; i < m_lines.size() && !adding; ++i) {
        adding = m_lines.at(i).originalKey.isEmpty();
    }
    if (!adding) {
        return true;
    }
    static const char *const kParents[][2] = {{"UNITID", "RTUNITINFO"},
                                              {"BAYID", "CFGBAY"},
                                              {"SITEID", "CFGSITE"},
                                              {"EQUIPID", "CFGEQUIP"}};
    for (int f = 0; f < m_filterColumns.size(); ++f) {
        const QString value = m_filterValues.at(f).trimmed();
        if (value.isEmpty()) {
            continue;
        }
        for (size_t p = 0; p < sizeof(kParents) / sizeof(kParents[0]); ++p) {
            const QString column = QLatin1String(kParents[p][0]);
            const QString parent = QLatin1String(kParents[p][1]);
            if (m_filterColumns.at(f) != column || parent == m_table) {
                continue;
            }
            if (m_store->findRow(parent, column, value) < 0) {
                if (error != nullptr) {
                    *error = StudioUi::tr("所属%1 %2 已被删除，不能新增%3")
                                 .arg(tableLabel(parent), value, tableLabel(m_table));
                }
                return false;
            }
        }
    }
    return true;
}

int RecordBuffer::storeRowOf(const Line &line) const {
    const TableDef *def = definition();
    if (def == nullptr || line.originalKey.isEmpty()) {
        return -1;
    }
    return m_store->findRow(m_table, def->primaryKey, line.originalKey);
}

bool RecordBuffer::validateAll(QStringList *problems, QList<int> *lines) const {
    const TableDef *def = definition();
    bool ok = true;
    QStringList seen;
    for (int i = 0; i < m_lines.size(); ++i) {
        if (!lineChanged(i)) {
            seen.append(keyOf(i));
            continue;
        }
        QString error;
        /* 改了主键的行，原主键那一行不算重复；同事务内先删旧行再新增同主键行时，待删的旧行也不算撞号；
         * 副本里现有行之间由 seen 统一查重。 */
        int storeRow = storeRowOf(m_lines.at(i));
        const QString currentKey = keyOf(i);
        if (storeRow < 0 && def != nullptr) {
            bool wasLoadedInThisBuffer = false;
            for (int k = 0; k < m_loadedKeys.size(); ++k) {
                if (sameKey(m_loadedKeys.at(k), currentKey)) {
                    wasLoadedInThisBuffer = true;
                    break;
                }
            }
            if (wasLoadedInThisBuffer) {
                bool stillKeptAsOriginal = false;
                for (int j = 0; j < m_lines.size(); ++j) {
                    if (!m_lines.at(j).originalKey.isEmpty() &&
                        sameKey(m_lines.at(j).originalKey, currentKey)) {
                        stillKeptAsOriginal = true;
                        break;
                    }
                }
                if (!stillKeptAsOriginal) {
                    storeRow = m_store->findRow(m_table, def->primaryKey, currentKey);
                }
            }
        }
        bool valid = m_store->validate(m_table, m_lines.at(i).values, storeRow, nullptr, &error);
        if (valid) {
            for (int s = 0; s < seen.size(); ++s) {
                if (sameKey(seen.at(s), currentKey)) {
                    error = StudioUi::tr("主键 %1 在本页重复").arg(currentKey);
                    valid = false;
                    break;
                }
            }
        }
        seen.append(currentKey);
        if (!valid) {
            ok = false;
            if (problems != nullptr) {
                problems->append(keyOf(i) + QStringLiteral(": ") + error);
            }
            if (lines != nullptr) {
                lines->append(i);
            }
        }
    }
    return ok;
}

bool RecordBuffer::save(QString *error) {
    const TableDef *def = definition();
    if (def == nullptr) {
        return false;
    }
    QStringList problems;
    if (!validateAll(&problems, nullptr)) {
        if (error != nullptr) {
            *error = tableLabel(m_table) + QStringLiteral(" ") + problems.first();
        }
        return false;
    }
    /* 整次保存是一个事务：中途失败时库回滚、缓存重读，副本的记账也退回保存前，改动仍在副本里。 */
    const QVector<Line> linesBefore = m_lines;
    const QStringList keysBefore = m_loadedKeys;
    m_store->beginBatch();
    bool ok = true;
    /* 先删后改再增：改主键或复制行时不会和要删掉的旧行撞号。 */
    QStringList present;
    for (int i = 0; i < m_lines.size(); ++i) {
        present.append(m_lines.at(i).originalKey);
    }
    for (int k = m_loadedKeys.size() - 1; ok && k >= 0; --k) {
        const QString key = m_loadedKeys.at(k);
        if (present.contains(key)) {
            continue;
        }
        const int row = m_store->findRow(m_table, def->primaryKey, key);
        if (row >= 0 && !m_store->removeRow(m_table, row, error)) {
            ok = false;
            break;
        }
        m_loadedKeys.removeAt(k);
    }
    for (int i = 0; ok && i < m_lines.size(); ++i) {
        Line &item = m_lines[i];
        if (item.originalKey.isEmpty() || item.values == item.original) {
            continue;
        }
        const int row = storeRowOf(item);
        if (row < 0) {
            // 这一行在别处被删掉了：说清原因，不能悄悄当作保存成功，也不能留个空白的报错。
            const QString reason = StudioUi::tr("%1 %2 已被删除，改动不能保存")
                                       .arg(tableLabel(m_table), item.originalKey);
            if (error != nullptr) {
                *error = reason;
            }
            m_store->failBatch(reason);
            ok = false;
            break;
        }
        if (!m_store->updateRow(m_table, row, item.values, error)) {
            ok = false;
            break;
        }
        m_loadedKeys.replace(m_loadedKeys.indexOf(item.originalKey), keyOf(i));
        item.original = item.values;
        item.originalKey = keyOf(i);
    }
    if (ok) {
        QString missing;
        if (!parentsPresent(&missing)) {
            if (error != nullptr) {
                *error = missing;
            }
            m_store->failBatch(missing);
            ok = false;
        }
    }
    for (int i = 0; ok && i < m_lines.size(); ++i) {
        Line &item = m_lines[i];
        if (!item.originalKey.isEmpty()) {
            continue;
        }
        if (!m_store->insertRow(m_table, item.values, error)) {
            ok = false;
            break;
        }
        item.original = item.values;
        item.originalKey = keyOf(i);
        m_loadedKeys.append(item.originalKey);
    }
    ok = m_store->endBatch(error) && ok;
    if (!ok) {
        m_lines = linesBefore;
        m_loadedKeys = keysBefore;
    }
    for (int i = 0; i < m_lines.size(); ++i) {
        emit cellUpdated(i, -1);
    }
    return ok;
}

QUndoCommand *RecordBuffer::makeSetCell(RecordBuffer *buffer, int index, int column,
                                        const QString &value, QUndoCommand *parent) {
    return new SetCellCommand(buffer, index, column, value, parent);
}

QUndoCommand *RecordBuffer::makeInsert(RecordBuffer *buffer, int at, const RecordRow &values,
                                       QUndoCommand *parent) {
    return new InsertLineCommand(buffer, at, values, parent);
}

QUndoCommand *RecordBuffer::makeRemove(RecordBuffer *buffer, int at, QUndoCommand *parent) {
    return new RemoveLineCommand(buffer, at, parent);
}

}  // namespace studio
}  // namespace arp
