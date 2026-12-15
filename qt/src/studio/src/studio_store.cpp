#include "arp/studio/studio_store.h"

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/studio/record_buffer.h"
#include "column_labels.h"
#include "field_rules.h"
#include "arp/studio/schema.h"
#include "studio_ui.h"
#include "unit_model.h"

#include <QDateTime>
#include <QStringList>

namespace arp {
namespace studio {

namespace {

/* 标识符一律双引号，四种库都认（MySQL 的驱动会话开了 ANSI_QUOTES，arp/db/sql_dialect.h）。 */
QString quoteName(const QString &name) { return arp::db::SqlDialect::quote(name); }

/*
 * 占位符的写法按库（arp/db/sql_dialect.h）：Oracle、达梦的日期要 TO_DATE 指定格式，MySQL、SQLite 直接收文本。
 * 以前按「不是 SQLite 就是 Oracle」判断，MySQL 上也写了 TO_DATE，语句报错。
 */
QString valueSql(const arp::db::Database *db, const ColumnDef &column, const QString &value) {
    if (column.kind != ColumnKind::Date || db == nullptr || value.isEmpty()) {
        return QString(QLatin1Char('?'));
    }
    const arp::db::SqlDialect dialect = db->dialect();
    return value.size() > 10 ? dialect.dateSlot() : dialect.daySlot();
}

/* 空值：可空列写 NULL；非空列写空串。 */
arp::DbParam paramOf(const ColumnDef &column, const QString &value) {
    if (value.isEmpty() && !column.notNull) {
        return arp::DbParam::nullParam();
    }
    return arp::DbParam::text(value);
}

QString textOf(const arp::DbValue &value) {
    if (value.isNull()) {
        return QString();
    }
    if (value.isBytes()) {
        return QString::fromUtf8(value.bytes());
    }
    return value.text();
}

/* MySQL 把 Oracle NUMBER 映成 DECIMAL(38,10)，读回带 ".0000000000" 或尾部多余的 0；
 * 去掉小数点后多余的 0，使整数键、校验与展示在各库上一致。 */
QString normalizeDbNumber(const QString &text) {
    const QString trimmed = text.trimmed();
    const int dot = trimmed.indexOf(QLatin1Char('.'));
    if (dot < 0 || !isDecimalText(trimmed)) {
        return trimmed;
    }
    int end = trimmed.size();
    while (end > dot + 1 && trimmed.at(end - 1) == QLatin1Char('0')) {
        --end;
    }
    if (end == dot + 1) {
        --end;
    }
    QString out = trimmed.left(end);
    if (out == QLatin1String("-0")) {
        out = QStringLiteral("0");
    }
    return out;
}

/* 从数据库读回的单元格按列类型归一：数值去尾随零，ISO 日期（如 MySQL 的 T 和 .000）转成统一写法。 */
QString normalizeDbCell(const ColumnDef &column, const arp::DbValue &value) {
    const QString raw = textOf(value);
    if (raw.isEmpty()) {
        return raw;
    }
    if (column.kind == ColumnKind::Number) {
        return normalizeDbNumber(raw);
    }
    if (column.kind == ColumnKind::Date) {
        const QString trimmed = raw.trimmed();
        if (isDateText(trimmed)) {
            return trimmed;
        }
        const QDateTime parsed = arp::db::SqlDialect::dateOf(trimmed);
        if (parsed.isValid()) {
            return parsed.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        }
    }
    return raw;
}

/* 更新时不写回的列：BLOB 经 QString 往返会改坏内容；口令归系统维护，组态页不改。 */
bool writableColumn(const QString &table, const ColumnDef &column) {
    return column.kind != ColumnKind::Blob && !isPasswordColumn(table, column.name);
}

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

/* 版本记录里一行的标识：主键是整数时取它，否则写 0。 */
qint64 recordIdOf(const QString &key) {
    return arp::DbValue::textValue(key).toInteger(0);
}

QStringList allColumns(const TableDef &def) {
    QStringList names;
    for (int i = 0; i < def.columns.size(); ++i) {
        names.append(def.columns.at(i).name);
    }
    return names;
}

/* 模板点表（147 列，结构来自 oracle_structure.sql）按数据库方言拼 CREATE TABLE 语句。 */
QString createModelPointTableSql(const arp::db::SqlDialect &dialect, const QString &modelName,
                                 const TableDef &def) {
    QStringList cols;
    cols.reserve(def.columns.size());
    for (int c = 0; c < def.columns.size(); ++c) {
        const ColumnDef &col = def.columns.at(c);
        QString typeSql;
        if (dialect.oracleLike()) {
            typeSql = col.sqlType;
        } else if (dialect.kind() == arp::db::SqlDialect::Kind::MySql) {
            if (col.kind == ColumnKind::Number) {
                typeSql = QStringLiteral("DOUBLE");
            } else if (col.length >= 200 || col.length <= 0) {
                // MySQL 单行最大 65535 字节，147 列宽表长文本列用 TEXT 避免 ER_TOO_BIG_ROW_SIZE。
                typeSql = QStringLiteral("TEXT");
            } else {
                typeSql = QStringLiteral("VARCHAR(%1)").arg(col.length);
            }
        } else {
            typeSql =
                col.kind == ColumnKind::Number ? QStringLiteral("NUMERIC") : QStringLiteral("TEXT");
        }
        cols.append(quoteName(col.name) + QLatin1Char(' ') + typeSql);
    }
    return QStringLiteral("CREATE TABLE ") + quoteName(modelName) + QStringLiteral(" (") +
           cols.join(QStringLiteral(", ")) + QStringLiteral(")");
}

qint64 maxIntegerPrimaryKey(const StudioStore *store, const QString &table) {
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        return 0;
    }
    const int pk = def->indexOf(def->primaryKey);
    qint64 best = 0;
    const int count = store->rowCount(table);
    for (int r = 0; r < count; ++r) {
        qint64 val = 0;
        if (arp::DbValue::textValue(store->cell(table, r, pk)).readInteger(&val) && val > best) {
            best = val;
        }
    }
    return best;
}

void setRowCell(const TableDef &def, RecordRow *row, const char *column, const QString &value) {
    const int c = def.indexOf(QLatin1String(column));
    if (c >= 0 && c < row->size()) {
        (*row)[c] = value;
    }
}

}  // namespace

bool sameKey(const QString &left, const QString &right) {
    bool leftOk = false;
    bool rightOk = false;
    const QString a = canonicalInteger(left, &leftOk);
    const QString b = canonicalInteger(right, &rightOk);
    if (leftOk && rightOk) {
        return a == b;
    }
    return left.trimmed() == right.trimmed();
}

StudioStore::StudioStore(QObject *parent)
    : QObject(parent),
      m_modelFallbackSource(nullptr),
      m_database(nullptr),
      m_ownedDatabase(nullptr),
      m_batchDepth(0),
      m_batchDirty(false),
      m_ownTransaction(false),
      m_batchWrote(false),
      m_batchFailed(false),
      m_hasBatchSnapshot(false) {}

StudioStore::~StudioStore() {
    detach();
}

bool StudioStore::dbBacked() const {
    return m_database != nullptr && m_database->isOpen();
}

arp::db::Database *StudioStore::database() const {
    return dbBacked() ? m_database : nullptr;
}

bool StudioStore::attach(arp::db::Database *database, QString *error) {
    return attachInternal(database, false, error);
}

bool StudioStore::attachInternal(arp::db::Database *database, bool takeOwnership, QString *error) {
    if (database == nullptr || !database->isOpen()) {
        setError(error, StudioUi::tr("配置库没有打开"));
        return false;
    }
    arp::db::Database *previous = m_database;
    m_database = database;
    QHash<QString, QVector<RecordRow> > loaded;
    if (!loadTables(&loaded, error)) {
        m_database = previous;
        return false;
    }
    arp::db::Database *oldOwned = m_ownedDatabase;
    const bool dbChanged = (previous != database);
    const bool releasingOwned = (oldOwned != nullptr && oldOwned != database);
    if (dbChanged || releasingOwned) {
        // 释放旧连接前先发解绑信号（此时旧连接仍有效），通知外部观察者立即清空旧 Database*。
        m_database = previous;
        emit databaseAboutToChange();
    }
    m_database = database;
    m_ownedDatabase = takeOwnership ? database : nullptr;
    if (releasingOwned) {
        oldOwned->close();
        delete oldOwned;
    }
    m_rows = loaded;
    m_fixturePoints.clear();
    m_fixtureIcdBytes.clear();
    if (dbChanged) {
        emit databaseChanged(m_database);
    }
    notifyChanged();
    return true;
}

bool StudioStore::connectDb(const QString &iniPath, QString *error) {
    arp::db::DatabaseConfig config;
    if (!arp::db::Database::loadConfig(iniPath, &config, error)) {
        return false;
    }
    return connectDb(config, error);
}

bool StudioStore::connectDb(const arp::db::DatabaseConfig &config, QString *error) {
    arp::db::Database *db = new arp::db::Database();
    if (!db->loadFromConfig(config, QString(), error) || !db->open(error)) {
        delete db;
        return false;
    }
    return adopt(db, error);
}

bool StudioStore::adopt(arp::db::Database *database, QString *error) {
    if (!attachInternal(database, true, error)) {
        if (database != nullptr) {
            database->close();
            delete database;
        }
        return false;
    }
    return true;
}

void StudioStore::detach() {
    const bool hadDatabase = (m_database != nullptr || m_ownedDatabase != nullptr);
    if (hadDatabase) {
        emit databaseAboutToChange();
    }
    m_database = nullptr;
    if (m_ownedDatabase != nullptr) {
        m_ownedDatabase->close();
        delete m_ownedDatabase;
        m_ownedDatabase = nullptr;
    }
    if (hadDatabase) {
        emit databaseChanged(nullptr);
    }
}

bool StudioStore::reload(QString *error) {
    if (!dbBacked()) {
        return true;
    }
    QHash<QString, QVector<RecordRow> > loaded;
    if (!loadTables(&loaded, error)) {
        return false;
    }
    m_rows = loaded;
    notifyChanged();
    return true;
}

int StudioStore::columnIndex(const QString &table, const QString &column) const {
    const TableDef *def = findTable(table);
    return def == nullptr ? -1 : def->indexOf(column);
}

int StudioStore::rowCount(const QString &table) const {
    return m_rows.value(table).size();
}

QString StudioStore::cell(const QString &table, int row, int column) const {
    const QHash<QString, QVector<RecordRow> >::const_iterator it = m_rows.constFind(table);
    if (it == m_rows.constEnd() || row < 0 || row >= it->size()) {
        return QString();
    }
    const RecordRow &values = it->at(row);
    if (column < 0 || column >= values.size()) {
        return QString();
    }
    return values.at(column);
}

QString StudioStore::cell(const QString &table, int row, const QString &column) const {
    return cell(table, row, columnIndex(table, column));
}

RecordRow StudioStore::row(const QString &table, int index) const {
    const QHash<QString, QVector<RecordRow> >::const_iterator it = m_rows.constFind(table);
    if (it == m_rows.constEnd() || index < 0 || index >= it->size()) {
        return RecordRow();
    }
    return it->at(index);
}

int StudioStore::findRow(const QString &table, const QString &column, const QString &value) const {
    const int index = columnIndex(table, column);
    if (index < 0) {
        return -1;
    }
    const int count = rowCount(table);
    for (int r = 0; r < count; ++r) {
        if (sameKey(cell(table, r, index), value)) {
            return r;
        }
    }
    return -1;
}

QString StudioStore::primaryKeyOf(const QString &table, int row) const {
    const TableDef *def = findTable(table);
    return def == nullptr ? QString() : cell(table, row, def->primaryKey);
}

RecordRow StudioStore::blankRow(const QString &table) const {
    RecordRow values;
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        return values;
    }
    for (int i = 0; i < def->columns.size(); ++i) {
        values.append(blankValue(def->columns.at(i)));
    }
    return values;
}

