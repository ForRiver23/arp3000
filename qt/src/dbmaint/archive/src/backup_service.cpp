#include "arp/dbmaint/backup_service.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"
#include "arp/dbmaint/archive_reader.h"
#include "arp/dbmaint/archive_writer.h"
#include "arp/standby/column_values.h"
#include "archive_format.h"
#include "arp/dbmaint/table_titles.h"
#include "sql_dialect.h"
#include "table_io.h"

#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>

namespace arp {
namespace dbmaint {

namespace {

const char kVersionTable[] = "DBMODIFYVERSION";
const char kTableTimeTable[] = "TABLEMODIFYTIME";

QList<const CatalogTable *> scopeTables(BackupScope scope) {
    QList<const CatalogTable *> tables;
    int count = 0;
    const CatalogTable *all = catalogTables(&count);
    for (int i = 0; i < count; ++i) {
        if (all[i].group == TableGroupConfig || scope == BackupScope::ConfigAndHistory) {
            tables.append(&all[i]);
        }
    }
    return tables;
}

/* DBMODIFYVERSION 与 TABLEMODIFYTIME 的全部行，编成一串字节，用来比对备份前后是否有人改库。 */
bool versionMarks(arp::db::Database *db, Dialect dialect, QByteArray *marks, QString *errorMessage) {
    marks->clear();
    const char *names[] = {kVersionTable, kTableTimeTable};
    for (int i = 0; i < 2; ++i) {
        const CatalogTable *table = findCatalogTable(QLatin1String(names[i]));
        QList<DbRow> rows;
        if (table == nullptr ||
            !db->queryRows(selectSql(dialect, *table, allColumns(*table), QString(), false), QList<DbParam>(),
                           &rows, errorMessage)) {
            return fail(errorMessage, QString::fromUtf8("读版本记录失败: %1")
                                          .arg(errorMessage ? *errorMessage : QString()));
        }
        for (int r = 0; r < rows.size(); ++r) {
            format::appendRow(marks, rows.at(r));
        }
    }
    return true;
}

/* 有已发布但没有成功的在线修改时不备份：取值与主备同步一致（arp/standby/column_values.h）。 */
bool modificationPending(arp::db::Database *db, Dialect dialect, bool *pending, QString *errorMessage) {
    const CatalogTable *table = findCatalogTable(QLatin1String(kVersionTable));
    QVector<int> columns;
    columns << columnIndex(*table, QStringLiteral("MODIFYFLAG")) << columnIndex(*table, QStringLiteral("MODIFYRESULT"));
    QList<DbRow> rows;
    if (!db->queryRows(selectSql(dialect, *table, columns, QString(), false), QList<DbParam>(), &rows,
                       errorMessage)) {
        return false;
    }
    *pending = false;
    for (int r = 0; r < rows.size(); ++r) {
        const DbRow &row = rows.at(r);
        const bool published = !row.at(0).isNull() &&
                               row.at(0).text().toDouble() == arp::standby::kModifyFlagPublished;
        const bool success = !row.at(1).isNull() &&
                             row.at(1).text().toDouble() == arp::standby::kModifyResultSuccess;
        if (published && !success) {
            *pending = true;
        }
    }
    return true;
}

QJsonObject scopeJson(BackupScope scope, const QList<const CatalogTable *> &tables) {
    QJsonObject json;
    json.insert(QStringLiteral("kind"),
                scope == BackupScope::ConfigOnly ? QStringLiteral("config") : QStringLiteral("all"));
    QJsonArray names;
    for (int i = 0; i < tables.size(); ++i) {
        names.append(tableName(*tables.at(i)));
    }
    json.insert(QStringLiteral("tables"), names);
    return json;
}

/* 配置表在一个只读事务里读，得到同一时刻的快照。驱动不支持事务时只靠前后版本比对。 */
bool dumpConfigTables(arp::db::Database *db, Dialect dialect, const QList<const CatalogTable *> &tables,
                      ArchiveWriter *writer, RowProgress *progress, QString *errorMessage) {
    arp::db::Transaction snapshot(db);
    QString beginError;
    if (db->supportsTransactions() && snapshot.begin(&beginError)) {
        if (dialect == Dialect::Oracle || dialect == Dialect::Dameng) {
            QString ignored;
            db->exec(QStringLiteral("SET TRANSACTION READ ONLY"), &ignored);
        }
    }
    for (int i = 0; i < tables.size(); ++i) {
        if (tables.at(i)->group != TableGroupConfig) {
            continue;
        }
        if (!dumpTable(db, dialect, *tables.at(i), QString(), QList<DbParam>(), writer, progress, errorMessage)) {
            return false;
        }
    }
    if (snapshot.isActive()) {
        QString ignored;
        snapshot.rollback(&ignored);
    }
    return true;
}

bool runBackup(arp::db::Database *db, const QString &path, const BackupOptions &options,
               ArchiveProgress *progressSink, ArchiveSummary *summary, QString *errorMessage,
               bool allowPending = false) {
    const Dialect dialect = dialectOf(*db);
    if (!allowPending) {
        bool pending = false;
        if (!modificationPending(db, dialect, &pending, errorMessage)) {
            return false;
        }
        if (pending) {
            return fail(errorMessage, QString::fromUtf8("有未完成的在线修改，等修改完成后再备份"));
        }
    }
    QByteArray before;
    if (!versionMarks(db, dialect, &before, errorMessage)) {
        return false;
    }
    const QList<const CatalogTable *> tables = scopeTables(options.scope);
    RowProgress progress;
    progress.sink = progressSink;
    for (int i = 0; i < tables.size(); ++i) {
        qint64 count = 0;
        if (!countRows(db, dialect, *tables.at(i), QString(), QList<DbParam>(), &count, errorMessage)) {
            return false;
        }
        progress.total += count;
    }
    ArchiveManifest header;
    header.formatVersion = 1;
    header.purpose = ArchivePurpose::Backup;
    header.created = QDateTime::currentDateTimeUtc();
    header.sourceDriver = db->driver();
    header.schemaVersion = catalogSchemaVersion();
    header.program = programText();
    header.note = options.note;
    header.scope = scopeJson(options.scope, tables);
    ArchiveWriter writer;
    if (!writer.open(path, header, errorMessage) ||
        !dumpConfigTables(db, dialect, tables, &writer, &progress, errorMessage)) {
        return false;
    }
    /* 历史与日志只追加，不放进长事务；逐表读。 */
    for (int i = 0; i < tables.size(); ++i) {
        if (tables.at(i)->group == TableGroupHistory &&
            !dumpTable(db, dialect, *tables.at(i), QString(), QList<DbParam>(), &writer, &progress,
                       errorMessage)) {
            return false;
        }
    }
    QByteArray after;
    if (!versionMarks(db, dialect, &after, errorMessage)) {
        return false;
    }
    if (after != before) {
        return fail(errorMessage, QString::fromUtf8("备份期间配置被修改，请重新备份"));
    }
    if (!writer.finish(errorMessage)) {
        return false;
    }
    if (summary != nullptr) {
        summary->path = path;
        summary->tables = writer.manifest().tables.size();
        summary->rows = writer.manifest().totalRows();
    }
    return true;
}

/* 恢复时逐表写库：先删掉表里原有的行，再按文件逐行插入，每表核对行数。 */
class RestoreVisitor : public ArchiveTableVisitor {
public:
    RestoreVisitor(arp::db::Database *db, Dialect dialect, RowProgress *progress)
        : m_db(db), m_dialect(dialect), m_progress(progress), m_table(nullptr) {}

