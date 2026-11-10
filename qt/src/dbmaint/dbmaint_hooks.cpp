#include "dbmaint_hooks.h"

#include "dbmaint_schema.h"
#include "dbmaint_sql.h"
#include "dbmaint_text.h"

namespace arp {
namespace dbmaint {

namespace {

bool setError(QString *errorMessage, const QString &text)
{
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

void setSummary(QString *summary, const QString &text)
{
    if (summary != 0) {
        *summary = text;
    }
}

void reportDone(ProgressSink *progress, const QString &text)
{
    if (progress != 0) {
        progress->report(1, 1, text);
    }
}

const TableSpec *configTable(const QString &table, QString *errorMessage)
{
    const TableSpec *spec = findTable(table);
    if (spec == 0 || (spec->role & TableRoleConfig) == 0) {
        setError(errorMessage, trLine("这张表不在配置库导入导出范围"));
        return 0;
    }
    return spec;
}

} // namespace

QString SchemaGapHooks::importModeLabel() const
{
    return trLine("回调桩：没有导入任务表，确认后不写库");
}

QString SchemaGapHooks::exportModeLabel() const
{
    return trLine("回调桩：没有导出任务表，确认后不写文件");
}

QString SchemaGapHooks::backupModeLabel() const
{
    return trLine("回调桩：没有应用级备份表，也不写恢复日志");
}

bool SchemaGapHooks::importRows(Session *session,
                                const QString &table,
                                const QStringList &columns,
                                const QVector<QVector<SqlValue> > &rows,
                                ProgressSink *progress,
                                QString *summary,
                                QString *errorMessage)
{
    Q_UNUSED(session);
    Q_UNUSED(table);
    Q_UNUSED(columns);
    Q_UNUSED(rows);
    Q_UNUSED(errorMessage);
    const QString text = trLine("没有导入任务表，回调桩未写库");
    reportDone(progress, text);
    setSummary(summary, text);
    return true;
}

bool SchemaGapHooks::exportTable(Session *session,
                                 const QString &table,
                                 const QString &filePath,
                                 ProgressSink *progress,
                                 QString *summary,
                                 QString *errorMessage)
{
    Q_UNUSED(session);
    Q_UNUSED(table);
    Q_UNUSED(filePath);
    Q_UNUSED(errorMessage);
    const QString text = trLine("没有导出任务表，回调桩未写文件");
    reportDone(progress, text);
    setSummary(summary, text);
    return true;
}

bool SchemaGapHooks::backup(Session *session,
                            const QString &note,
                            ProgressSink *progress,
                            QString *summary,
                            QString *errorMessage)
{
    Q_UNUSED(session);
    Q_UNUSED(note);
    Q_UNUSED(errorMessage);
    const QString text = trLine("没有应用级备份表，回调桩未写库");
    reportDone(progress, text);
    setSummary(summary, text);
    return true;
}

bool SchemaGapHooks::restore(Session *session,
                             const QString &note,
                             ProgressSink *progress,
                             QString *summary,
                             QString *errorMessage)
{
    Q_UNUSED(session);
    Q_UNUSED(note);
    Q_UNUSED(errorMessage);
    const QString text = trLine("没有恢复日志表，回调桩未写库");
    reportDone(progress, text);
    setSummary(summary, text);
    return true;
}

QString ConfigTableHooks::importModeLabel() const
{
    return trLine("写入已有配置表，不记录导入任务");
}

QString ConfigTableHooks::exportModeLabel() const
{
    return trLine("读取已有配置表并写本地文件，不记录导出任务");
}

bool ConfigTableHooks::importRows(Session *session,
                                  const QString &table,
                                  const QStringList &columns,
                                  const QVector<QVector<SqlValue> > &rows,
                                  ProgressSink *progress,
                                  QString *summary,
                                  QString *errorMessage)
{
    if (session == 0 || !session->isOpen()) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    const TableSpec *spec = configTable(table, errorMessage);
    if (spec == 0) {
        return false;
    }
    QVector<int> kinds;
    for (int i = 0; i < columns.size(); ++i) {
        const ColumnSpec *column = findColumn(*spec, columns.at(i));
        if (column == 0) {
            return setError(errorMessage, trLine("文件里有这张表没有的列"));
        }
        kinds.append(column->kind);
    }
    const int total = rows.size();
    for (int r = 0; r < total; ++r) {
        if (progress != 0 && progress->cancelled()) {
            return setError(errorMessage, trLine("已取消"));
        }
        if (rows.at(r).size() != columns.size()) {
            return setError(errorMessage, trLine("写入列和值的数量不一致"));
        }
        QString sql;
        if (!insertStatement(spec->sqlName, columns, kinds, rows.at(r), session->dialect(), &sql, errorMessage)) {
            return false;
        }
        if (!session->exec(sql, errorMessage)) {
            return setError(errorMessage,
                            trLine("已写入 %1 行后失败").arg(r) + QString::fromLatin1(" ") + (errorMessage ? *errorMessage : QString()));
        }
        if (progress != 0) {
            progress->report(r + 1, total, trLine("正在写入配置表"));
        }
    }
    setSummary(summary, trLine("已写入 %1 行").arg(total));
    return true;
}

bool ConfigTableHooks::exportTable(Session *session,
                                   const QString &table,
                                   const QString &filePath,
                                   ProgressSink *progress,
                                   QString *summary,
                                   QString *errorMessage)
{
    if (session == 0 || !session->isOpen()) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    const TableSpec *spec = configTable(table, errorMessage);
    if (spec == 0) {
        return false;
    }
    if (progress != 0) {
        progress->report(0, 1, trLine("正在读取配置表"));
    }
    QStringList columns;
    for (int i = 0; i < spec->columnCount; ++i) {
        columns.append(QString::fromLatin1(spec->columns[i].sqlName));
    }
    const QString sql = selectStatement(spec->sqlName, columns, QString());
    SqlResult result;
    if (!collectQuery(session, sql, &result, -1, errorMessage)) {
        return false;
    }
    if (result.columns.isEmpty()) {
        result.columns = columns;
    }
    if (!writeCsv(filePath, result.columns, result.rows, errorMessage)) {
        return false;
    }
    if (progress != 0) {
        progress->report(1, 1, trLine("正在写入文件"));
    }
    setSummary(summary, trLine("已导出 %1 行").arg(result.rows.size()));
    return true;
}

} // namespace dbmaint
} // namespace arp