QString StudioStore::suggestId(const QString &table, const QStringList &extra) const {
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        return QStringLiteral("1");
    }
    const int index = def->indexOf(def->primaryKey);
    qint64 best = 0;
    const int count = rowCount(table);
    for (int r = 0; r < count; ++r) {
        qint64 value = 0;
        if (arp::DbValue::textValue(cell(table, r, index)).readInteger(&value) && value > best) {
            best = value;
        }
    }
    for (int i = 0; i < extra.size(); ++i) {
        qint64 value = 0;
        if (arp::DbValue::textValue(extra.at(i)).readInteger(&value) && value > best) {
            best = value;
        }
    }
    return QString::number(best + 1);
}

bool StudioStore::validate(const QString &table, const RecordRow &input, int editingRow,
                           RecordRow *normalized, QString *error) const {
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        setError(error, StudioUi::tr("未知表 %1").arg(table));
        return false;
    }
    if (input.size() != def->columns.size()) {
        setError(error, StudioUi::tr("字段数量与 %1 的列不一致").arg(tableLabel(table)));
        return false;
    }
    RecordRow values = input;
    for (int i = 0; i < def->columns.size(); ++i) {
        const ColumnDef &column = def->columns.at(i);
        QString text;
        if (!checkField(table, column, column.name == def->primaryKey, values.at(i), &text, error)) {
            return false;
        }
        values[i] = text;
    }
    const int pk = def->indexOf(def->primaryKey);
    const QString id = values.at(pk);
    if (id.isEmpty()) {
        setError(error, StudioUi::tr("%1 不能为空").arg(columnLabel(def->primaryKey)));
        return false;
    }
    const int count = rowCount(table);
    for (int r = 0; r < count; ++r) {
        if (r != editingRow && sameKey(cell(table, r, pk), id)) {
            setError(error, StudioUi::tr("%1 %2 已存在").arg(columnLabel(def->primaryKey), id));
            return false;
        }
    }
    const QStringList signalProblems = checkSignalRowRules(table, values);
    if (!signalProblems.isEmpty()) {
        setError(error, signalProblems.first());
        return false;
    }
    if (normalized != nullptr) {
        *normalized = values;
    }
    return true;
}

bool StudioStore::insertRow(const QString &table, const RecordRow &input, QString *error) {
    beginBatch();
    return finishSingle(doInsert(table, input, error), error);
}

bool StudioStore::doInsert(const QString &table, const RecordRow &input, QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    RecordRow normalized;
    if (!validate(table, input, -1, &normalized, why)) {
        return noteStep(false, false, *why);
    }
    if (dbBacked()) {
        if (!dbInsert(table, normalized, why)) {
            return noteStep(false, false, *why);
        }
        const TableDef *def = findTable(table);
        recordChange(arp::operate::OnlineModifyChange::insert(
            table, recordIdOf(normalized.value(def->indexOf(def->primaryKey)))));
    }
    m_rows[table].append(normalized);
    notifyChanged();
    return noteStep(true, dbBacked(), QString());
}

bool StudioStore::updateRow(const QString &table, int index, const RecordRow &input,
                            QString *error) {
    beginBatch();
    return finishSingle(doUpdate(table, index, input, error), error);
}

bool StudioStore::doUpdate(const QString &table, int index, const RecordRow &input,
                           QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    const TableDef *def = findTable(table);
    if (def == nullptr || index < 0 || index >= rowCount(table)) {
        setError(why, StudioUi::tr("记录不存在"));
        return noteStep(false, false, *why);
    }
    RecordRow normalized;
    if (!validate(table, input, index, &normalized, why)) {
        return noteStep(false, false, *why);
    }
    if (dbBacked()) {
        if (!dbUpdate(table, primaryKeyOf(table, index), normalized, allColumns(*def), why)) {
            return noteStep(false, false, *why);
        }
        recordChange(arp::operate::OnlineModifyChange::update(
            table, recordIdOf(normalized.value(def->indexOf(def->primaryKey)))));
    }
    /* 不写库的列在缓存里也保持原值。 */
    RecordRow &stored = m_rows[table][index];
    for (int c = 0; c < def->columns.size(); ++c) {
        if (writableColumn(table, def->columns.at(c))) {
            stored[c] = normalized.at(c);
        }
    }
    notifyChanged();
    return noteStep(true, dbBacked(), QString());
}

bool StudioStore::updateCells(const QString &table, int index,
                              const QHash<QString, QString> &values, QString *error) {
    beginBatch();
    return finishSingle(doUpdateCells(table, index, values, error), error);
}

bool StudioStore::doUpdateCells(const QString &table, int index,
                                const QHash<QString, QString> &values, QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    const TableDef *def = findTable(table);
    if (def == nullptr || index < 0 || index >= rowCount(table)) {
        setError(why, StudioUi::tr("记录不存在"));
        return noteStep(false, false, *why);
    }
    RecordRow next = row(table, index);
    QStringList columns;
    for (QHash<QString, QString>::const_iterator it = values.constBegin();
         it != values.constEnd(); ++it) {
        const int c = def->indexOf(it.key());
        if (c < 0) {
            setError(why, StudioUi::tr("%1 没有列 %2").arg(table, it.key()));
            return noteStep(false, false, *why);
        }
        next[c] = it.value();
        columns.append(it.key());
    }
    RecordRow normalized;
    if (!validate(table, next, index, &normalized, why)) {
        return noteStep(false, false, *why);
    }
    if (columns.isEmpty()) {
        return true;
    }
    if (dbBacked()) {
        if (!dbUpdate(table, primaryKeyOf(table, index), normalized, columns, why)) {
            return noteStep(false, false, *why);
        }
        recordChange(arp::operate::OnlineModifyChange::update(
            table, recordIdOf(normalized.value(def->indexOf(def->primaryKey)))));
    }
    RecordRow &stored = m_rows[table][index];
    for (int i = 0; i < columns.size(); ++i) {
        const int c = def->indexOf(columns.at(i));
        if (writableColumn(table, def->columns.at(c))) {
            stored[c] = normalized.at(c);
        }
    }
    notifyChanged();
    return noteStep(true, dbBacked(), QString());
}

bool StudioStore::hasReference(const QString &table, const QString &column,
                               const QString &id) const {
    return !id.isEmpty() && findRow(table, column, id) >= 0;
}