    bool beginTable(const ArchiveTableInfo &info, QString *errorMessage) override {
        m_table = findCatalogTable(info.name);
        if (m_table == nullptr || !(columnNames(*m_table) == info.columns)) {
            return fail(errorMessage, QString::fromUtf8("%1与当前库结构不一致").arg(tableTitle(info.name)));
        }
        qint64 removed = 0;
        if (!m_db->execParams(deleteSql(m_dialect, *m_table, QString()), QList<DbParam>(), &removed,
                              errorMessage)) {
            const QString reason = errorMessage != nullptr ? *errorMessage : QString();
            return fail(errorMessage, QString::fromUtf8("清空%1失败: %2").arg(tableTitle(info.name), reason));
        }
        deleted += removed > 0 ? removed : 0;
        m_columns = allColumns(*m_table);
        m_insert = insertSql(m_dialect, *m_table, m_columns);
        m_written = 0;
        return true;
    }

    bool row(const DbRow &row, QString *errorMessage) override {
        QList<DbParam> params;
        for (int i = 0; i < m_columns.size(); ++i) {
            params.append(paramFor(m_dialect, m_table->columns[m_columns.at(i)], row.at(i)));
        }
        qint64 affected = 0;
        if (!m_db->execParams(m_insert, params, &affected, errorMessage)) {
            const QString reason = errorMessage != nullptr ? *errorMessage : QString();
            return fail(errorMessage, QString::fromUtf8("写%1的第 %2 行失败: %3")
                                          .arg(tableTitle(tableName(*m_table)))
                                          .arg(m_written + 1)
                                          .arg(reason));
        }
        ++m_written;
        ++m_progress->done;
        if (m_progress->done % 500 == 0) {
            if (m_progress->cancelled()) {
                return fail(errorMessage, QString::fromUtf8("已取消"));
            }
            m_progress->step(tableName(*m_table));
        }
        return true;
    }

