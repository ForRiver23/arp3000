#include "dbmaint_service.h"

#include "dbmaint_schema.h"
#include "dbmaint_sql.h"
#include "dbmaint_text.h"

namespace arp {
namespace dbmaint {

namespace {

const int kPreviewLimit = 200;
const int kHistoryLimit = 500;

bool setError(QString *errorMessage, const QString &text)
{
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

bool queryCount(Session *session, const QString &sql, int *count, QString *errorMessage)
{
    SqlResult result;
    if (!collectQuery(session, sql, &result, 2, errorMessage)) {
        return false;
    }
    if (result.rows.size() != 1 || result.rows.at(0).isEmpty() || result.rows.at(0).at(0).isNull) {
        return setError(errorMessage, trLine("计数结果无效"));
    }
    bool ok = false;
    const int value = result.rows.at(0).at(0).text.toInt(&ok);
    if (!ok || value < 0) {
        return setError(errorMessage, trLine("计数结果无效"));
    }
    if (count != 0) {
        *count = value;
    }
    return true;
}

QString idWhere(const QString &id)
{
    return QString::fromLatin1("\"ID\" = ") + id;
}

bool requireOneRow(Session *session, const QString &table, const QString &id, QString *errorMessage)
{
    if (!isIntegerText(id)) {
        return setError(errorMessage, trLine("编号无效"));
    }
    const QString sql = countStatement(table, idWhere(id));
    int count = 0;
    if (!queryCount(session, sql, &count, errorMessage)) {
        return false;
    }
    if (count != 1) {
        return setError(errorMessage, trLine("没有这条可更新的记录"));
    }
    return true;
}

QString cellText(const SqlResult &result, int row, const QString &column)
{
    int index = -1;
    for (int i = 0; i < result.columns.size(); ++i) {
        if (result.columns.at(i).compare(column, Qt::CaseInsensitive) == 0) {
            index = i;
            break;
        }
    }
    if (index < 0 || row < 0 || row >= result.rows.size() || index >= result.rows.at(row).size()) {
        return QString();
    }
    const SqlValue value = result.rows.at(row).at(index);
    if (value.isNull) {
        return QString();
    }
    return value.text;
}

bool sessionReady(Session *session, QString *errorMessage)
{
    if (session == 0 || !session->isOpen()) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    return true;
}

QString cleanupWhere(const CleanupSpec &spec, const QString &cutoff, SqlDialect dialect)
{
    if (spec.kind == CleanupCatalogOnly || spec.timeColumn == 0 || spec.timeColumn[0] == '\0') {
        return QString();
    }
    const QString older = olderThanClause(QString::fromLatin1(spec.timeColumn), cutoff, dialect);
    if (older.isEmpty()) {
        return QString();
    }
    if (spec.kind == CleanupClosedOlderThan) {
        return QString::fromLatin1("\"OVERTIME\" IS NOT NULL AND ") + older;
    }
    if (spec.kind == CleanupUnsavedOlderThan) {
        return QString::fromLatin1("\"SAVEHISTORY\" = 0 AND ") + older;
    }
    return older;
}

const CleanupSpec *findCleanup(const QString &table)
{
    int count = 0;
    const CleanupSpec *specs = cleanupSpecs(&count);
    const QString key = table.trimmed().toUpper();
    for (int i = 0; i < count; ++i) {
        if (key == QLatin1String(specs[i].table)) {
            return &specs[i];
        }
    }
    return 0;
}

void fillColumns(const TableSpec &spec, SqlResult *result)
{
    if (result == 0 || !result->columns.isEmpty()) {
        return;
    }
    for (int i = 0; i < spec.columnCount; ++i) {
        result->columns.append(QString::fromLatin1(spec.columns[i].sqlName));
    }
}

} // namespace

bool loadTableRows(const QString &text,
                   const QString &table,
                   QStringList *columns,
                   QVector<QVector<SqlValue> > *rows,
                   QString *errorMessage)
{
    const TableSpec *spec = findTable(table);
    if (spec == 0 || (spec->role & TableRoleConfig) == 0) {
        return setError(errorMessage, trLine("这张表不在配置库导入导出范围"));
    }
    QStringList headers;
    QVector<QVector<SqlValue> > parsed;
    if (!parseCsv(text, &headers, &parsed, errorMessage)) {
        return false;
    }
    bool sawKey = spec->primaryKey == 0 || spec->primaryKey[0] == '\0';
    const QString keyName = spec->primaryKey == 0 ? QString() : QString::fromLatin1(spec->primaryKey);
    QVector<int> kinds;
    for (int i = 0; i < headers.size(); ++i) {
        const ColumnSpec *column = findColumn(*spec, headers.at(i));
        if (column == 0) {
            return setError(errorMessage, trLine("文件里有这张表没有的列"));
        }
        kinds.append(column->kind);
        if (!keyName.isEmpty() && headers.at(i) == keyName) {
            sawKey = true;
        }
    }
    if (!sawKey) {
        return setError(errorMessage, trLine("文件缺少主键列"));
    }
    for (int r = 0; r < parsed.size(); ++r) {
        for (int c = 0; c < headers.size(); ++c) {
            if (!keyName.isEmpty() && headers.at(c) == keyName
                && (parsed.at(r).at(c).isNull || parsed.at(r).at(c).text.isEmpty())) {
                return setError(errorMessage, trLine("主键不能为空"));
            }
            if (!checkValue(parsed.at(r).at(c), kinds.at(c), errorMessage)) {
                return false;
            }
        }
    }
    if (columns != 0) {
        *columns = headers;
    }
    if (rows != 0) {
        *rows = parsed;
    }
    return true;
}

bool loadUpgrade(Session *session, UpgradeView *view, QString *errorMessage)
{
    if (!sessionReady(session, errorMessage) || view == 0) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    *view = UpgradeView();
    const TableSpec *sys = findTable(QString::fromLatin1("SYSINFOTABLE"));
    const TableSpec *db = findTable(QString::fromLatin1("DBMODIFYVERSION"));
    if (sys == 0 || db == 0) {
        return setError(errorMessage, trLine("版本列不在目录中"));
    }
    QStringList sysColumns;
    sysColumns << QString::fromLatin1("ID") << QString::fromLatin1("CFGVERSION")
               << QString::fromLatin1("UPDATETIME") << QString::fromLatin1("VERSION")
               << QString::fromLatin1("HISTORYDATASTOREYEAR");
    SqlResult sysRows;
    if (!collectQuery(session, selectStatement(QString::fromLatin1("SYSINFOTABLE"), sysColumns, QString()),
                      &sysRows, 5, errorMessage)) {
        return false;
    }
    if (!sysRows.rows.isEmpty()) {
        view->hasSys = true;
        view->sysId = cellText(sysRows, 0, QString::fromLatin1("ID"));
        view->cfgVersion = cellText(sysRows, 0, QString::fromLatin1("CFGVERSION"));
        view->updateTime = cellText(sysRows, 0, QString::fromLatin1("UPDATETIME"));
        view->version = cellText(sysRows, 0, QString::fromLatin1("VERSION"));
        view->years = cellText(sysRows, 0, QString::fromLatin1("HISTORYDATASTOREYEAR"));
    }
    QStringList dbColumns;
    dbColumns << QString::fromLatin1("ID") << QString::fromLatin1("MODIFYFLAG")
              << QString::fromLatin1("DBVERSION") << QString::fromLatin1("MODIFYRESULT");
    SqlResult dbRows;
    if (!collectQuery(session, selectStatement(QString::fromLatin1("DBMODIFYVERSION"), dbColumns, QString()),
                      &dbRows, 5, errorMessage)) {
        return false;
    }
    if (!dbRows.rows.isEmpty()) {
        view->hasDb = true;
        view->dbId = cellText(dbRows, 0, QString::fromLatin1("ID"));
        view->modifyFlag = cellText(dbRows, 0, QString::fromLatin1("MODIFYFLAG"));
        view->dbVersion = cellText(dbRows, 0, QString::fromLatin1("DBVERSION"));
        view->modifyResult = cellText(dbRows, 0, QString::fromLatin1("MODIFYRESULT"));
    }
    return true;
}

bool writeCfgVersion(Session *session,
                     const QString &id,
                     const QString &version,
                     const QString &when,
                     QString *errorMessage)
{
    if (!sessionReady(session, errorMessage)) {
        return false;
    }
    if (!isIntegerText(version)) {
        return setError(errorMessage, trLine("配置版本必须是数字"));
    }
    if (!requireOneRow(session, QString::fromLatin1("SYSINFOTABLE"), id, errorMessage)) {
        return false;
    }
    QStringList columns;
    columns << QString::fromLatin1("CFGVERSION") << QString::fromLatin1("UPDATETIME");
    QVector<int> kinds;
    kinds << ColumnNumber << ColumnDate;
    QVector<SqlValue> values;
    values << SqlValue::fromText(version) << SqlValue::fromText(when.trimmed());
    QString sql;
    if (!updateStatement(QString::fromLatin1("SYSINFOTABLE"), columns, kinds, values, session->dialect(),
                         idWhere(id), &sql,
                         errorMessage)) {
        return false;
    }
    return session->exec(sql, errorMessage);
}

bool writeDbVersion(Session *session,
                    const QString &id,
                    const QString &flag,
                    const QString &when,
                    const QString &result,
                    QString *errorMessage)
{
    if (!sessionReady(session, errorMessage)) {
        return false;
    }
    if (!isIntegerText(flag) || !isIntegerText(result)) {
        return setError(errorMessage, trLine("修改标志和修改结果必须是数字"));
    }
    if (!requireOneRow(session, QString::fromLatin1("DBMODIFYVERSION"), id, errorMessage)) {
        return false;
    }
    QStringList columns;
    columns << QString::fromLatin1("MODIFYFLAG") << QString::fromLatin1("DBVERSION")
            << QString::fromLatin1("MODIFYRESULT");
    QVector<int> kinds;
    kinds << ColumnNumber << ColumnDate << ColumnNumber;
    QVector<SqlValue> values;
    values << SqlValue::fromText(flag) << SqlValue::fromText(when.trimmed()) << SqlValue::fromText(result);
    QString sql;
    if (!updateStatement(QString::fromLatin1("DBMODIFYVERSION"), columns, kinds, values, session->dialect(),
                         idWhere(id), &sql,
                         errorMessage)) {
        return false;
    }
    return session->exec(sql, errorMessage);
}

bool writeRetention(Session *session, const QString &id, const QString &years, QString *errorMessage)
{
    if (!sessionReady(session, errorMessage)) {
        return false;
    }
    if (!isIntegerText(years)) {
        return setError(errorMessage, trLine("保存年限必须是数字"));
    }
    if (!requireOneRow(session, QString::fromLatin1("SYSINFOTABLE"), id, errorMessage)) {
        return false;
    }
    QStringList columns;
    columns << QString::fromLatin1("HISTORYDATASTOREYEAR");
    QVector<int> kinds;
    kinds << ColumnNumber;
    QVector<SqlValue> values;
    values << SqlValue::fromText(years);
    QString sql;
    if (!updateStatement(QString::fromLatin1("SYSINFOTABLE"), columns, kinds, values, session->dialect(),
                         idWhere(id), &sql,
                         errorMessage)) {
        return false;
    }
    return session->exec(sql, errorMessage);
}

bool previewCleanup(Session *session, const QDate &today, CleanupPlan *plan, QString *errorMessage)
{
    if (!sessionReady(session, errorMessage) || plan == 0) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    *plan = CleanupPlan();
    QStringList columns;
    columns << QString::fromLatin1("ID") << QString::fromLatin1("HISTORYDATASTOREYEAR");
    SqlResult sysRows;
    if (!collectQuery(session, selectStatement(QString::fromLatin1("SYSINFOTABLE"), columns, QString()),
                      &sysRows, 5, errorMessage)) {
        return false;
    }
    if (sysRows.rows.isEmpty()) {
        plan->canDelete = false;
        plan->blockReason = trLine("没有系统信息行，无法读取历史数据保存年数");
    } else {
        plan->sysId = cellText(sysRows, 0, QString::fromLatin1("ID"));
        plan->yearsText = cellText(sysRows, 0, QString::fromLatin1("HISTORYDATASTOREYEAR"));
        if (plan->yearsText.isEmpty()) {
            plan->canDelete = false;
            plan->blockReason = trLine("未配置历史数据保存年数，不会删除");
        } else if (!isIntegerText(plan->yearsText)) {
            plan->canDelete = false;
            plan->blockReason = trLine("保存年限无效，不会删除");
        } else {
            plan->years = plan->yearsText.toInt();
            if (plan->years <= 0) {
                plan->canDelete = false;
                plan->blockReason = trLine("保存年限为 0，不会删除");
            } else {
                plan->cutoff = cutoffIso(plan->years, today);
                plan->canDelete = !plan->cutoff.isEmpty();
                if (!plan->canDelete) {
                    plan->blockReason = trLine("无法计算清理截止日期");
                }
            }
        }
    }
    int specCount = 0;
    const CleanupSpec *specs = cleanupSpecs(&specCount);
    for (int i = 0; i < specCount; ++i) {
        CleanupItem item;
        item.table = QString::fromLatin1(specs[i].table);
        item.title = cleanupTitle(specs[i]);
        item.note = cleanupNote(specs[i]);
        const QString totalSql = countStatement(item.table, QString());
        if (!queryCount(session, totalSql, &item.totalCount, errorMessage)) {
            return false;
        }
        item.deleteCount = 0;
        item.selectable = false;
        if (plan->canDelete && specs[i].kind != CleanupCatalogOnly) {
            const QString where = cleanupWhere(specs[i], plan->cutoff, session->dialect());
            if (where.isEmpty()) {
                return setError(errorMessage, trLine("无法生成清理条件"));
            }
            if (!queryCount(session, countStatement(item.table, where), &item.deleteCount, errorMessage)) {
                return false;
            }
            item.selectable = true;
        }
        plan->items.append(item);
    }
    return true;
}

bool runCleanup(Session *session,
                const CleanupPlan &plan,
                const QStringList &tables,
                ProgressSink *progress,
                QString *summary,
                QString *errorMessage)
{
    if (!sessionReady(session, errorMessage)) {
        return false;
    }
    if (!plan.canDelete) {
        return setError(errorMessage, plan.blockReason.isEmpty()
                                          ? trLine("请先预览，当前不会删除")
                                          : plan.blockReason);
    }
    if (tables.isEmpty()) {
        return setError(errorMessage, trLine("没有选择要清理的表"));
    }
    const int total = tables.size();
    for (int i = 0; i < total; ++i) {
        if (progress != 0 && progress->cancelled()) {
            return setError(errorMessage, trLine("已取消，已处理 %1 张表").arg(i));
        }
        const CleanupSpec *spec = findCleanup(tables.at(i));
        if (spec == 0 || spec->kind == CleanupCatalogOnly) {
            return setError(errorMessage, trLine("有一张表不能按年限清理"));
        }
        bool listed = false;
        for (int n = 0; n < plan.items.size(); ++n) {
            if (plan.items.at(n).table == tables.at(i) && plan.items.at(n).selectable) {
                listed = true;
                break;
            }
        }
        if (!listed) {
            return setError(errorMessage, trLine("清理列表和预览不一致，请重新预览"));
        }
        const QString where = cleanupWhere(*spec, plan.cutoff, session->dialect());
        const QString sql = deleteStatement(tables.at(i), where);
        if (sql.isEmpty()) {
            return setError(errorMessage, trLine("无法生成清理语句"));
        }
        if (progress != 0) {
            progress->report(i, total, trLine("正在清理历史"));
        }
        if (!session->exec(sql, errorMessage)) {
            return false;
        }
        if (progress != 0) {
            progress->report(i + 1, total, trLine("正在清理历史"));
        }
    }
    if (summary != 0) {
        *summary = trLine("已清理 %1 张表").arg(total);
    }
    return true;
}

bool previewImportFile(const QString &table,
                       const QString &path,
                       SqlResult *preview,
                       int *total,
                       QString *errorMessage)
{
    if (preview == 0) {
        return setError(errorMessage, trLine("预览结果为空"));
    }
    preview->columns.clear();
    preview->rows.clear();
    QString text;
    if (!readTextFile(path, &text, errorMessage)) {
        return false;
    }
    QStringList columns;
    QVector<QVector<SqlValue> > rows;
    if (!loadTableRows(text, table, &columns, &rows, errorMessage)) {
        return false;
    }
    if (total != 0) {
        *total = rows.size();
    }
    preview->columns = columns;
    const int limit = rows.size() < kPreviewLimit ? rows.size() : kPreviewLimit;
    for (int i = 0; i < limit; ++i) {
        preview->rows.append(rows.at(i));
    }
    return true;
}

bool runImport(Session *session,
               MaintenanceHooks *hooks,
               const QString &table,
               const QString &path,
               ProgressSink *progress,
               QString *summary,
               QString *errorMessage)
{
    if (hooks == 0) {
        return setError(errorMessage, trLine("没有导入回调"));
    }
    QString text;
    if (!readTextFile(path, &text, errorMessage)) {
        return false;
    }
    QStringList columns;
    QVector<QVector<SqlValue> > rows;
    if (!loadTableRows(text, table, &columns, &rows, errorMessage)) {
        return false;
    }
    return hooks->importRows(session, table.trimmed().toUpper(), columns, rows, progress, summary, errorMessage);
}

bool previewExport(Session *session, const QString &table, SqlResult *preview, int *total, QString *errorMessage)
{
    if (!sessionReady(session, errorMessage) || preview == 0) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    const TableSpec *spec = findTable(table);
    if (spec == 0 || (spec->role & TableRoleConfig) == 0) {
        return setError(errorMessage, trLine("这张表不在配置库导入导出范围"));
    }
    int count = 0;
    if (!queryCount(session, countStatement(spec->sqlName, QString()), &count, errorMessage)) {
        return false;
    }
    if (total != 0) {
        *total = count;
    }
    QStringList columns;
    for (int i = 0; i < spec->columnCount; ++i) {
        columns.append(QString::fromLatin1(spec->columns[i].sqlName));
    }
    if (!collectQuery(session, selectStatement(spec->sqlName, columns, QString()), preview, kPreviewLimit,
                      errorMessage)) {
        return false;
    }
    fillColumns(*spec, preview);
    return true;
}

bool runExport(Session *session,
               MaintenanceHooks *hooks,
               const QString &table,
               const QString &path,
               ProgressSink *progress,
               QString *summary,
               QString *errorMessage)
{
    if (hooks == 0) {
        return setError(errorMessage, trLine("没有导出回调"));
    }
    return hooks->exportTable(session, table.trimmed().toUpper(), path, progress, summary, errorMessage);
}

bool loadHistory(Session *session, const QString &table, SqlResult *result, int *total, QString *errorMessage)
{
    if (!sessionReady(session, errorMessage) || result == 0) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    const TableSpec *spec = findTable(table);
    if (spec == 0 || (spec->role & TableRoleHistory) == 0) {
        return setError(errorMessage, trLine("这张表不在历史记录范围"));
    }
    int count = 0;
    if (!queryCount(session, countStatement(spec->sqlName, QString()), &count, errorMessage)) {
        return false;
    }
    if (total != 0) {
        *total = count;
    }
    QStringList columns;
    for (int i = 0; i < spec->columnCount; ++i) {
        columns.append(QString::fromLatin1(spec->columns[i].sqlName));
    }
    if (!collectQuery(session, selectStatement(spec->sqlName, columns, QString()), result, kHistoryLimit,
                      errorMessage)) {
        return false;
    }
    fillColumns(*spec, result);
    return true;
}

bool loadBackupJobs(Session *session, SqlResult *result, int *total, QString *errorMessage)
{
    if (!sessionReady(session, errorMessage) || result == 0) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    const TableSpec *spec = findTable(QString::fromLatin1("ISA300BAK"));
    if (spec == 0) {
        return setError(errorMessage, trLine("数据泵作业表不在目录中"));
    }
    int count = 0;
    if (!queryCount(session, countStatement(spec->sqlName, QString()), &count, errorMessage)) {
        return false;
    }
    if (total != 0) {
        *total = count;
    }
    QStringList columns;
    for (int i = 0; i < spec->columnCount; ++i) {
        columns.append(QString::fromLatin1(spec->columns[i].sqlName));
    }
    if (!collectQuery(session, selectStatement(spec->sqlName, columns, QString()), result, kPreviewLimit,
                      errorMessage)) {
        return false;
    }
    fillColumns(*spec, result);
    return true;
}

} // namespace dbmaint
} // namespace arp