bool StudioStore::canRemove(const QString &table, int index, QString *error) const {
    const TableDef *def = findTable(table);
    if (def == nullptr || index < 0 || index >= rowCount(table)) {
        setError(error, StudioUi::tr("记录不存在"));
        return false;
    }
    const QString id = cell(table, index, def->primaryKey);
    struct Link {
        const char *owner;
        const char *table;
        const char *column;
    };
    /* 不建外键，删除前在缓存里查引用。 */
    static const Link kLinks[] = {
        {"CFGSITE", "CFGBAY", "SITEID"},         {"CFGSITE", "RTUNITINFO", "SITEID"},
        {"CFGSITE", "RTNODEINFO", "SITEID"},     {"CFGSITE", "RTANALOG", "SITEID"},
        {"CFGSITE", "RTDIGITAL", "SITEID"},      {"CFGSITE", "RTCONTROL", "SITEID"},
        {"CFGSITE", "RTPOWER", "SITEID"},        {"CFGSITE", "ARPSET", "SITEID"},
        {"CFGBAY", "CFGEQUIP", "BAYID"},         {"CFGBAY", "RTUNITINFO", "BAYID"},
        {"CFGBAY", "RTANALOG", "BAYID"},         {"CFGBAY", "RTDIGITAL", "BAYID"},
        {"CFGBAY", "RTCONTROL", "BAYID"},        {"CFGBAY", "RTPOWER", "BAYID"},
        {"CFGBAY", "ARPSET", "BAYID"},           {"CFGEQUIP", "RTANALOG", "EQUIPID"},
        {"CFGEQUIP", "RTDIGITAL", "EQUIPID"},    {"CFGEQUIP", "RTCONTROL", "EQUIPID"},
        {"CFGEQUIP", "RTPOWER", "EQUIPID"},      {"CFGEQUIP", "ARPSET", "EQUIPID"},
        {"RTUNITINFO", "RTANALOG", "UNITID"},    {"RTUNITINFO", "RTDIGITAL", "UNITID"},
        {"RTUNITINFO", "RTCONTROL", "UNITID"},   {"RTUNITINFO", "RTPOWER", "UNITID"},
        {"RTUNITINFO", "ARPSET", "UNITID"},      {"RTUNITINFO", "CFGEQUIP", "LINKUNITID"},
        {"RTUNITINFO", "CFGAGVCUNIT", "UNITID"}, {"RTUNITINFO", "CFGAGVCVIRTUAL", "VIRTUALUNITID"},
        {"RTUNITINFO", "RTNODEINFO", "RELATEDUNITID"},
        {"CFGEQUIP", "SEQCTRLTICKETITEM", "DEVICEID"},
        {"CFGEQUIP", "WFEQUIPLOCK", "EQUIPID"},  {"CFGEQUIP", "CFGWFEQUIPLOCK", "EQUIPID"},
        {"CFGEQUIP", "WFTICKETITEM", "EQUIPID"},
        {"RTCONTROL", "SEQCTRLTICKET", "LINKSEQYKID"},
        {"CFGUNITMODEL", "RTUNITINFO", "UNITMODELID"},
        {"CFGSYSUSERGROUP", "CFGSYSUSER", "USERGROUPID"},
    };
    for (size_t i = 0; i < sizeof(kLinks) / sizeof(kLinks[0]); ++i) {
        if (table == QLatin1String(kLinks[i].owner) &&
            hasReference(QLatin1String(kLinks[i].table), QLatin1String(kLinks[i].column), id)) {
            setError(error, StudioUi::tr("%1 %2 仍被%3引用，不能删除")
                                .arg(tableLabel(table), id,
                                     tableLabel(QLatin1String(kLinks[i].table))));
            return false;
        }
    }
    return true;
}

bool StudioStore::removeRow(const QString &table, int index, QString *error) {
    beginBatch();
    return finishSingle(doRemove(table, index, error), error);
}

bool StudioStore::removeRowsWhere(const QString &table, const QString &column, const QString &value,
                                  QString *error) {
    const int colIdx = columnIndex(table, column);
    if (colIdx < 0) {
        return true;
    }
    for (int r = rowCount(table) - 1; r >= 0; --r) {
        if (!sameKey(cell(table, r, colIdx), value)) {
            continue;
        }
        const QString key = primaryKeyOf(table, r);
        if (dbBacked()) {
            if (!dbDelete(table, key, error)) {
                return false;
            }
            m_batchWrote = m_batchWrote || (m_batchDepth > 0);
            recordChange(arp::operate::OnlineModifyChange::remove(table, recordIdOf(key)));
        }
        m_rows[table].removeAt(r);
        notifyChanged();
    }
    return true;
}

bool StudioStore::prepareModelPointTable(const QString &modelName, bool *createdOut,
                                         QString *error) {
    if (createdOut != nullptr) {
        *createdOut = false;
    }
    const QString trimmed = modelName.trimmed();
    if (trimmed.isEmpty()) {
        setError(error, StudioUi::tr("模板名称为空"));
        return false;
    }
    if (findTable(trimmed) != nullptr) {
        setError(error, StudioUi::tr("模板名称 %1 与系统表重名，不能作为模板点表").arg(trimmed));
        return false;
    }
    if (!dbBacked()) {
        return true;
    }
    QList<arp::DbRow> probe;
    QString probeError;
    if (m_database->queryRows(QStringLiteral("SELECT COUNT(*) FROM ") + quoteName(trimmed),
                              QList<arp::DbParam>(), &probe, &probeError)) {
        return true;
    }
    const QString ddl =
        createModelPointTableSql(m_database->dialect(), trimmed, unitModelPointTable());
    if (!m_database->exec(ddl, error)) {
        return false;
    }
    if (createdOut != nullptr) {
        *createdOut = true;
    }
    return true;
}

void StudioStore::dropModelPointTable(const QString &modelName) {
    const QString trimmed = modelName.trimmed();
    if (!dbBacked() || trimmed.isEmpty() || findTable(trimmed) != nullptr) {
        return;
    }
    QList<arp::DbRow> probe;
    QString ignored;
    if (m_database->queryRows(QStringLiteral("SELECT COUNT(*) FROM ") + quoteName(trimmed),
                              QList<arp::DbParam>(), &probe, &ignored)) {
        m_database->exec(QStringLiteral("DROP TABLE ") + quoteName(trimmed), &ignored);
    }
}

bool StudioStore::ensureModelPointTable(const QString &modelName, QString *error) {
    if (!dbBacked()) {
        return true;
    }
    QList<arp::DbRow> probe;
    QString probeError;
    if (m_database->queryRows(QStringLiteral("SELECT COUNT(*) FROM ") + quoteName(modelName),
                              QList<arp::DbParam>(), &probe, &probeError)) {
        return true;
    }
    // 未在 CFGUNITMODEL 登记的表名一律拒绝，不建孤立表；已登记的模板按 147 列标准模板表结构建表。
    if (findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELNAME"), modelName) < 0) {
        setError(error, StudioUi::tr("库里没有模板点表 %1，且未在装置模板表登记，不能自动新建：%2")
                            .arg(modelName, probeError));
        return false;
    }
    if (findTable(modelName) != nullptr) {
        setError(error, StudioUi::tr("模板名称 %1 与系统表重名，不能作为模板点表").arg(modelName));
        return false;
    }
    const QString ddl =
        createModelPointTableSql(m_database->dialect(), modelName, unitModelPointTable());
    if (!m_database->exec(ddl, error)) {
        return false;
    }
    return true;
}

bool StudioStore::doRemove(const QString &table, int index, QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    if (!canRemove(table, index, why)) {
        return noteStep(false, false, *why);
    }
    const QString key = primaryKeyOf(table, index);
    QString droppedModelName;
    if (table == QLatin1String("CFGUNITMODEL")) {
        droppedModelName = cell(table, index, QStringLiteral("UNITMODELNAME")).trimmed();
        static const char *const kModel61850Tables[] = {"LDTABLE61850",       "RCBTABLE61850",
                                                        "SGCBTABLE61850",     "GOCBTABLE61850",
                                                        "VARASSOCTABLE61850", "SOEASSOCTABLE61850"};
        for (size_t i = 0; i < sizeof(kModel61850Tables) / sizeof(kModel61850Tables[0]); ++i) {
            if (!removeRowsWhere(QLatin1String(kModel61850Tables[i]), QStringLiteral("MODELID"),
                                 key, why)) {
                return noteStep(false, false, *why);
            }
        }
    } else if (table == QLatin1String("RTUNITINFO")) {
        if (!removeRowsWhere(QStringLiteral("VARASSOCTABLE61850"), QStringLiteral("DEVICEID"), key,
                             why) ||
            !removeRowsWhere(QStringLiteral("SOEASSOCTABLE61850"), QStringLiteral("DEVICEID"), key,
                             why)) {
            return noteStep(false, false, *why);
        }
    } else if (table == QLatin1String("RTANALOG") || table == QLatin1String("RTDIGITAL")) {
        const QString appType =
            table == QLatin1String("RTANALOG") ? QStringLiteral("1") : QStringLiteral("2");
        const QString varTable = QStringLiteral("VARASSOCTABLE61850");
        const int linkCol = columnIndex(varTable, QStringLiteral("SCADALINKID"));
        const int typeCol = columnIndex(varTable, QStringLiteral("APPDATATYPE"));
        for (int r = rowCount(varTable) - 1; r >= 0; --r) {
            if (sameKey(cell(varTable, r, linkCol), key) &&
                sameKey(cell(varTable, r, typeCol), appType)) {
                const QString varKey = primaryKeyOf(varTable, r);
                if (dbBacked()) {
                    if (!dbDelete(varTable, varKey, why)) {
                        return noteStep(false, false, *why);
                    }
                    recordChange(
                        arp::operate::OnlineModifyChange::remove(varTable, recordIdOf(varKey)));
                }
                m_rows[varTable].removeAt(r);
            }
        }
        if (table == QLatin1String("RTDIGITAL")) {
            if (!removeRowsWhere(QStringLiteral("SOEASSOCTABLE61850"),
                                 QStringLiteral("SCADALINKID"), key, why)) {
                return noteStep(false, false, *why);
            }
        }
    }
    if (table == QLatin1String("RTANALOG") || table == QLatin1String("RTPOWER")) {
        const QString sigType =
            table == QLatin1String("RTANALOG") ? QStringLiteral("1") : QStringLiteral("3");
        const QString hTable = QStringLiteral("HTDAYSTORE");
        const int typeCol = columnIndex(hTable, QStringLiteral("SIGTYPE"));
        const int idCol = columnIndex(hTable, QStringLiteral("SIGID"));
        for (int r = rowCount(hTable) - 1; r >= 0; --r) {
            if (sameKey(cell(hTable, r, typeCol), sigType) &&
                sameKey(cell(hTable, r, idCol), key)) {
                const QString hKey = primaryKeyOf(hTable, r);
                if (dbBacked()) {
                    if (!dbDelete(hTable, hKey, why)) {
                        return noteStep(false, false, *why);
                    }
                    recordChange(
                        arp::operate::OnlineModifyChange::remove(hTable, recordIdOf(hKey)));
                }
                m_rows[hTable].removeAt(r);
            }
        }
    }
    if (dbBacked()) {
        if (!dbDelete(table, key, why)) {
            return noteStep(false, false, *why);
        }
        recordChange(arp::operate::OnlineModifyChange::remove(table, recordIdOf(key)));
        if (!droppedModelName.isEmpty() && findTable(droppedModelName) == nullptr) {
            if (m_batchDepth > 0 && m_ownTransaction) {
                if (!m_pendingDropTables.contains(droppedModelName)) {
                    m_pendingDropTables.append(droppedModelName);
                }
            } else {
                dropModelPointTable(droppedModelName);
            }
        }
    }
    if (table == QLatin1String("CFGUNITMODEL")) {
        m_fixturePoints.remove(droppedModelName);
        m_fixtureIcdBytes.remove(key);
    }
    m_rows[table].removeAt(index);
    notifyChanged();
    return noteStep(true, dbBacked(), QString());
}