    bool endTable(const ArchiveTableInfo &info, QString *errorMessage) override {
        if (m_progress->cancelled()) {
            return fail(errorMessage, QString::fromUtf8("已取消"));
        }
        qint64 count = 0;
        if (!countRows(m_db, m_dialect, *m_table, QString(), QList<DbParam>(), &count, errorMessage)) {
            return false;
        }
        if (count != info.rows || m_written != info.rows) {
            return fail(errorMessage, QString::fromUtf8("%1写入后有 %2 行，文件里是 %3 行")
                                          .arg(tableTitle(info.name))
                                          .arg(count)
                                          .arg(info.rows));
        }
        inserted += m_written;
        ++tables;
        m_progress->step(info.name);
        return true;
    }

    qint64 inserted = 0;
    qint64 deleted = 0;
    int tables = 0;

private:
    arp::db::Database *m_db;
    Dialect m_dialect;
    RowProgress *m_progress;
    const CatalogTable *m_table;
    QVector<int> m_columns;
    QString m_insert;
    qint64 m_written = 0;
};

/*
 * 恢复后把版本时间改成恢复时刻，标成已发布且成功：备机比对版本时认为主机有新版本，重新同步。
 * 没有版本行时补一行 ID 为 1。时间按本机时间写，与其他写版本的地方一致。
 */
bool markRestored(arp::db::Database *db, Dialect dialect, QString *errorMessage) {
    const CatalogTable *table = findCatalogTable(QLatin1String(kVersionTable));
    const CatalogColumn &dateColumn = table->columns[columnIndex(*table, QStringLiteral("DBVERSION"))];
    const QString now = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    const QString update = QStringLiteral("UPDATE %1 SET %2 = %3, %4 = ?, %5 = ?")
                               .arg(quotedTable(dialect, *table), quoteIdent(dialect, QStringLiteral("DBVERSION")),
                                    placeholder(dialect, dateColumn), quoteIdent(dialect, QStringLiteral("MODIFYFLAG")),
                                    quoteIdent(dialect, QStringLiteral("MODIFYRESULT")));
    QList<DbParam> params;
    params << DbParam::text(now) << DbParam::integerParam(arp::standby::kModifyFlagPublished)
           << DbParam::integerParam(arp::standby::kModifyResultSuccess);
    qint64 affected = 0;
    if (!db->execParams(update, params, &affected, errorMessage)) {
        return false;
    }
    if (affected > 0) {
        return true;
    }
    const QString insert = QStringLiteral("INSERT INTO %1 (%2, %3, %4, %5) VALUES (?, %6, ?, ?)")
                               .arg(quotedTable(dialect, *table), quoteIdent(dialect, QStringLiteral("ID")),
                                    quoteIdent(dialect, QStringLiteral("DBVERSION")),
                                    quoteIdent(dialect, QStringLiteral("MODIFYFLAG")),
                                    quoteIdent(dialect, QStringLiteral("MODIFYRESULT")), placeholder(dialect, dateColumn));
    QList<DbParam> row;
    row << DbParam::integerParam(1) << DbParam::text(now) << DbParam::integerParam(arp::standby::kModifyFlagPublished)
        << DbParam::integerParam(arp::standby::kModifyResultSuccess);
    return db->execParams(insert, row, &affected, errorMessage);
}

BackupScope scopeOf(const ArchiveManifest &manifest) {
    return manifest.scope.value(QStringLiteral("kind")).toString() == QLatin1String("all")
               ? BackupScope::ConfigAndHistory
               : BackupScope::ConfigOnly;
}

/* 恢复前的检查：用途、结构版本、表都在目录里；恢复到空库时范围内的表都为空。 */
bool checkRestorable(arp::db::Database *db, const ArchiveManifest &manifest, const RestoreOptions &options,
                     QString *errorMessage) {
    if (manifest.purpose != ArchivePurpose::Backup) {
        return fail(errorMessage, QString::fromUtf8("这是数据包，不是备份文件，请用「导入」"));
    }
    if (manifest.schemaVersion != catalogSchemaVersion()) {
        return fail(errorMessage, QString::fromUtf8("备份文件的库结构与当前程序不同（备份于 %1，%2），不能恢复")
                                      .arg(manifest.created.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")),
                                           manifest.program));
    }
    if (!db->supportsTransactions()) {
        return fail(errorMessage, QString::fromUtf8("数据库驱动不支持事务，不能恢复，请更新驱动"));
    }
    const Dialect dialect = dialectOf(*db);
    for (int i = 0; i < manifest.tables.size(); ++i) {
        const CatalogTable *table = findCatalogTable(manifest.tables.at(i).name);
        if (table == nullptr) {
            return fail(errorMessage, QString::fromUtf8("备份文件里的%1不在当前库结构里").arg(tableTitle(manifest.tables.at(i).name)));
        }
        if (options.target == RestoreTarget::EmptyDatabase) {
            qint64 count = 0;
            if (!countRows(db, dialect, *table, QString(), QList<DbParam>(), &count, errorMessage)) {
                return false;
            }
            if (count != 0) {
                return fail(errorMessage, QString::fromUtf8("目标库的%1不是空的，不能按空库恢复").arg(tableTitle(tableName(*table))));
            }
        }
    }
    if (options.target == RestoreTarget::Overwrite && options.safetyBackupPath.trimmed().isEmpty()) {
        return fail(errorMessage, QString::fromUtf8("覆盖恢复前必须先自动备份，没有给出备份文件位置"));
    }
    return true;
}

bool runRestore(arp::db::Database *db, const QString &path, const RestoreOptions &options,
                ArchiveProgress *progressSink, ArchiveSummary *summary, QString *errorMessage) {
    ArchiveReader reader;
    if (!reader.open(path, errorMessage) || !checkRestorable(db, reader.manifest(), options, errorMessage) ||
        !reader.verify(progressSink, errorMessage)) {
        return false;
    }
    if (options.target == RestoreTarget::Overwrite) {
        BackupOptions safety;
        safety.scope = scopeOf(reader.manifest());
        safety.note = QString::fromUtf8("恢复前自动备份");
        QString safetyErr;
        if (!runBackup(db, options.safetyBackupPath, safety, progressSink, nullptr, &safetyErr,
                       true)) {
            return fail(errorMessage,
                        QString::fromUtf8("恢复前自动备份失败，没有恢复: %1").arg(safetyErr));
        }
    }
    const Dialect dialect = dialectOf(*db);
    if (!prepareWriteSession(db, dialect, errorMessage)) {
        return false;
    }
    RowProgress progress;
    progress.sink = progressSink;
    progress.total = reader.manifest().totalRows();
    RestoreVisitor visitor(db, dialect, &progress);
    arp::db::Transaction tx(db);
    if (!tx.begin(errorMessage) || !reader.read(&visitor, nullptr, errorMessage)) {
        return false;
    }
    QString verErr;
    if (reader.manifest().findTable(QLatin1String(kVersionTable)) != nullptr &&
        !markRestored(db, dialect, &verErr)) {
        return fail(errorMessage, QString::fromUtf8("写恢复后的版本记录失败: %1").arg(verErr));
    }
    if (progress.cancelled()) {
        return fail(errorMessage, QString::fromUtf8("已取消"));
    }
    if (!tx.commit(errorMessage)) {
        return false;
    }
    if (summary != nullptr) {
        summary->path = path;
        summary->tables = visitor.tables;
        summary->rows = visitor.inserted;
        summary->inserted = visitor.inserted;
        summary->deleted = visitor.deleted;
        summary->safetyBackupPath = options.target == RestoreTarget::Overwrite ? options.safetyBackupPath : QString();
    }
    return true;
}

}  // namespace

bool backupDatabase(arp::db::Database *db, const QString &path, const BackupOptions &options,
                    ArchiveProgress *progress, ArchiveSummary *summary, QString *errorMessage) {
    if (db == nullptr || !db->isOpen()) {
        return fail(errorMessage, QString::fromUtf8("数据库没有连接"));
    }
    return runBackup(db, path, options, progress, summary, errorMessage);
}

QString defaultBackupFileName(const arp::db::Database &db, const QDateTime &when) {
    QString name = QFileInfo(db.databaseName()).completeBaseName();
    /* 文件名里只留字母、数字（含中文）、下划线和横线。 */
    name.replace(QRegularExpression(QStringLiteral("[^\\w\\-]"), QRegularExpression::UseUnicodePropertiesOption),
                 QStringLiteral("_"));
    if (name.isEmpty()) {
        name = QStringLiteral("database");
    }
    return QStringLiteral("%1-%2.arpbak").arg(name, when.toString(QStringLiteral("yyyyMMdd-HHmmss")));
}

bool inspectArchive(const QString &path, ArchiveManifest *manifest, QString *errorMessage) {
    ArchiveReader reader;
    if (!reader.open(path, errorMessage)) {
        return false;
    }
    *manifest = reader.manifest();
    return true;
}

bool verifyArchive(const QString &path, ArchiveProgress *progress, QString *errorMessage) {
    ArchiveReader reader;
    return reader.open(path, errorMessage) && reader.verify(progress, errorMessage);
}

bool restoreDatabase(arp::db::Database *db, const QString &path, const RestoreOptions &options,
                     ArchiveProgress *progress, ArchiveSummary *summary, QString *errorMessage) {
    if (db == nullptr || !db->isOpen()) {
        return fail(errorMessage, QString::fromUtf8("数据库没有连接"));
    }
    return runRestore(db, path, options, progress, summary, errorMessage);
}

}  // namespace dbmaint
}  // namespace arp
