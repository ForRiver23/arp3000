#include "arp/dbmaint/package_service.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"
#include "arp/dbmaint/archive_reader.h"
#include "arp/dbmaint/table_titles.h"
#include "arp/operate/online_modify.h"
#include "sql_dialect.h"
#include "table_io.h"
#include "table_merger.h"

#include <QFile>
#include <QSaveFile>

namespace arp {
namespace dbmaint {

namespace {

const char kBase64Prefix[] = "base64:";

/* CSV 的一个字段。quoted 用来区分空串（""）和 NULL（什么都没有）。 */
struct CsvField {
    QString text;
    bool quoted = false;
};

typedef QList<CsvField> CsvLine;

QString csvCell(const CatalogColumn &column, const DbValue &value) {
    if (value.isNull()) {
        return QString();
    }
    if (column.type == ColumnTypeBlob || value.isBytes()) {
        return QLatin1String(kBase64Prefix) + QString::fromLatin1(value.data.toBase64());
    }
    const QString text = value.text();
    const bool quote = text.isEmpty() || text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"')) ||
                       text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'));
    if (!quote) {
        return text;
    }
    QString escaped = text;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

class CsvSink : public arp::db::DbRowSink {
public:
    CsvSink(const CatalogTable &table, QSaveFile *file) : m_table(table), m_columns(allColumns(table)), m_file(file) {}

    bool onRow(const DbRow &input) override {
        DbRow row = input;
        normalizeRow(m_table, m_columns, &row);
        QStringList cells;
        for (int i = 0; i < row.size(); ++i) {
            cells.append(csvCell(m_table.columns[i], row.at(i)));
        }
        const QByteArray line = (cells.join(QLatin1Char(',')) + QStringLiteral("\r\n")).toUtf8();
        if (m_file->write(line) != line.size()) {
            error = QString::fromUtf8("写文件失败: %1").arg(m_file->errorString());
            return false;
        }
        ++rows;
        return true;
    }

    QString error;
    qint64 rows = 0;

private:
    const CatalogTable &m_table;
    QVector<int> m_columns;
    QSaveFile *m_file;
};

/* 按 RFC 4180 切行切字段：引号里的逗号、换行、两个引号都按原样。 */
bool parseCsv(const QString &text, QList<CsvLine> *lines, QString *errorMessage) {
    lines->clear();
    CsvLine line;
    CsvField field;
    bool inQuotes = false;
    bool fieldStarted = false;
    const int size = text.size();
    for (int i = 0; i < size; ++i) {
        const QChar c = text.at(i);
        if (inQuotes) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < size && text.at(i + 1) == QLatin1Char('"')) {
                    field.text += c;
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field.text += c;
            }
            continue;
        }
        if (c == QLatin1Char('"') && !fieldStarted) {
            inQuotes = true;
            field.quoted = true;
            fieldStarted = true;
        } else if (c == QLatin1Char(',')) {
            line.append(field);
            field = CsvField();
            fieldStarted = false;
        } else if (c == QLatin1Char('\r') || c == QLatin1Char('\n')) {
            if (c == QLatin1Char('\r') && i + 1 < size && text.at(i + 1) == QLatin1Char('\n')) {
                ++i;
            }
            line.append(field);
            lines->append(line);
            line.clear();
            field = CsvField();
            fieldStarted = false;
        } else {
            field.text += c;
            fieldStarted = true;
        }
    }
    if (inQuotes) {
        return fail(errorMessage, QString::fromUtf8("文件里有没闭合的引号"));
    }
    if (fieldStarted || !line.isEmpty()) {
        line.append(field);
        lines->append(line);
    }
    return true;
}

/* 读 CSV：必须是 UTF-8（带不带 BOM 都可）。第一行是列名。 */
bool readCsv(const QString &path, QStringList *header, QList<CsvLine> *body, QString *errorMessage) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(errorMessage, QString::fromUtf8("无法读取文件: %1").arg(file.errorString()));
    }
    QByteArray bytes = file.readAll();
    if (bytes.startsWith("\xEF\xBB\xBF")) {
        bytes = bytes.mid(3);
    }
    const QString text = QString::fromUtf8(bytes);
    if (text.toUtf8() != bytes) {
        return fail(errorMessage, QString::fromUtf8("文件不是 UTF-8 编码，请在表格软件里另存为「CSV UTF-8」后再导入"));
    }
    QList<CsvLine> lines;
    if (!parseCsv(text, &lines, errorMessage)) {
        return false;
    }
    if (lines.isEmpty()) {
        return fail(errorMessage, QString::fromUtf8("文件是空的"));
    }
    header->clear();
    for (int i = 0; i < lines.first().size(); ++i) {
        header->append(lines.first().at(i).text.trimmed());
    }
    body->clear();
    for (int i = 1; i < lines.size(); ++i) {
        const CsvLine &line = lines.at(i);
        if (line.size() == 1 && line.first().text.isEmpty() && !line.first().quoted) {
            continue;  // 空行
        }
        body->append(line);
    }
    return true;
}