/* 合成数据不是组态修改：写库（接库时）但不记版本。 */
bool StudioStore::appendFixture(const QString &table, const RecordRow &input, QString *error) {
    beginBatch();
    QString local;
    QString *why = error != nullptr ? error : &local;
    const TableDef *def = findTable(table);
    if (def == nullptr || input.size() != def->columns.size()) {
        setError(why, StudioUi::tr("示例记录与 %1 的列不一致").arg(table));
        return finishSingle(noteStep(false, false, *why), error);
    }
    for (int i = 0; i < def->columns.size(); ++i) {
        const ColumnDef &column = def->columns.at(i);
        bool ok = true;
        if (column.kind == ColumnKind::Number && !input.at(i).isEmpty()) {
            canonicalNumber(input.at(i), &ok);
        }
        if (!ok) {
            setError(why, StudioUi::tr("示例记录中 %1 不是数字").arg(column.name));
            return finishSingle(noteStep(false, false, *why), error);
        }
    }
    if (dbBacked() && !dbInsert(table, input, why)) {
        return finishSingle(noteStep(false, false, *why), error);
    }
    m_rows[table].append(input);
    notifyChanged();
    return finishSingle(noteStep(true, dbBacked(), QString()), error);
}

void StudioStore::setFixtureModelPoints(const QString &modelName, const QVector<RecordRow> &rows) {
    m_fixturePoints.insert(modelName, rows);
}

void StudioStore::buildCheckSnapshot(const QList<const RecordBuffer *> &overlays,
                                     StudioStore *out) const {
    if (out == nullptr || out == this) {
        return;
    }
    out->detach();
    out->m_rows = m_rows;
    out->m_fixturePoints = m_fixturePoints;
    out->m_fixtureIcdBytes = m_fixtureIcdBytes;
    out->m_modelFallbackSource = this;

    for (int b = 0; b < overlays.size(); ++b) {
        const RecordBuffer *buf = overlays.at(b);
        if (buf == nullptr) {
            continue;
        }
        const QString table = buf->table();
        const TableDef *def = buf->definition();
        if (def == nullptr) {
            continue;
        }
        const int pkCol = def->indexOf(def->primaryKey);
        if (pkCol < 0) {
            continue;
        }
        const RecordBuffer::Snapshot snap = buf->snapshot();
        QVector<RecordRow> &rows = out->m_rows[table];

        // 1) 在编辑副本中已被删除（不在当前 lines 中）的已载入行，从快照里先行移除。
        for (int i = 0; i < snap.loadedKeys.size(); ++i) {
            const QString &loadedKey = snap.loadedKeys.at(i);
            bool kept = false;
            for (int j = 0; j < snap.lines.size(); ++j) {
                if (!snap.lines.at(j).originalKey.isEmpty() &&
                    sameKey(snap.lines.at(j).originalKey, loadedKey)) {
                    kept = true;
                    break;
                }
            }
            if (!kept) {
                for (int r = rows.size() - 1; r >= 0; --r) {
                    if (pkCol < rows.at(r).size() && sameKey(rows.at(r).at(pkCol), loadedKey)) {
                        rows.removeAt(r);
                    }
                }
            }
        }

        // 2) 将编辑副本里改过的列与新加的行叠加进快照。
        for (int j = 0; j < snap.lines.size(); ++j) {
            const RecordBuffer::Line &line = snap.lines.at(j);
            if (line.values.size() != def->columns.size()) {
                continue;
            }
            if (!line.originalKey.isEmpty()) {
                int targetRow = -1;
                for (int r = 0; r < rows.size(); ++r) {
                    if (pkCol < rows.at(r).size() &&
                        sameKey(rows.at(r).at(pkCol), line.originalKey)) {
                        targetRow = r;
                        break;
                    }
                }
                if (targetRow >= 0) {
                    if (line.original.size() == line.values.size()) {
                        for (int c = 0; c < line.values.size(); ++c) {
                            if (line.values.at(c) != line.original.at(c)) {
                                rows[targetRow][c] = line.values.at(c);
                            }
                        }
                    } else {
                        rows[targetRow] = line.values;
                    }
                } else {
                    rows.append(line.values);
                }
            } else {
                rows.append(line.values);
            }
        }
    }
}

bool StudioStore::loadModelIcd(const QString &modelId, QByteArray *bytes, QString *error) const {
    if (bytes == nullptr) {
        return false;
    }
    bytes->clear();
    if (!dbBacked()) {
        const QHash<QString, QByteArray>::const_iterator it = m_fixtureIcdBytes.constFind(modelId);
        if (it != m_fixtureIcdBytes.constEnd() && !it.value().isEmpty()) {
            *bytes = it.value();
            return true;
        }
        if (m_modelFallbackSource != nullptr) {
            return m_modelFallbackSource->loadModelIcd(modelId, bytes, error);
        }
        return false;
    }
    QList<arp::DbParam> params;
    params.append(arp::DbParam::text(modelId));
    const QString sql = QStringLiteral("SELECT ") + quoteName(QStringLiteral("ICDFILE")) +
                        QStringLiteral(" FROM ") + quoteName(QStringLiteral("CFGUNITMODEL")) +
                        QStringLiteral(" WHERE ") + quoteName(QStringLiteral("UNITMODELID")) +
                        QStringLiteral(" = ?");
    QList<arp::DbRow> rows;
    QString queryError;
    if (!m_database->queryRows(sql, params, &rows, &queryError)) {
        setError(error, queryError);
        return false;
    }
    if (rows.isEmpty() || rows.first().isEmpty() || rows.first().first().isNull()) {
        return false;
    }
    const arp::DbValue &blob = rows.first().first();
    *bytes = blob.isBytes() ? blob.bytes() : blob.text().toUtf8();
    return !bytes->isEmpty();
}

bool StudioStore::loadModelPoints(const QString &modelName, QVector<RecordRow> *rows,
                                  QString *error) const {
    if (rows == nullptr) {
        return false;
    }
    rows->clear();
    if (modelName.trimmed().isEmpty()) {
        setError(error, StudioUi::tr("模板名称为空"));
        return false;
    }
    if (!dbBacked()) {
        if (m_fixturePoints.contains(modelName) || m_modelFallbackSource == nullptr) {
            *rows = m_fixturePoints.value(modelName);
            return true;
        }
        return m_modelFallbackSource->loadModelPoints(modelName, rows, error);
    }
    const TableDef &def = unitModelPointTable();
    QStringList names;
    for (int c = 0; c < def.columns.size(); ++c) {
        names.append(quoteName(def.columns.at(c).name));
    }
    /* 表名来自数据行，只做标识符转义，不拼接其他内容。 */
    const QString sql = QStringLiteral("SELECT ") + names.join(QStringLiteral(", ")) +
                        QStringLiteral(" FROM ") + quoteName(modelName) +
                        QStringLiteral(" ORDER BY ") + quoteName(def.primaryKey);
    QList<arp::DbRow> result;
    QString queryError;
    if (!m_database->queryRows(sql, QList<arp::DbParam>(), &result, &queryError)) {
        // 同名模板点表不存在时：若该模板在 CFGUNITMODEL 中存有 ICDFILE，则按 ICD 解析返回点表。
        const int modelRow = findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELNAME"), modelName);
        if (modelRow >= 0) {
            const QString modelId = primaryKeyOf(QStringLiteral("CFGUNITMODEL"), modelRow);
            QList<arp::DbRow> icdRows;
            QString icdQueryErr;
            QList<arp::DbParam> params;
            params.append(arp::DbParam::text(modelId));
            const QString icdSql = QStringLiteral("SELECT ") + quoteName(QStringLiteral("ICDFILE")) +
                                   QStringLiteral(" FROM ") + quoteName(QStringLiteral("CFGUNITMODEL")) +
                                   QStringLiteral(" WHERE ") + quoteName(QStringLiteral("UNITMODELID")) +
                                   QStringLiteral(" = ?");
            if (m_database->queryRows(icdSql, params, &icdRows, &icdQueryErr) && !icdRows.isEmpty() &&
                !icdRows.first().isEmpty() && !icdRows.first().first().isNull()) {
                const arp::DbValue &blob = icdRows.first().first();
                const QByteArray raw = blob.isBytes() ? blob.bytes() : blob.text().toUtf8();
                IcdUnitModel parsed;
                QString parseErr;
                const QString targetIed =
                    cell(QStringLiteral("CFGUNITMODEL"), modelRow, QStringLiteral("SERVERNAME61850"))
                        .trimmed();
                if (!raw.isEmpty() &&
                    readIcdUnitModelBytes(raw, modelName, &parsed, &parseErr, targetIed)) {
                    *rows = parsed.points;
                    return true;
                }
            }
        }
        setError(error, queryError);
        return false;
    }
    for (int r = 0; r < result.size(); ++r) {
        RecordRow line;
        for (int c = 0; c < def.columns.size(); ++c) {
            line.append(c < result.at(r).size()
                            ? normalizeDbCell(def.columns.at(c), result.at(r).at(c))
                            : QString());
        }
        rows->append(line);
    }
    return true;
}

