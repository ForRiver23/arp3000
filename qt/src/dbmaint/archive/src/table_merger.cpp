#include "table_merger.h"

#include "archive_format.h"
#include "arp/dbmaint/table_titles.h"
#include "table_io.h"

#include <QDateTime>

#include <cmath>

namespace arp {
namespace dbmaint {

namespace {

const int kMaxProblems = 20;

QString dateText(const QString &text) {
    QString out = text.trimmed();
    if (out.size() >= 19 && (out.at(10) == QLatin1Char('T') || out.at(10) == QLatin1Char(' '))) {
        out = out.left(19);
        out[10] = QLatin1Char(' ');
    }
    return out;
}

bool parsesAsDate(const QString &text) {
    const QString canonical = dateText(text);
    return QDateTime::fromString(canonical, QStringLiteral("yyyy-MM-dd HH:mm:ss")).isValid() ||
           QDateTime::fromString(canonical, QStringLiteral("yyyy-MM-dd")).isValid();
}

/* 数值按值比较（「1」与「1.0000000000」、原生整数与归档文本相同），日期按规范写法比较，其余按字节。 */
bool sameValue(const CatalogColumn &column, const DbValue &a, const DbValue &b) {
    if (a.isNull() || b.isNull()) {
        return a.isNull() && b.isNull();
    }
    if (a.isBytes() || b.isBytes()) {
        return a.isBytes() && b.isBytes() && a.data == b.data;
    }
    if (a.kind == b.kind) {
        if (a.isInteger()) {
            return a.integer == b.integer;
        }
        if (a.isReal()) {
            return a.real == b.real;
        }
        if (a.data == b.data) {
            return true;
        }
    }
    if (column.type == ColumnTypeNumber || column.type == ColumnTypeFloat) {
        qint64 ia = 0;
        qint64 ib = 0;
        if (a.readInteger(&ia) && b.readInteger(&ib)) {
            return ia == ib;
        }
        double x = 0.0;
        double y = 0.0;
        if (a.readReal(&x) && b.readReal(&y) && std::isfinite(x) && std::isfinite(y)) {
            return x == y;
        }
        return false;
    }
    if (column.type == ColumnTypeDate) {
        return dateText(a.text()) == dateText(b.text());
    }
    return a.text() == b.text();
}

}  // namespace

TableMerger::TableMerger(arp::db::Database *db, Dialect dialect, const CatalogTable &table, ConflictPolicy policy,
                         bool apply)
    : m_db(db), m_dialect(dialect), m_table(table), m_policy(policy), m_apply(apply) {
    m_preview.table = tableName(table);
    m_title = tableTitle(tableName(table));
}

void TableMerger::problem(const QString &text) {
    ++m_preview.problemCount;
    if (m_preview.problems.size() < kMaxProblems) {
        m_preview.problems.append(text);
    }
}

bool TableMerger::start(const QStringList &fileColumns, const QString &replaceWhere,
                        const QList<DbParam> &replaceParams, QString *errorMessage) {
    m_columns.clear();
    for (int i = 0; i < fileColumns.size(); ++i) {
        const int index = columnIndex(m_table, fileColumns.at(i));
        if (index < 0) {
            return fail(errorMessage, QString::fromUtf8("%1：文件第 %2 列在库结构里没有").arg(m_title).arg(i + 1));
        }
        if (m_columns.contains(index)) {
            return fail(errorMessage, QString::fromUtf8("%1：文件第 %2 列与前面的列重复").arg(m_title).arg(i + 1));
        }
        m_columns.append(index);
    }
    for (int c = 0; c < m_table.columnCount; ++c) {
        if (m_table.columns[c].notNull && !m_columns.contains(c)) {
            problem(QString::fromUtf8("缺少不能为空的列（库结构第 %1 列）").arg(c + 1));
        }
    }
    m_keyColumns = primaryKeyIndexes(m_table);
    m_keyPositions.clear();
    for (int i = 0; i < m_keyColumns.size(); ++i) {
        const int position = m_columns.indexOf(m_keyColumns.at(i));
        if (position < 0) {
            problem(QString::fromUtf8("缺少主键列（库结构第 %1 列）").arg(m_keyColumns.at(i) + 1));
        }
        m_keyPositions.append(position);
    }
    m_valuePositions.clear();
    for (int i = 0; i < m_columns.size(); ++i) {
        if (!m_keyColumns.contains(m_columns.at(i))) {
            m_valuePositions.append(i);
        }
    }
    m_preview.hasPrimaryKey = !m_keyColumns.isEmpty();
    if (m_apply && m_preview.problemCount > 0) {
        return fail(errorMessage, QString::fromUtf8("%1：%2").arg(m_title, m_preview.problems.first()));
    }
    if (m_apply && m_policy == ConflictPolicy::Replace) {
        qint64 removed = 0;
        if (!m_db->execParams(deleteSql(m_dialect, m_table, replaceWhere), replaceParams, &removed, errorMessage)) {
            const QString reason = errorMessage != nullptr ? *errorMessage : QString();
            return fail(errorMessage, QString::fromUtf8("清除%1原有的行失败: %2").arg(m_title, reason));
        }
        m_deleted = removed > 0 ? removed : 0;
    }
    return true;
}

bool TableMerger::validate(const DbRow &row) {
    const qint64 line = m_preview.fileRows;
    if (row.size() != m_columns.size()) {
        problem(QString::fromUtf8("第 %1 行有 %2 个值，应为 %3 个").arg(line).arg(row.size()).arg(m_columns.size()));
        return false;
    }
    bool ok = true;
    for (int i = 0; i < row.size(); ++i) {
        const CatalogColumn &column = m_table.columns[m_columns.at(i)];
        const DbValue &value = row.at(i);
        QString issue;
        if (value.isNull()) {
            if (column.notNull) {
                issue = QString::fromUtf8("不能为空");
            }
        } else if (column.type == ColumnTypeBlob) {
            if (!value.isBytes()) {
                issue = QString::fromUtf8("应为二进制内容");
            }
        } else if (value.isBytes()) {
            issue = QString::fromUtf8("应为文本");
        } else if (column.type == ColumnTypeNumber || column.type == ColumnTypeFloat) {
            if (value.isInteger()) {
                // 原生整数已合法
            } else {
                double number = 0.0;
                if (!value.readReal(&number) || !std::isfinite(number)) {
                    issue = QString::fromUtf8("不是数值：%1").arg(value.text().left(40));
                } else if (column.scale == 0 && column.precision > 0) {
                    qint64 exactInt = 0;
                    if (!value.readInteger(&exactInt)) {
                        issue = QString::fromUtf8("应为整数：%1").arg(value.text().left(40));
                    }
                }
            }
        } else if (column.type == ColumnTypeDate) {
            if (!parsesAsDate(value.text())) {
                issue = QString::fromUtf8("不是日期时间：%1").arg(value.text().left(40));
            }
        } else if (column.type == ColumnTypeText) {
            const int byteCount = value.isText() ? value.data.size() : value.text().toUtf8().size();
            if (byteCount > column.size) {
                issue = QString::fromUtf8("超过 %1 字节").arg(column.size);
            }
        } else if (column.type == ColumnTypeNText && value.text().size() > column.size) {
            issue = QString::fromUtf8("超过 %1 个字").arg(column.size);
        }
        if (!issue.isEmpty()) {
            problem(QString::fromUtf8("第 %1 行第 %2 列：%3").arg(line).arg(i + 1).arg(issue));
            ok = false;
        }
    }
    return ok;
}

QList<DbParam> TableMerger::params(const DbRow &row, const QVector<int> &filePositions) const {
    QList<DbParam> out;
    for (int i = 0; i < filePositions.size(); ++i) {
        const int position = filePositions.at(i);
        out.append(paramFor(m_dialect, m_table.columns[m_columns.at(position)], row.at(position)));
    }
    return out;
}

bool TableMerger::lookup(const DbRow &row, bool *exists, bool *same, QString *errorMessage) {
    *exists = false;
    *same = false;
    if (m_keyColumns.isEmpty() || m_keyPositions.contains(-1)) {
        return true;
    }
    QList<DbRow> found;
    const QString sql = selectSql(m_dialect, m_table, m_columns, keyCondition(m_dialect, m_table, m_keyColumns), false);
    if (!m_db->queryRows(sql, params(row, m_keyPositions), &found, errorMessage)) {
        const QString reason = errorMessage != nullptr ? *errorMessage : QString();
        return fail(errorMessage, QString::fromUtf8("查%1已有的行失败: %2").arg(m_title, reason));
    }
    if (found.isEmpty()) {
        return true;
    }
    *exists = true;
    DbRow current = found.first();
    normalizeRow(m_table, m_columns, &current);
    *same = true;
    for (int i = 0; i < m_columns.size() && *same; ++i) {
        *same = sameValue(m_table.columns[m_columns.at(i)], current.at(i), row.at(i));
    }
    return true;
}

bool TableMerger::insertRow(const DbRow &row, QString *errorMessage) {
    QVector<int> positions;
    for (int i = 0; i < m_columns.size(); ++i) {
        positions.append(i);
    }
    qint64 affected = 0;
    if (!m_db->execParams(insertSql(m_dialect, m_table, m_columns), params(row, positions), &affected, errorMessage)) {
        const QString reason = errorMessage != nullptr ? *errorMessage : QString();
        return fail(errorMessage, QString::fromUtf8("写%1的第 %2 行失败: %3")
                                      .arg(m_title)
                                      .arg(m_preview.fileRows)
                                      .arg(reason));
    }
    ++m_inserted;
    return true;
}

bool TableMerger::updateRow(const DbRow &row, QString *errorMessage) {
    if (m_valuePositions.isEmpty()) {
        ++m_skipped;
        return true;
    }
    QVector<int> setColumns;
    for (int i = 0; i < m_valuePositions.size(); ++i) {
        setColumns.append(m_columns.at(m_valuePositions.at(i)));
    }
    QList<DbParam> values = params(row, m_valuePositions);
    values.append(params(row, m_keyPositions));
    qint64 affected = 0;
    if (!m_db->execParams(updateSql(m_dialect, m_table, setColumns, m_keyColumns), values, &affected, errorMessage)) {
        const QString reason = errorMessage != nullptr ? *errorMessage : QString();
        return fail(errorMessage, QString::fromUtf8("更新%1的第 %2 行失败: %3")
                                      .arg(m_title)
                                      .arg(m_preview.fileRows)
                                      .arg(reason));
    }
    ++m_updated;
    return true;
}

bool TableMerger::add(const DbRow &input, QString *errorMessage) {
    ++m_preview.fileRows;
    DbRow row = input;
    if (row.size() == m_columns.size()) {
        normalizeRow(m_table, m_columns, &row);
    }
    if (!validate(row)) {
        return m_apply ? fail(errorMessage, QString::fromUtf8("%1：%2").arg(m_title, m_preview.problems.last()))
                       : true;
    }
    if (!m_keyColumns.isEmpty() && !m_keyPositions.contains(-1)) {
        QByteArray key;
        DbRow keyRow;
        for (int i = 0; i < m_keyPositions.size(); ++i) {
            keyRow.append(row.at(m_keyPositions.at(i)));
        }
        format::appendRow(&key, keyRow);
        if (m_seenKeys.contains(key)) {
            ++m_preview.duplicateKeys;
            problem(QString::fromUtf8("第 %1 行的主键与前面的行重复").arg(m_preview.fileRows));
            if (m_apply) {
                return fail(errorMessage,
                            QString::fromUtf8("%1：%2").arg(m_title, m_preview.problems.last()));
            }
        }
        m_seenKeys.insert(key);
    }
    bool exists = false;
    bool same = false;
    if (!lookup(row, &exists, &same, errorMessage)) {
        return false;
    }
    if (!exists) {
        ++m_preview.newRows;
    } else if (same) {
        ++m_preview.sameRows;
    } else {
        ++m_preview.differentRows;
    }
    if (!m_apply) {
        return true;
    }
    if (!exists) {
        return insertRow(row, errorMessage);
    }
    if (same) {
        ++m_skipped;
        return true;
    }
    switch (m_policy) {
    case ConflictPolicy::Skip:
        ++m_skipped;
        return true;
    case ConflictPolicy::Overwrite:
        return updateRow(row, errorMessage);
    case ConflictPolicy::Stop:
    case ConflictPolicy::Replace:
    default:
        return fail(errorMessage, QString::fromUtf8("%1第 %2 行与库里同编号的行内容不同，导入已停止，没有写入任何数据")
                                      .arg(m_title)
                                      .arg(m_preview.fileRows));
    }
}

}  // namespace dbmaint
}  // namespace arp
