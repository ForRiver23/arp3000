#include "arp/studio/studio_store.h"

#include "arp/db/database.h"
#include "column_labels.h"
#include "field_rules.h"
#include "arp/studio/schema.h"
#include "studio_ui.h"

#include <QStringList>

namespace arp {
namespace studio {

namespace {

QString quoteName(const QString &name) {
    QString escaped = name;
    escaped.replace(QLatin1Char('"'), QLatin1String("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

bool isSqliteDriver(const arp::db::Database *db) {
    return db != nullptr &&
           db->driver().compare(QLatin1String("sqlite"), Qt::CaseInsensitive) == 0;
}

/* 占位符的写法：Oracle、达梦的日期要 TO_DATE 指定格式，SQLite 直接存文本。 */
QString valueSql(const arp::db::Database *db, const ColumnDef &column, const QString &value) {
    if (column.kind != ColumnKind::Date || isSqliteDriver(db) || value.isEmpty()) {
        return QString(QLatin1Char('?'));
    }
    const QString format = value.size() > 10 ? QStringLiteral("YYYY-MM-DD HH24:MI:SS")
                                             : QStringLiteral("YYYY-MM-DD");
    return QStringLiteral("TO_DATE(?, '") + format + QStringLiteral("')");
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

/* 更新时不写回的列：BLOB 经 QString 往返会改坏内容；口令归系统维护，组态页不改。 */
bool writableColumn(const QString &table, const ColumnDef &column) {
    return column.kind != ColumnKind::Blob && !isPasswordColumn(table, column.name);
}

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

QStringList allColumns(const TableDef &def) {
    QStringList names;
    for (int i = 0; i < def.columns.size(); ++i) {
        names.append(def.columns.at(i).name);
    }
    return names;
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
      m_database(nullptr),
      m_ownedDatabase(nullptr),
      m_batchDepth(0),
      m_batchDirty(false) {}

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
    m_rows = loaded;
    m_fixturePoints.clear();
    notifyChanged();
    return true;
}

bool StudioStore::connectDb(const QString &iniPath, QString *error) {
    detach();
    arp::db::Database *db = new arp::db::Database();
    if (!db->loadFromIni(iniPath, error) || !db->open(error)) {
        delete db;
        return false;
    }
    if (!attach(db, error)) {
        db->close();
        delete db;
        return false;
    }
    m_ownedDatabase = db;
    return true;
}

void StudioStore::detach() {
    m_database = nullptr;
    if (m_ownedDatabase != nullptr) {
        m_ownedDatabase->close();
        delete m_ownedDatabase;
        m_ownedDatabase = nullptr;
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
        const ColumnDef &column = def->columns.at(i);
        if (column.hasDefault) {
            values.append(column.defaultValue);
        } else if (column.notNull && column.kind == ColumnKind::Number) {
            values.append(QStringLiteral("0"));
        } else {
            values.append(QString());
        }
    }
    return values;
}

QString StudioStore::suggestId(const QString &table, const QStringList &extra) const {
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        return QStringLiteral("1");
    }
    const int index = def->indexOf(def->primaryKey);
    qlonglong best = 0;
    const int count = rowCount(table);
    for (int r = 0; r < count; ++r) {
        bool ok = false;
        const qlonglong value = cell(table, r, index).toLongLong(&ok);
        if (ok && value > best) {
            best = value;
        }
    }
    for (int i = 0; i < extra.size(); ++i) {
        bool ok = false;
        const qlonglong value = extra.at(i).toLongLong(&ok);
        if (ok && value > best) {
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
    if (normalized != nullptr) {
        *normalized = values;
    }
    return true;
}

bool StudioStore::insertRow(const QString &table, const RecordRow &input, QString *error) {
    RecordRow normalized;
    if (!validate(table, input, -1, &normalized, error)) {
        return false;
    }
    if (dbBacked() && !dbInsert(table, normalized, error)) {
        return false;
    }
    m_rows[table].append(normalized);
    notifyChanged();
    return true;
}

bool StudioStore::updateRow(const QString &table, int index, const RecordRow &input,
                            QString *error) {
    const TableDef *def = findTable(table);
    if (def == nullptr || index < 0 || index >= rowCount(table)) {
        setError(error, StudioUi::tr("记录不存在"));
        return false;
    }
    RecordRow normalized;
    if (!validate(table, input, index, &normalized, error)) {
        return false;
    }
    if (dbBacked() &&
        !dbUpdate(table, primaryKeyOf(table, index), normalized, allColumns(*def), error)) {
        return false;
    }
    /* 不写库的列在缓存里也保持原值。 */
    RecordRow &stored = m_rows[table][index];
    for (int c = 0; c < def->columns.size(); ++c) {
        if (writableColumn(table, def->columns.at(c))) {
            stored[c] = normalized.at(c);
        }
    }
    notifyChanged();
    return true;
}

bool StudioStore::updateCells(const QString &table, int index,
                              const QHash<QString, QString> &values, QString *error) {
    const TableDef *def = findTable(table);
    if (def == nullptr || index < 0 || index >= rowCount(table)) {
        setError(error, StudioUi::tr("记录不存在"));
        return false;
    }
    RecordRow next = row(table, index);
    QStringList columns;
    for (QHash<QString, QString>::const_iterator it = values.constBegin();
         it != values.constEnd(); ++it) {
        const int c = def->indexOf(it.key());
        if (c < 0) {
            setError(error, StudioUi::tr("%1 没有列 %2").arg(table, it.key()));
            return false;
        }
        next[c] = it.value();
        columns.append(it.key());
    }
    RecordRow normalized;
    if (!validate(table, next, index, &normalized, error)) {
        return false;
    }
    if (columns.isEmpty()) {
        return true;
    }
    if (dbBacked() && !dbUpdate(table, primaryKeyOf(table, index), normalized, columns, error)) {
        return false;
    }
    RecordRow &stored = m_rows[table][index];
    for (int i = 0; i < columns.size(); ++i) {
        const int c = def->indexOf(columns.at(i));
        if (writableColumn(table, def->columns.at(c))) {
            stored[c] = normalized.at(c);
        }
    }
    notifyChanged();
    return true;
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
        {"RTUNITINFO", "ARPSET", "UNITID"},      {"CFGUNITMODEL", "RTUNITINFO", "UNITMODELID"},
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
    if (!canRemove(table, index, error)) {
        return false;
    }
    if (dbBacked() && !dbDelete(table, primaryKeyOf(table, index), error)) {
        return false;
    }
    m_rows[table].removeAt(index);
    notifyChanged();
    return true;
}

bool StudioStore::appendFixture(const QString &table, const RecordRow &input, QString *error) {
    const TableDef *def = findTable(table);
    if (def == nullptr || input.size() != def->columns.size()) {
        setError(error, StudioUi::tr("示例记录与 %1 的列不一致").arg(table));
        return false;
    }
    for (int i = 0; i < def->columns.size(); ++i) {
        const ColumnDef &column = def->columns.at(i);
        bool ok = true;
        if (column.kind == ColumnKind::Number && !input.at(i).isEmpty()) {
            canonicalNumber(input.at(i), &ok);
        }
        if (!ok) {
            setError(error, StudioUi::tr("示例记录中 %1 不是数字").arg(column.name));
            return false;
        }
    }
    if (dbBacked() && !dbInsert(table, input, error)) {
        return false;
    }
    m_rows[table].append(input);
    notifyChanged();
    return true;
}

void StudioStore::setFixtureModelPoints(const QString &modelName, const QVector<RecordRow> &rows) {
    m_fixturePoints.insert(modelName, rows);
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
        *rows = m_fixturePoints.value(modelName);
        return true;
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
    if (!m_database->queryRows(sql, QList<arp::DbParam>(), &result, error)) {
        return false;
    }
    for (int r = 0; r < result.size(); ++r) {
        RecordRow line;
        for (int c = 0; c < def.columns.size(); ++c) {
            line.append(c < result.at(r).size() ? textOf(result.at(r).at(c)) : QString());
        }
        rows->append(line);
    }
    return true;
}

bool StudioStore::saveModelPoints(const QString &modelName, const QVector<RecordRow> &rows,
                                  QString *error) {
    if (modelName.trimmed().isEmpty()) {
        setError(error, StudioUi::tr("模板名称为空"));
        return false;
    }
    const TableDef &def = unitModelPointTable();
    for (int r = 0; r < rows.size(); ++r) {
        if (rows.at(r).size() != def.columns.size()) {
            setError(error, StudioUi::tr("模板点表第 %1 行的列数不对").arg(r + 1));
            return false;
        }
    }
    if (!dbBacked()) {
        m_fixturePoints.insert(modelName, rows);
        notifyChanged();
        return true;
    }
    /* 表名来自数据行，只做标识符转义。先探一下表在不在：不在就不写，也不建。 */
    QList<arp::DbRow> probe;
    QString probeError;
    if (!m_database->queryRows(QStringLiteral("SELECT COUNT(*) FROM ") + quoteName(modelName),
                               QList<arp::DbParam>(), &probe, &probeError)) {
        setError(error,
                 StudioUi::tr("库里没有模板点表 %1，不能自动新建：%2").arg(modelName, probeError));
        return false;
    }
    if (!m_database->execParams(QStringLiteral("DELETE FROM ") + quoteName(modelName),
                                QList<arp::DbParam>(), error)) {
        return false;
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
        if (!m_database->execParams(sql, params, error)) {
            return false;
        }
    }
    notifyChanged();
    return true;
}

void StudioStore::beginBatch() {
    ++m_batchDepth;
}

void StudioStore::endBatch() {
    if (m_batchDepth > 0 && --m_batchDepth == 0 && m_batchDirty) {
        m_batchDirty = false;
        emit changed();
    }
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
                line.append(c < rows.at(r).size() ? textOf(rows.at(r).at(c)) : QString());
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
    return m_database->execParams(sql, params, error);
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
    return m_database->execParams(sql, params, error);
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
    return m_database->execParams(sql, params, error);
}

}  // namespace studio
}  // namespace arp