bool StudioStore::saveModelPoints(const QString &modelName, const QVector<RecordRow> &rows,
                                  QString *error) {
    if (m_batchDepth == 0 && dbBacked() && !m_database->inTransaction()) {
        if (!ensureModelPointTable(modelName, error)) {
            return false;
        }
    }
    beginBatch();
    return finishSingle(doSaveModelPoints(modelName, rows, error), error);
}

bool StudioStore::saveModelIcd(const QString &modelId, const QString &modelName,
                               const IcdModelData &data, QString *error) {
    if (m_batchDepth == 0 && dbBacked() && !m_database->inTransaction()) {
        if (!ensureModelPointTable(modelName, error)) {
            return false;
        }
    }
    beginBatch();
    return finishSingle(doSaveModelIcd(modelId, modelName, data, error), error);
}

bool StudioStore::syncUnit61850Assoc(const QString &unitId, QString *error) {
    beginBatch();
    return finishSingle(doSyncUnit61850Assoc(unitId, error), error);
}

bool StudioStore::doSaveModelIcd(const QString &modelId, const QString &modelName,
                                 const IcdModelData &data, QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    if (modelName.trimmed().isEmpty() || modelId.trimmed().isEmpty()) {
        setError(why, StudioUi::tr("模板编号或名称为空"));
        return noteStep(false, false, *why);
    }
    // 1. 写入 CFGUNITMODEL.ICDFILE（原始字节）。
    if (dbBacked()) {
        QList<arp::DbParam> params;
        params.append(arp::DbParam::bytes(data.rawBytes));
        params.append(arp::DbParam::text(modelId));
        const QString sql = QStringLiteral("UPDATE ") + quoteName(QStringLiteral("CFGUNITMODEL")) +
                            QStringLiteral(" SET ") + quoteName(QStringLiteral("ICDFILE")) +
                            QStringLiteral(" = ? WHERE ") + quoteName(QStringLiteral("UNITMODELID")) +
                            QStringLiteral(" = ?");
        if (!m_database->execParams(sql, params, why)) {
            return noteStep(false, false, *why);
        }
        m_batchWrote = m_batchWrote || (m_batchDepth > 0);
        recordChange(arp::operate::OnlineModifyChange::update(QStringLiteral("CFGUNITMODEL"),
                                                              recordIdOf(modelId)));
    } else {
        m_fixtureIcdBytes.insert(modelId, data.rawBytes);
    }

    // 2. 替换 LDTABLE61850。
    {
        const QString table = QStringLiteral("LDTABLE61850");
        const TableDef *def = findTable(table);
        if (!removeRowsWhere(table, QStringLiteral("MODELID"), modelId, why)) {
            return noteStep(false, false, *why);
        }
        qint64 nextId = maxIntegerPrimaryKey(this, table);
        for (int i = 0; def != nullptr && i < data.logicalDevices.size(); ++i) {
            const QString ldRef = clipUtf8Bytes(data.logicalDevices.at(i).trimmed(), 80);
            if (ldRef.isEmpty()) {
                continue;
            }
            ++nextId;
            RecordRow row = blankRow(table);
            setRowCell(*def, &row, "ID", QString::number(nextId));
            setRowCell(*def, &row, "MODELID", modelId);
            setRowCell(*def, &row, "LDREF", ldRef);
            if (!doInsert(table, row, why)) {
                return false;
            }
        }
    }

    // 3. 替换 RCBTABLE61850。
    {
        const QString table = QStringLiteral("RCBTABLE61850");
        const TableDef *def = findTable(table);
        if (!removeRowsWhere(table, QStringLiteral("MODELID"), modelId, why)) {
            return noteStep(false, false, *why);
        }
        qint64 nextId = maxIntegerPrimaryKey(this, table);
        for (int i = 0; def != nullptr && i < data.rcbs.size(); ++i) {
            const IcdRcbRecord &rec = data.rcbs.at(i);
            const QString ldName = clipUtf8Bytes(rec.ldName.trimmed(), 80);
            const QString rcbName = clipUtf8Bytes(rec.rcbName.trimmed(), 80);
            const QString dsName = clipUtf8Bytes(rec.dataSetName.trimmed(), 80);
            if (ldName.isEmpty() || rcbName.isEmpty() || dsName.isEmpty()) {
                continue;
            }
            ++nextId;
            RecordRow row = blankRow(table);
            setRowCell(*def, &row, "ID", QString::number(nextId));
            setRowCell(*def, &row, "MODELID", modelId);
            setRowCell(*def, &row, "LDNAME", ldName);
            setRowCell(*def, &row, "RCBNAME", rcbName);
            setRowCell(*def, &row, "DATASETNAME", dsName);
            if (!doInsert(table, row, why)) {
                return false;
            }
        }
    }

    // 4. 替换 SGCBTABLE61850（模板导入期 DEVICEID 固定写 0，运行时按 MODELID 关联各装置）。
    {
        const QString table = QStringLiteral("SGCBTABLE61850");
        const TableDef *def = findTable(table);
        if (!removeRowsWhere(table, QStringLiteral("MODELID"), modelId, why)) {
            return noteStep(false, false, *why);
        }
        qint64 nextId = maxIntegerPrimaryKey(this, table);
        for (int i = 0; def != nullptr && i < data.sgcbs.size(); ++i) {
            const IcdSgcbRecord &rec = data.sgcbs.at(i);
            const QString ldName = clipUtf8Bytes(rec.ldName.trimmed(), 80);
            const QString sgcbName = clipUtf8Bytes(rec.sgcbName.trimmed(), 80);
            if (ldName.isEmpty() || sgcbName.isEmpty()) {
                continue;
            }
            ++nextId;
            RecordRow row = blankRow(table);
            setRowCell(*def, &row, "ID", QString::number(nextId));
            setRowCell(*def, &row, "DEVICEID", QStringLiteral("0"));
            setRowCell(*def, &row, "LDNAME", ldName);
            setRowCell(*def, &row, "SGCBNAME", sgcbName);
            setRowCell(*def, &row, "MODELID", modelId);
            if (!doInsert(table, row, why)) {
                return false;
            }
        }
    }

    // 5. 替换 GOCBTABLE61850。
    {
        const QString table = QStringLiteral("GOCBTABLE61850");
        const TableDef *def = findTable(table);
        if (!removeRowsWhere(table, QStringLiteral("MODELID"), modelId, why)) {
            return noteStep(false, false, *why);
        }
        qint64 nextId = maxIntegerPrimaryKey(this, table);
        for (int i = 0; def != nullptr && i < data.gocbs.size(); ++i) {
            const IcdGocbRecord &rec = data.gocbs.at(i);
            const QString ldName = clipUtf8Bytes(rec.ldName.trimmed(), 80);
            const QString gocbName = clipUtf8Bytes(rec.gocbName.trimmed(), 80);
            const QString dsName = clipUtf8Bytes(rec.dataSetName.trimmed(), 80);
            const QString appId = clipUtf8Bytes(rec.appId.trimmed(), 80);
            if (ldName.isEmpty() || gocbName.isEmpty() || dsName.isEmpty() || appId.isEmpty()) {
                continue;
            }
            ++nextId;
            RecordRow row = blankRow(table);
            setRowCell(*def, &row, "ID", QString::number(nextId));
            setRowCell(*def, &row, "MODELID", modelId);
            setRowCell(*def, &row, "LDNAME", ldName);
            setRowCell(*def, &row, "GOCBNAME", gocbName);
            setRowCell(*def, &row, "DATASETNAME", dsName);
            setRowCell(*def, &row, "APPID", appId);
            if (!doInsert(table, row, why)) {
                return false;
            }
        }
    }

    // 6. 写入同名 147 列模板点表（表不存在时按标准模板点表结构建表）。
    if (!doSaveModelPoints(modelName, data.points, why)) {
        return false;
    }

    // 7. 若已有装置实例引用此模板，重算其 VARASSOCTABLE61850 / SOEASSOCTABLE61850。
    const QString unitTable = QStringLiteral("RTUNITINFO");
    for (int r = 0; r < rowCount(unitTable); ++r) {
        if (sameKey(cell(unitTable, r, QStringLiteral("UNITMODELID")), modelId)) {
            const QString unitId = primaryKeyOf(unitTable, r);
            if (!doSyncUnit61850Assoc(unitId, why)) {
                return false;
            }
        }
    }
    notifyChanged();
    return noteStep(true, dbBacked(), QString());
}

