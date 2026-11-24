#include "table_io.h"

#include "arp/core/version.h"
#include "arp/dbmaint/table_titles.h"

namespace arp {
namespace dbmaint {

namespace {

/* 逐行写进文件；进度每 500 行报一次，取消时让查询停下。 */
class DumpSink : public arp::db::DbRowSink {
public:
    DumpSink(const CatalogTable &table, ArchiveWriter *writer, RowProgress *progress)
        : m_table(table), m_columns(allColumns(table)), m_writer(writer), m_progress(progress) {}

    bool onRow(const DbRow &row) override {
        DbRow copy = row;
        normalizeRow(m_table, m_columns, &copy);
        if (!m_writer->writeRow(copy, &error)) {
            return false;
        }
        ++m_progress->done;
        if (m_progress->done % 500 == 0) {
            if (m_progress->cancelled()) {
                error = QString::fromUtf8("已取消");
                return false;
            }
            m_progress->step(tableName(m_table));
        }
        return true;
    }

    QString error;

private:
    const CatalogTable &m_table;
    QVector<int> m_columns;
    ArchiveWriter *m_writer;
    RowProgress *m_progress;
};

}  // namespace

bool RowProgress::cancelled() const {
    return sink != nullptr && sink->cancelled();
}

/* text 是表名，报给界面时换成业务名称。 */
void RowProgress::step(const QString &text) {
    if (sink != nullptr) {
        sink->report(done, total, tableTitle(text));
    }
}

bool fail(QString *errorMessage, const QString &text) {
    if (errorMessage != nullptr) {
        *errorMessage = text;
    }
    return false;
}

QString programText() {
    QString text = QStringLiteral("arp3000 %1").arg(QString::fromStdString(arp::core::versionString()));
    const QString commit = QString::fromStdString(arp::core::buildCommit());
    if (!commit.isEmpty()) {
        text += QStringLiteral(" (%1)").arg(commit);
    }
    return text;
}

bool countRows(arp::db::Database *db, Dialect dialect, const CatalogTable &table, const QString &where,
               const QList<DbParam> &params, qint64 *count, QString *errorMessage) {
    if (count == nullptr) {
        return fail(errorMessage, QString::fromUtf8("行数输出指针为空"));
    }
    QList<DbRow> rows;
    QString queryError;
    if (!db->queryRows(countSql(dialect, table, where), params, &rows, &queryError) || rows.size() != 1 ||
        rows.at(0).isEmpty()) {
        return fail(errorMessage, QString::fromUtf8("读%1的行数失败: %2")
                                      .arg(tableTitle(tableName(table)), queryError));
    }
    *count = rows.at(0).at(0).toInteger(0);
    return true;
}

bool dumpTable(arp::db::Database *db, Dialect dialect, const CatalogTable &table, const QString &where,
               const QList<DbParam> &params, ArchiveWriter *writer, RowProgress *progress,
               QString *errorMessage) {
    if (progress->cancelled()) {
        return fail(errorMessage, QString::fromUtf8("已取消"));
    }
    if (!writer->beginTable(tableName(table), columnNames(table), errorMessage)) {
        return false;
    }
    DumpSink sink(table, writer, progress);
    const QString sql = selectSql(dialect, table, allColumns(table), where, true);
    QString queryError;
    if (!db->queryEach(sql, params, &sink, &queryError)) {
        return fail(errorMessage, QString::fromUtf8("读%1失败: %2").arg(tableTitle(tableName(table)), queryError));
    }
    if (!sink.error.isEmpty()) {
        return fail(errorMessage, sink.error);
    }
    progress->step(tableName(table));
    return writer->endTable(errorMessage);
}

}  // namespace dbmaint
}  // namespace arp