bool isStrictBase64(const QByteArray &raw) {
    if (raw.size() % 4 != 0) {
        return false;
    }
    int equalsCount = 0;
    for (int i = 0; i < raw.size(); ++i) {
        const char ch = raw.at(i);
        if (ch == '=') {
            ++equalsCount;
            if (equalsCount > 2 || i < raw.size() - 2) {
                return false;
            }
            continue;
        }
        if (equalsCount > 0) {
            return false;
        }
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
                        || (ch >= '0' && ch <= '9') || ch == '+' || ch == '/';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool isVersionChainTableCsv(const QString &name) {
    return name == QLatin1String("CFGMODIFYINDEXLOG") || name == QLatin1String("CFGMODIFYLOG")
           || name == QLatin1String("RTMODIFYONLINE") || name == QLatin1String("TABLEMODIFYTIME")
           || name == QLatin1String("DBMODIFYVERSION");
}

/* 字段转成值：没加引号的空字段是 NULL；二进制列解 base64（非法 base64 标为文本以便 TableMerger 校验拦截）。 */
DbRow rowOf(const CatalogTable &table, const QVector<int> &columns, const CsvLine &line) {
    DbRow row;
    for (int i = 0; i < line.size(); ++i) {
        const CsvField &field = line.at(i);
        if (field.text.isEmpty() && !field.quoted) {
            row.append(DbValue::nullValue());
            continue;
        }
        const bool blob = i < columns.size() && table.columns[columns.at(i)].type == ColumnTypeBlob;
        if (blob && field.text.startsWith(QLatin1String(kBase64Prefix))) {
            const QByteArray encoded = field.text.mid(7).trimmed().toLatin1();
            if (!isStrictBase64(encoded)) {
                row.append(DbValue::textValue(field.text));
            } else {
                row.append(DbValue::bytesValue(QByteArray::fromBase64(encoded)));
            }
        } else if (blob) {
            row.append(DbValue::bytesValue(field.text.toUtf8()));
        } else {
            row.append(DbValue::textValue(field.text));
        }
    }
    return row;
}

bool runCsvMerge(arp::db::Database *db, const QString &table, const QString &path, ConflictPolicy policy, bool apply,
                 ArchiveProgress *progressSink, TablePreview *preview, ArchiveSummary *summary,
                 QString *errorMessage) {
    if (db == nullptr || !db->isOpen()) {
        return fail(errorMessage, QString::fromUtf8("数据库没有连接"));
    }
    const CatalogTable *spec = findCatalogTable(table);
    if (spec == nullptr) {
        return fail(errorMessage, QString::fromUtf8("当前库结构里没有表 %1").arg(table));
    }
    QStringList header;
    QList<CsvLine> body;
    if (!readCsv(path, &header, &body, errorMessage)) {
        return false;
    }
    const Dialect dialect = dialectOf(*db);
    if (apply) {
        if (!db->supportsTransactions()) {
            return fail(errorMessage, QString::fromUtf8("数据库驱动不支持事务，不能导入，请更新驱动"));
        }
        if (!prepareWriteSession(db, dialect, errorMessage)) {
            return false;
        }
    }
    TableMerger merger(db, dialect, *spec, policy, apply);
    arp::db::Transaction tx(db);
    if ((apply && !tx.begin(errorMessage)) || !merger.start(header, QString(), QList<DbParam>(), errorMessage)) {
        return false;
    }
    QVector<int> columns;
    for (int i = 0; i < header.size(); ++i) {
        columns.append(columnIndex(*spec, header.at(i)));
    }
    for (int r = 0; r < body.size(); ++r) {
        if (!merger.add(rowOf(*spec, columns, body.at(r)), errorMessage)) {
            return false;
        }
        if (progressSink != nullptr) {
            if (progressSink->cancelled()) {
                return fail(errorMessage, QString::fromUtf8("已取消"));
            }
            progressSink->report(r + 1, body.size(), table);
        }
    }
    if (apply) {
        if ((merger.inserted() > 0 || merger.updated() > 0 || merger.deleted() > 0)
            && !isVersionChainTableCsv(table) && arp::operate::tableTypeOf(table) > 0) {
            arp::operate::OnlineModifyRequest modReq;
            modReq.summary = QString::fromUtf8("导入 CSV：%1").arg(table);
            modReq.modifyUser = QStringLiteral("dbmaint");
            modReq.saveUser = QStringLiteral("dbmaint");
            modReq.source = arp::operate::OnlineModifySourceMaintenance;
            modReq.changes.append(arp::operate::OnlineModifyChange::update(table, 0));
            arp::operate::OnlineModifyLog log(db);
            if (!log.commit(modReq, nullptr, errorMessage)) {
                return false;
            }
        }
        if (!tx.commit(errorMessage)) {
            return false;
        }
    }
    if (preview != nullptr) {
        *preview = merger.preview();
    }
    if (summary != nullptr) {
        *summary = ArchiveSummary();
        summary->path = path;
        summary->tables = 1;
        summary->rows = merger.preview().fileRows;
        summary->inserted = merger.inserted();
        summary->updated = merger.updated();
        summary->skipped = merger.skipped();
        summary->deleted = merger.deleted();
    }
    return true;
}

}  // namespace

bool exportTableCsv(arp::db::Database *db, const QString &table, const QString &path, ArchiveSummary *summary,
                    QString *errorMessage) {
    if (db == nullptr || !db->isOpen()) {
        return fail(errorMessage, QString::fromUtf8("数据库没有连接"));
    }
    const CatalogTable *spec = findCatalogTable(table);
    if (spec == nullptr) {
        return fail(errorMessage, QString::fromUtf8("当前库结构里没有表 %1").arg(table));
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return fail(errorMessage, QString::fromUtf8("无法写入文件: %1").arg(file.errorString()));
    }
    const QByteArray head = QByteArray("\xEF\xBB\xBF") + (columnNames(*spec).join(QLatin1Char(',')) +
                                                           QStringLiteral("\r\n")).toUtf8();
    if (file.write(head) != head.size()) {
        file.cancelWriting();
        return fail(errorMessage, QString::fromUtf8("写文件失败: %1").arg(file.errorString()));
    }
    const Dialect dialect = dialectOf(*db);
    CsvSink sink(*spec, &file);
    if (!db->queryEach(selectSql(dialect, *spec, allColumns(*spec), QString(), true), QList<DbParam>(), &sink,
                       errorMessage)) {
        file.cancelWriting();
        return false;
    }
    if (!sink.error.isEmpty()) {
        file.cancelWriting();
        return fail(errorMessage, sink.error);
    }
    if (!file.commit()) {
        return fail(errorMessage, QString::fromUtf8("写文件失败: %1").arg(file.errorString()));
    }
    if (summary != nullptr) {
        *summary = ArchiveSummary();
        summary->path = path;
        summary->tables = 1;
        summary->rows = sink.rows;
    }
    return true;
}

namespace {

/* 只收一张表的行，写成 CSV。 */
class CsvExtractVisitor : public ArchiveTableVisitor {
public:
    CsvExtractVisitor(const CatalogTable &table, QSaveFile *file) : m_table(table), m_file(file) {}

    bool beginTable(const ArchiveTableInfo &info, QString *errorMessage) override {
        m_active = info.name == tableName(m_table);
        if (m_active && !(info.columns == columnNames(m_table))) {
            return fail(errorMessage, QString::fromUtf8("文件里%1的列与当前库结构不同").arg(tableTitle(info.name)));
        }
        found = found || m_active;
        return true;
    }

    bool row(const DbRow &row, QString *errorMessage) override {
        if (!m_active) {
            return true;
        }
        QStringList cells;
        for (int i = 0; i < row.size(); ++i) {
            cells.append(csvCell(m_table.columns[i], row.at(i)));
        }
        const QByteArray line = (cells.join(QLatin1Char(',')) + QStringLiteral("\r\n")).toUtf8();
        if (m_file->write(line) != line.size()) {
            return fail(errorMessage, QString::fromUtf8("写文件失败: %1").arg(m_file->errorString()));
        }
        ++rows;
        return true;
    }

    bool endTable(const ArchiveTableInfo &, QString *) override {
        m_active = false;
        return true;
    }

    bool found = false;
    qint64 rows = 0;

private:
    const CatalogTable &m_table;
    QSaveFile *m_file;
    bool m_active = false;
};

}  // namespace

bool archiveTableToCsv(const QString &archivePath, const QString &table, const QString &csvPath,
                       ArchiveSummary *summary, QString *errorMessage) {
    const CatalogTable *spec = findCatalogTable(table);
    if (spec == nullptr) {
        return fail(errorMessage, QString::fromUtf8("当前库结构里没有表 %1").arg(table));
    }
    ArchiveReader reader;
    if (!reader.open(archivePath, errorMessage)) {
        return false;
    }
    if (reader.manifest().findTable(table) == nullptr) {
        return fail(errorMessage, QString::fromUtf8("文件里没有%1").arg(tableTitle(table)));
    }
    QSaveFile file(csvPath);
    if (!file.open(QIODevice::WriteOnly)) {
        return fail(errorMessage, QString::fromUtf8("无法写入文件: %1").arg(file.errorString()));
    }
    const QByteArray head = QByteArray("\xEF\xBB\xBF")
                            + (columnNames(*spec).join(QLatin1Char(',')) + QStringLiteral("\r\n")).toUtf8();
    if (file.write(head) != head.size()) {
        file.cancelWriting();
        return fail(errorMessage, QString::fromUtf8("写文件失败: %1").arg(file.errorString()));
    }
    CsvExtractVisitor visitor(*spec, &file);
    if (!reader.read(&visitor, nullptr, errorMessage)) {
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        return fail(errorMessage, QString::fromUtf8("写文件失败: %1").arg(file.errorString()));
    }
    if (summary != nullptr) {
        *summary = ArchiveSummary();
        summary->path = csvPath;
        summary->tables = 1;
        summary->rows = visitor.rows;
    }
    return true;
}

bool previewTableCsv(arp::db::Database *db, const QString &table, const QString &path, ImportPreview *preview,
                     QString *errorMessage) {
    TablePreview one;
    if (!runCsvMerge(db, table, path, ConflictPolicy::Stop, false, nullptr, &one, nullptr, errorMessage)) {
        return false;
    }
    *preview = ImportPreview();
    preview->tables.append(one);
    return true;
}

bool importTableCsv(arp::db::Database *db, const QString &table, const QString &path, ConflictPolicy policy,
                    ArchiveProgress *progress, ArchiveSummary *summary, QString *errorMessage) {
    return runCsvMerge(db, table, path, policy, true, progress, nullptr, summary, errorMessage);
}

}  // namespace dbmaint
}  // namespace arp