bool StudioStore::doSyncUnit61850Assoc(const QString &unitId, QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    const QString trimmedUnit = unitId.trimmed();
    if (trimmedUnit.isEmpty()) {
        return true;
    }
    if (!removeRowsWhere(QStringLiteral("VARASSOCTABLE61850"), QStringLiteral("DEVICEID"),
                         trimmedUnit, why) ||
        !removeRowsWhere(QStringLiteral("SOEASSOCTABLE61850"), QStringLiteral("DEVICEID"),
                         trimmedUnit, why)) {
        return noteStep(false, false, *why);
    }

    const int unitRow =
        findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), trimmedUnit);
    if (unitRow < 0) {
        notifyChanged();
        return noteStep(true, dbBacked(), QString());
    }
    const QString modelId =
        cell(QStringLiteral("RTUNITINFO"), unitRow, QStringLiteral("UNITMODELID")).trimmed();
    const QString unitIed =
        cell(QStringLiteral("RTUNITINFO"), unitRow, QStringLiteral("IEDNAME")).trimmed();
    const int modelRow = modelId.isEmpty() ? -1
                                           : findRow(QStringLiteral("CFGUNITMODEL"),
                                                     QStringLiteral("UNITMODELID"), modelId);
    if (modelRow < 0 ||
        !sameKey(cell(QStringLiteral("CFGUNITMODEL"), modelRow, QStringLiteral("UNITTYPE")),
                 QStringLiteral("6"))) {
        notifyChanged();
        return noteStep(true, dbBacked(), QString());
    }

    const QString modelName =
        cell(QStringLiteral("CFGUNITMODEL"), modelRow, QStringLiteral("UNITMODELNAME")).trimmed();
    const QString templateIed =
        cell(QStringLiteral("CFGUNITMODEL"), modelRow, QStringLiteral("SERVERNAME61850")).trimmed();
    QVector<RecordRow> templatePoints;
    QString ignoredErr;
    if (!loadModelPoints(modelName, &templatePoints, &ignoredErr) || templatePoints.isEmpty()) {
        notifyChanged();
        return noteStep(true, dbBacked(), QString());
    }

    const TableDef &ptDef = unitModelPointTable();
    const int ptIdCol = ptDef.indexOf(QStringLiteral("ID"));
    const int ycVarCol = ptDef.indexOf(QStringLiteral("YCMMSVARNAME61850"));
    const int ycTypeCol = ptDef.indexOf(QStringLiteral("YCMMSDATATYPE61850"));
    const int ycDsCol = ptDef.indexOf(QStringLiteral("YCDATASETNAME61850"));
    const int ycLvlCol = ptDef.indexOf(QStringLiteral("YCLEVEL61850"));
    const int yxVarCol = ptDef.indexOf(QStringLiteral("YXMMSVARNAME61850"));
    const int yxTypeCol = ptDef.indexOf(QStringLiteral("YXMMSDATATYPE61850"));
    const int yxDsCol = ptDef.indexOf(QStringLiteral("YXDATASETNAME61850"));
    const int yxLvlCol = ptDef.indexOf(QStringLiteral("YXLEVEL61850"));
    const int yxSoeValCol = ptDef.indexOf(QStringLiteral("YXSOESTVALLEVEL61850"));
    const int yxSoeQCol = ptDef.indexOf(QStringLiteral("YXSOEQLEVEL61850"));
    const int yxSoeTCol = ptDef.indexOf(QStringLiteral("YXSOETLEVEL61850"));
    const int ymExtCol = ptDef.indexOf(QStringLiteral("YMEXTINFO"));

    QHash<QString, int> byPointId;
    QHash<QString, int> ycByMms;
    QHash<QString, int> yxByMms;
    QHash<QString, int> ymByMms;
    for (int i = 0; i < templatePoints.size(); ++i) {
        const RecordRow &tpl = templatePoints.at(i);
        bool ok = false;
        const QString idKey = canonicalInteger(tpl.value(ptIdCol), &ok);
        if (ok && !idKey.isEmpty()) {
            byPointId.insert(idKey, i);
        }
        const QString ycVar = tpl.value(ycVarCol).trimmed();
        if (!ycVar.isEmpty()) {
            ycByMms.insert(ycVar, i);
            ycByMms.insert(replaceMmsIedPrefix(ycVar, templateIed, unitIed), i);
        }
        const QString yxVar = tpl.value(yxVarCol).trimmed();
        if (!yxVar.isEmpty()) {
            yxByMms.insert(yxVar, i);
            yxByMms.insert(replaceMmsIedPrefix(yxVar, templateIed, unitIed), i);
        }
        const QString ymVar = ymExtCol >= 0
                                  ? tpl.value(ymExtCol).section(QLatin1Char(';'), 0, 0).trimmed()
                                  : QString();
        if (!ymVar.isEmpty()) {
            ymByMms.insert(ymVar, i);
            ymByMms.insert(replaceMmsIedPrefix(ymVar, templateIed, unitIed), i);
        }
    }

    const auto parseKvMap = [](const QString &text) -> QHash<QString, QString> {
        QHash<QString, QString> map;
        const QStringList parts = text.split(QLatin1Char(';'));
        for (int p = 0; p < parts.size(); ++p) {
            const QString item = parts.at(p).trimmed();
            const int eq = item.indexOf(QLatin1Char('='));
            if (eq > 0) {
                map.insert(item.left(eq).trimmed(), item.mid(eq + 1).trimmed());
            }
        }
        return map;
    };

    const QString varTable = QStringLiteral("VARASSOCTABLE61850");
    const QString soeTable = QStringLiteral("SOEASSOCTABLE61850");
    const TableDef *varDef = findTable(varTable);
    const TableDef *soeDef = findTable(soeTable);
    qint64 nextVarId = maxIntegerPrimaryKey(this, varTable);
    qint64 nextSoeId = maxIntegerPrimaryKey(this, soeTable);

    // 1) RTANALOG → VARASSOCTABLE61850 (APPDATATYPE = 1)
    const QString ycTable = QStringLiteral("RTANALOG");
    for (int r = 0; varDef != nullptr && r < rowCount(ycTable); ++r) {
        if (!sameKey(cell(ycTable, r, QStringLiteral("UNITID")), trimmedUnit)) {
            continue;
        }
        const QString sigId = primaryKeyOf(ycTable, r);
        const QString pointId = cell(ycTable, r, QStringLiteral("POINTID")).trimmed();
        const QString rawMms = cell(ycTable, r, QStringLiteral("MMSVARNAME")).trimmed();
        bool ptOk = false;
        const QString ptKey = canonicalInteger(pointId, &ptOk);
        int tplIdx = ptOk ? byPointId.value(ptKey, -1) : -1;
        if (tplIdx >= 0 && templatePoints.at(tplIdx).value(ycVarCol).trimmed().isEmpty()) {
            tplIdx = -1;
        }
        if (tplIdx < 0 && !rawMms.isEmpty()) {
            tplIdx = ycByMms.value(rawMms, -1);
        }
        if (tplIdx < 0) {
            continue;
        }
        const RecordRow &tpl = templatePoints.at(tplIdx);
        const QString tplVar = tpl.value(ycVarCol).trimmed();
        const QString tplDs = tpl.value(ycDsCol).trimmed();
        const QString tplLvl = tpl.value(ycLvlCol).trimmed();
        if (tplVar.isEmpty() || tplDs.isEmpty() || tplLvl.isEmpty()) {
            continue;
        }
        const QString mmsVar = clipUtf8Bytes(
            replaceMmsIedPrefix(rawMms.isEmpty() ? tplVar : rawMms, templateIed, unitIed), 80);
        const QString dsName = clipUtf8Bytes(replaceMmsIedPrefix(tplDs, templateIed, unitIed), 80);
        const QString mmsLvl = clipUtf8Bytes(tplLvl, 80);
        const QString mmsType = tpl.value(ycTypeCol).trimmed().isEmpty()
                                    ? QStringLiteral("3")
                                    : tpl.value(ycTypeCol).trimmed();
        ++nextVarId;
        RecordRow row = blankRow(varTable);
        setRowCell(*varDef, &row, "ID", QString::number(nextVarId));
        setRowCell(*varDef, &row, "SCADALINKID", sigId);
        setRowCell(*varDef, &row, "DEVICEID", trimmedUnit);
        setRowCell(*varDef, &row, "MODELID", modelId);
        setRowCell(*varDef, &row, "APPDATATYPE", QStringLiteral("1"));
        setRowCell(*varDef, &row, "MMSVARNAME", mmsVar);
        setRowCell(*varDef, &row, "MMSDATATYPE", mmsType);
        setRowCell(*varDef, &row, "DATASETNAME", dsName);
        setRowCell(*varDef, &row, "MMSLEVEL", mmsLvl);
        if (!doInsert(varTable, row, why)) {
            return false;
        }
    }

    // 2) RTDIGITAL → VARASSOCTABLE61850 (APPDATATYPE = 2) + SOEASSOCTABLE61850
    const QString yxTable = QStringLiteral("RTDIGITAL");
    for (int r = 0; varDef != nullptr && r < rowCount(yxTable); ++r) {
        if (!sameKey(cell(yxTable, r, QStringLiteral("UNITID")), trimmedUnit)) {
            continue;
        }
        const QString sigId = primaryKeyOf(yxTable, r);
        const QString pointId = cell(yxTable, r, QStringLiteral("POINTID")).trimmed();
        const QString rawMms = cell(yxTable, r, QStringLiteral("MMSVARNAME")).trimmed();
        bool ptOk = false;
        const QString ptKey = canonicalInteger(pointId, &ptOk);
        int tplIdx = ptOk ? byPointId.value(ptKey, -1) : -1;
        if (tplIdx >= 0 && templatePoints.at(tplIdx).value(yxVarCol).trimmed().isEmpty()) {
            tplIdx = -1;
        }
        if (tplIdx < 0 && !rawMms.isEmpty()) {
            tplIdx = yxByMms.value(rawMms, -1);
        }
        if (tplIdx < 0) {
            continue;
        }
        const RecordRow &tpl = templatePoints.at(tplIdx);
        const QString tplVar = tpl.value(yxVarCol).trimmed();
        const QString tplDs = tpl.value(yxDsCol).trimmed();
        const QString tplLvl = tpl.value(yxLvlCol).trimmed();
        if (tplVar.isEmpty() || tplDs.isEmpty() || tplLvl.isEmpty()) {
            continue;
        }
        const QString mmsVar = clipUtf8Bytes(
            replaceMmsIedPrefix(rawMms.isEmpty() ? tplVar : rawMms, templateIed, unitIed), 80);
        const QString dsName = clipUtf8Bytes(replaceMmsIedPrefix(tplDs, templateIed, unitIed), 80);
        const QString mmsLvl = clipUtf8Bytes(tplLvl, 80);
        const QString mmsType = tpl.value(yxTypeCol).trimmed().isEmpty()
                                    ? QStringLiteral("0")
                                    : tpl.value(yxTypeCol).trimmed();
        ++nextVarId;
        RecordRow vrow = blankRow(varTable);
        setRowCell(*varDef, &vrow, "ID", QString::number(nextVarId));
        setRowCell(*varDef, &vrow, "SCADALINKID", sigId);
        setRowCell(*varDef, &vrow, "DEVICEID", trimmedUnit);
        setRowCell(*varDef, &vrow, "MODELID", modelId);
        setRowCell(*varDef, &vrow, "APPDATATYPE", QStringLiteral("2"));
        setRowCell(*varDef, &vrow, "MMSVARNAME", mmsVar);
        setRowCell(*varDef, &vrow, "MMSDATATYPE", mmsType);
        setRowCell(*varDef, &vrow, "DATASETNAME", dsName);
        setRowCell(*varDef, &vrow, "MMSLEVEL", mmsLvl);
        if (!doInsert(varTable, vrow, why)) {
            return false;
        }

        const QString stValLvl = clipUtf8Bytes(tpl.value(yxSoeValCol).trimmed(), 80);
        const QString qLvlRaw = tpl.value(yxSoeQCol).trimmed();
        const QString qLvl = qLvlRaw.isEmpty() ? QStringLiteral("-1") : clipUtf8Bytes(qLvlRaw, 80);
        const QString tLvl = clipUtf8Bytes(tpl.value(yxSoeTCol).trimmed(), 80);
        if (soeDef != nullptr && !stValLvl.isEmpty() && !tLvl.isEmpty() &&
            tLvl != QLatin1String("-1")) {
            ++nextSoeId;
            RecordRow srow = blankRow(soeTable);
            setRowCell(*soeDef, &srow, "ID", QString::number(nextSoeId));
            setRowCell(*soeDef, &srow, "SCADALINKID", sigId);
            setRowCell(*soeDef, &srow, "DEVICEID", trimmedUnit);
            setRowCell(*soeDef, &srow, "MODELID", modelId);
            setRowCell(*soeDef, &srow, "DATASETNAME", dsName);
            setRowCell(*soeDef, &srow, "STATEIDX", QStringLiteral("0"));
            setRowCell(*soeDef, &srow, "STVALLEVEL", stValLvl);
            setRowCell(*soeDef, &srow, "QLEVEL", qLvl);
            setRowCell(*soeDef, &srow, "TLEVEL", tLvl);
            if (!doInsert(soeTable, srow, why)) {
                return false;
            }
        }
    }

    // 3) RTPOWER → VARASSOCTABLE61850 (APPDATATYPE = 3)
    const QString ymTable = QStringLiteral("RTPOWER");
    for (int r = 0; varDef != nullptr && ymExtCol >= 0 && r < rowCount(ymTable); ++r) {
        if (!sameKey(cell(ymTable, r, QStringLiteral("UNITID")), trimmedUnit)) {
            continue;
        }
        const QString sigId = primaryKeyOf(ymTable, r);
        const QString pointId = cell(ymTable, r, QStringLiteral("POINTID")).trimmed();
        const QString rawMms = cell(ymTable, r, QStringLiteral("MMSVARNAME")).trimmed();
        bool ptOk = false;
        const QString ptKey = canonicalInteger(pointId, &ptOk);
        int tplIdx = ptOk ? byPointId.value(ptKey, -1) : -1;
        if (tplIdx >= 0 && templatePoints.at(tplIdx).value(ymExtCol).trimmed().isEmpty()) {
            tplIdx = -1;
        }
        if (tplIdx < 0 && !rawMms.isEmpty()) {
            tplIdx = ymByMms.value(rawMms, -1);
        }
        if (tplIdx < 0) {
            continue;
        }
        const QString ymExt = templatePoints.at(tplIdx).value(ymExtCol).trimmed();
        const QString tplVar = ymExt.section(QLatin1Char(';'), 0, 0).trimmed();
        const QHash<QString, QString> kv = parseKvMap(ymExt);
        const QString tplDs = kv.value(QStringLiteral("数据集")).trimmed();
        const QString tplLvl = kv.value(QStringLiteral("层级")).trimmed();
        if (tplVar.isEmpty() || tplDs.isEmpty() || tplLvl.isEmpty()) {
            continue;
        }
        const QString mmsVar = clipUtf8Bytes(
            replaceMmsIedPrefix(rawMms.isEmpty() ? tplVar : rawMms, templateIed, unitIed), 80);
        const QString dsName = clipUtf8Bytes(replaceMmsIedPrefix(tplDs, templateIed, unitIed), 80);
        const QString mmsLvl = clipUtf8Bytes(tplLvl, 80);
        const QString rawType = kv.value(QStringLiteral("类型")).trimmed();
        const QString mmsType = rawType.isEmpty() ? QStringLiteral("1") : rawType;
        ++nextVarId;
        RecordRow prow = blankRow(varTable);
        setRowCell(*varDef, &prow, "ID", QString::number(nextVarId));
        setRowCell(*varDef, &prow, "SCADALINKID", sigId);
        setRowCell(*varDef, &prow, "DEVICEID", trimmedUnit);
        setRowCell(*varDef, &prow, "MODELID", modelId);
        setRowCell(*varDef, &prow, "APPDATATYPE", QStringLiteral("3"));
        setRowCell(*varDef, &prow, "MMSVARNAME", mmsVar);
        setRowCell(*varDef, &prow, "MMSDATATYPE", mmsType);
        setRowCell(*varDef, &prow, "DATASETNAME", dsName);
        setRowCell(*varDef, &prow, "MMSLEVEL", mmsLvl);
        if (!doInsert(varTable, prow, why)) {
            return false;
        }
    }
    notifyChanged();
    return noteStep(true, dbBacked(), QString());
}

/* 模板点表每个模板一张表（表名是模板名），不在结构文件里，没有表号：版本记录里记成
 * CFGUNITMODEL 这个模板一行的修改（模板还没登记时标识写 0）。 */
bool StudioStore::doSaveModelPoints(const QString &modelName, const QVector<RecordRow> &rows,
                                    QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    if (modelName.trimmed().isEmpty()) {
        setError(why, StudioUi::tr("模板名称为空"));
        return noteStep(false, false, *why);
    }
    const TableDef &def = unitModelPointTable();
    for (int r = 0; r < rows.size(); ++r) {
        if (rows.at(r).size() != def.columns.size()) {
            setError(why, StudioUi::tr("模板点表第 %1 行的列数不对").arg(r + 1));
            return noteStep(false, false, *why);
        }
    }
    if (!dbBacked()) {
        m_fixturePoints.insert(modelName, rows);
        notifyChanged();
        return noteStep(true, false, QString());
    }
    /* 表名来自数据行，只做标识符转义。表不存在时仅对 CFGUNITMODEL 已登记模板自动按 147
     * 列标准结构建表。 */
    if (!ensureModelPointTable(modelName, why)) {
        return noteStep(false, false, *why);
    }
    if (!m_database->execParams(QStringLiteral("DELETE FROM ") + quoteName(modelName),
                                QList<arp::DbParam>(), why)) {
        return noteStep(false, false, *why);
    }
    QStringList names;
    QStringList marks;
    for (int c = 0; c < def.columns.size(); ++c) {
        names.append(quoteName(def.columns.at(c).name));
        marks.append(valueSql(m_database, def.columns.at(c), QString()));
    }
    const QString sql = QStringLiteral("INSERT INTO ") + quoteName(modelName) + QStringLiteral(" (") +
                        names.join(QStringLiteral(", ")) + QStringLiteral(") VALUES (") +
                        marks.join(QStringLiteral(", ")) + QStringLiteral(")");
    for (int r = 0; r < rows.size(); ++r) {
        QList<arp::DbParam> params;
        for (int c = 0; c < def.columns.size(); ++c) {
            params.append(paramOf(def.columns.at(c), rows.at(r).at(c)));
        }
        if (!m_database->execParams(sql, params, why)) {
            return noteStep(false, false, *why);
        }
    }
    const int model = findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELNAME"), modelName);
    recordChange(arp::operate::OnlineModifyChange::update(
        QStringLiteral("CFGUNITMODEL"),
        model < 0 ? 0 : recordIdOf(primaryKeyOf(QStringLiteral("CFGUNITMODEL"), model))));
    notifyChanged();
    return noteStep(true, true, QString());
}

void StudioStore::setOperatorName(const QString &name) {
    m_operatorName = name;
}

QString StudioStore::operatorName() const {
    return m_operatorName;
}

/* 最外层开一个事务（驱动支持、别人也没开着时）；开不成就照旧逐条自动提交。 */
void StudioStore::beginBatch() {
    if (m_batchDepth++ > 0) {
        return;
    }
    m_ownTransaction = false;
    m_batchWrote = false;
    m_batchFailed = false;
    m_hasBatchSnapshot = false;
    m_batchError.clear();
    m_pending.clear();
    m_pendingDropTables.clear();
    if (dbBacked()) {
        if (m_database->supportsTransactions() && !m_database->inTransaction()) {
            QString ignored;
            m_ownTransaction = m_database->beginTransaction(&ignored);
        }
    } else {
        m_batchSnapshotRows = m_rows;
        m_batchSnapshotPoints = m_fixturePoints;
        m_batchSnapshotIcd = m_fixtureIcdBytes;
        m_hasBatchSnapshot = true;
    }
}

bool StudioStore::endBatch(QString *error) {
    if (m_batchDepth == 0) {
        return true;
    }
    if (--m_batchDepth > 0) {
        return !m_batchFailed;
    }
    bool ok = !m_batchFailed;
    QString failure = m_batchError;
    /* 没有事务时已写成的改动留在库里，照样记版本，记录与数据一致。 */
    if ((ok || !m_ownTransaction) && dbBacked() && !m_pending.isEmpty() &&
        !commitVersion(&failure)) {
        ok = false;
    }
    if (m_ownTransaction) {
        QString ignored;
        if (ok && !m_database->commitTransaction(&failure)) {
            ok = false;
        } else if (!ok) {
            m_database->rollbackTransaction(&ignored);
        }
    }
    const QStringList tablesToDrop = ok ? m_pendingDropTables : QStringList();
    const bool reread = !ok && m_batchWrote && dbBacked();
    const bool restoreSnapshot = !ok && !dbBacked() && m_hasBatchSnapshot;
    m_ownTransaction = false;
    m_batchWrote = false;
    m_batchFailed = false;
    m_hasBatchSnapshot = false;
    m_batchError.clear();
    m_pending.clear();
    m_pendingDropTables.clear();
    if (restoreSnapshot) {
        m_rows = m_batchSnapshotRows;
        m_fixturePoints = m_batchSnapshotPoints;
        m_fixtureIcdBytes = m_batchSnapshotIcd;
        m_batchDirty = true;
    }
    m_batchSnapshotRows.clear();
    m_batchSnapshotPoints.clear();
    m_batchSnapshotIcd.clear();
    for (int i = 0; i < tablesToDrop.size(); ++i) {
        dropModelPointTable(tablesToDrop.at(i));
    }
    if (reread) {
        /* 库回滚了：缓存照库重读，界面看到的与库一致。 */
        QHash<QString, QVector<RecordRow> > loaded;
        QString readError;
        if (loadTables(&loaded, &readError)) {
            m_rows = loaded;
        } else {
            failure = StudioUi::tr("%1；缓存没能从库里重读：%2").arg(failure, readError);
        }
        m_batchDirty = true;
    }
    if (m_batchDirty) {
        m_batchDirty = false;
        emit changed();
    }
    if (!ok) {
        setError(error, failure);
    }
    return ok;
}

void StudioStore::failBatch(const QString &reason) {
    if (m_batchDepth > 0) {
        noteStep(false, false, reason);
    }
}

bool StudioStore::finishSingle(bool ok, QString *error) {
    const bool committed = endBatch(error);
    return ok && committed;
}

bool StudioStore::noteStep(bool ok, bool wrote, const QString &failure) {
    if (!ok) {
        if (!m_batchFailed) {
            m_batchFailed = true;
            m_batchError = failure;
        }
        return false;
    }
    m_batchWrote = m_batchWrote || wrote;
    return true;
}

void StudioStore::recordChange(const arp::operate::OnlineModifyChange &change) {
    m_pending.append(change);
}

/* 这次保存记一个版本：说明写改了哪些表（业务名），修改人是当前登录的用户。 */
bool StudioStore::commitVersion(QString *error) {
    QStringList tables;
    for (int i = 0; i < m_pending.size(); ++i) {
        const QString label = tableLabel(m_pending.at(i).tableName);
        if (!tables.contains(label)) {
            tables.append(label);
        }
    }
    const QString user = m_operatorName.trimmed().isEmpty() ? StudioUi::tr("组态工具") : m_operatorName;
    arp::operate::OnlineModifyRequest request;
    request.summary = StudioUi::tr("数据库组态：%1").arg(tables.join(StudioUi::tr("、")));
    request.modifyUser = user;
    request.saveUser = user;
    request.source = arp::operate::OnlineModifySourceDbConfig;
    request.changes = m_pending;
    arp::operate::OnlineModifyLog log(m_database);
    return log.commit(request, nullptr, error);
}

void StudioStore::notifyChanged() {
    if (m_batchDepth > 0) {
        m_batchDirty = true;
        return;
    }
    emit changed();
}

bool StudioStore::loadTables(QHash<QString, QVector<RecordRow> > *loaded, QString *error) const {
    const QVector<TableDef> &tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        const TableDef &def = tables.at(t);
        QStringList names;
        for (int c = 0; c < def.columns.size(); ++c) {
            names.append(quoteName(def.columns.at(c).name));
        }
        const QString sql = QStringLiteral("SELECT ") + names.join(QStringLiteral(", ")) +
                            QStringLiteral(" FROM ") + quoteName(def.name) +
                            QStringLiteral(" ORDER BY ") + quoteName(def.primaryKey);
        QList<arp::DbRow> rows;
        QString queryError;
        if (!m_database->queryRows(sql, QList<arp::DbParam>(), &rows, &queryError)) {
            setError(error, StudioUi::tr("读 %1 失败：%2").arg(def.name, queryError));
            return false;
        }
        QVector<RecordRow> values;
        values.reserve(rows.size());
        for (int r = 0; r < rows.size(); ++r) {
            RecordRow line;
            for (int c = 0; c < def.columns.size(); ++c) {
                line.append(c < rows.at(r).size()
                                ? normalizeDbCell(def.columns.at(c), rows.at(r).at(c))
                                : QString());
            }
            values.append(line);
        }
        loaded->insert(def.name, values);
    }
    return true;
}

bool StudioStore::dbInsert(const QString &table, const RecordRow &values, QString *error) {
    const TableDef *def = findTable(table);
    if (def == nullptr || values.size() != def->columns.size()) {
        setError(error, StudioUi::tr("记录与表的列不一致"));
        return false;
    }
    QStringList names;
    QStringList marks;
    QList<arp::DbParam> params;
    for (int c = 0; c < def->columns.size(); ++c) {
        const ColumnDef &column = def->columns.at(c);
        if (column.kind == ColumnKind::Blob) {
            continue;
        }
        names.append(quoteName(column.name));
        marks.append(valueSql(m_database, column, values.at(c)));
        params.append(paramOf(column, values.at(c)));
    }
    const QString sql = QStringLiteral("INSERT INTO ") + quoteName(table) + QStringLiteral(" (") +
                        names.join(QStringLiteral(", ")) + QStringLiteral(") VALUES (") +
                        marks.join(QStringLiteral(", ")) + QStringLiteral(")");
    const bool ok = m_database->execParams(sql, params, error);
    if (ok && m_batchDepth > 0) {
        m_batchWrote = true;
    }
    return ok;
}

bool StudioStore::dbUpdate(const QString &table, const QString &oldId, const RecordRow &values,
                           const QStringList &columns, QString *error) {
    const TableDef *def = findTable(table);
    if (def == nullptr || values.size() != def->columns.size()) {
        setError(error, StudioUi::tr("记录与表的列不一致"));
        return false;
    }
    QStringList assigns;
    QList<arp::DbParam> params;
    for (int i = 0; i < columns.size(); ++i) {
        const int c = def->indexOf(columns.at(i));
        const ColumnDef &column = def->columns.at(c);
        if (!writableColumn(table, column)) {
            continue;
        }
        assigns.append(quoteName(column.name) + QStringLiteral(" = ") +
                       valueSql(m_database, column, values.at(c)));
        params.append(paramOf(column, values.at(c)));
    }
    if (assigns.isEmpty()) {
        return true;
    }
    params.append(arp::DbParam::text(oldId));
    const QString sql = QStringLiteral("UPDATE ") + quoteName(table) + QStringLiteral(" SET ") +
                        assigns.join(QStringLiteral(", ")) + QStringLiteral(" WHERE ") +
                        quoteName(def->primaryKey) + QStringLiteral(" = ?");
    const bool ok = m_database->execParams(sql, params, error);
    if (ok && m_batchDepth > 0) {
        m_batchWrote = true;
    }
    return ok;
}

bool StudioStore::dbDelete(const QString &table, const QString &id, QString *error) {
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        setError(error, StudioUi::tr("未知表 %1").arg(table));
        return false;
    }
    const QString sql = QStringLiteral("DELETE FROM ") + quoteName(table) +
                        QStringLiteral(" WHERE ") + quoteName(def->primaryKey) +
                        QStringLiteral(" = ?");
    QList<arp::DbParam> params;
    params.append(arp::DbParam::text(id));
    const bool ok = m_database->execParams(sql, params, error);
    if (ok && m_batchDepth > 0) {
        m_batchWrote = true;
    }
    return ok;
}

}  // namespace studio
}  // namespace arp
