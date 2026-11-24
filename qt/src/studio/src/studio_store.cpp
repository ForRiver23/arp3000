#include "arp/studio/studio_store.h"

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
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
      m_batchDirty(false),
      m_ownTransaction(false),
      m_batchWrote(false),
      m_batchFailed(false) {}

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
    beginBatch();
    return finishSingle(doRemove(table, index, error), error);
}

bool StudioStore::doRemove(const QString &table, int index, QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    if (!canRemove(table, index, why)) {
        return noteStep(false, false, *why);
    }
    if (dbBacked()) {
        const QString key = primaryKeyOf(table, index);
        if (table == QLatin1String("CFGUNITMODEL")) {
            QList<arp::DbParam> fk;
            fk.append(arp::DbParam::text(key));
            m_database->execParams(
                QStringLiteral("DELETE FROM ") + quoteName(QStringLiteral("LDTABLE61850")) +
                    QStringLiteral(" WHERE ") + quoteName(QStringLiteral("MODELID")) +
                    QStringLiteral(" = ?"),
                fk, nullptr);
            m_database->execParams(
                QStringLiteral("DELETE FROM ") + quoteName(QStringLiteral("VARASSOCTABLE61850")) +
                    QStringLiteral(" WHERE ") + quoteName(QStringLiteral("MODELID")) +
                    QStringLiteral(" = ?"),
                fk, nullptr);
        }
        if (!dbDelete(table, key, why)) {
            return noteStep(false, false, *why);
        }
        recordChange(arp::operate::OnlineModifyChange::remove(table, recordIdOf(key)));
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
                if (!raw.isEmpty() && readIcdUnitModelBytes(raw, modelName, &parsed, &parseErr)) {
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
    beginBatch();
    return finishSingle(doSaveModelPoints(modelName, rows, error), error);
}

bool StudioStore::saveModelIcd(const QString &modelId, const QString &modelName,
                               const QByteArray &icdBytes, const QStringList &logicalDevices,
                               const QVector<IcdVarRecord> &varAssocs,
                               const QVector<RecordRow> &points, QString *error) {
    beginBatch();
    return finishSingle(
        doSaveModelIcd(modelId, modelName, icdBytes, logicalDevices, varAssocs, points, error), error);
}

bool StudioStore::doSaveModelIcd(const QString &modelId, const QString &modelName,
                                 const QByteArray &icdBytes, const QStringList &logicalDevices,
                                 const QVector<IcdVarRecord> &varAssocs,
                                 const QVector<RecordRow> &points, QString *error) {
    QString local;
    QString *why = error != nullptr ? error : &local;
    if (modelName.trimmed().isEmpty() || modelId.trimmed().isEmpty()) {
        setError(why, StudioUi::tr("模板编号或名称为空"));
        return noteStep(false, false, *why);
    }
    if (!dbBacked()) {
        m_fixturePoints.insert(modelName, points);
        notifyChanged();
        return noteStep(true, false, QString());
    }
    // 1. 写入 CFGUNITMODEL.ICDFILE（原始字节）。
    {
        QList<arp::DbParam> params;
        params.append(arp::DbParam::bytes(icdBytes));
        params.append(arp::DbParam::text(modelId));
        const QString sql = QStringLiteral("UPDATE ") + quoteName(QStringLiteral("CFGUNITMODEL")) +
                            QStringLiteral(" SET ") + quoteName(QStringLiteral("ICDFILE")) +
                            QStringLiteral(" = ? WHERE ") + quoteName(QStringLiteral("UNITMODELID")) +
                            QStringLiteral(" = ?");
        if (!m_database->execParams(sql, params, why)) {
            return noteStep(false, false, *why);
        }
        recordChange(arp::operate::OnlineModifyChange::update(QStringLiteral("CFGUNITMODEL"),
                                                              recordIdOf(modelId)));
    }
    // 2. 替换 LDTABLE61850。
    {
        const QString ldTable = QStringLiteral("LDTABLE61850");
        QList<arp::DbParam> delParams;
        delParams.append(arp::DbParam::text(modelId));
        if (!m_database->execParams(QStringLiteral("DELETE FROM ") + quoteName(ldTable) +
                                        QStringLiteral(" WHERE ") + quoteName(QStringLiteral("MODELID")) +
                                        QStringLiteral(" = ?"),
                                    delParams, why)) {
            return noteStep(false, false, *why);
        }
        QList<arp::DbRow> maxRows;
        qint64 nextLd = 0;
        if (m_database->queryRows(QStringLiteral("SELECT MAX(") + quoteName(QStringLiteral("ID")) +
                                      QStringLiteral(") FROM ") + quoteName(ldTable),
                                  QList<arp::DbParam>(), &maxRows, why) &&
            !maxRows.isEmpty() && !maxRows.first().isEmpty() && !maxRows.first().first().isNull()) {
            nextLd = maxRows.first().first().toInteger(0);
        }
        const QString insSql = QStringLiteral("INSERT INTO ") + quoteName(ldTable) +
                               QStringLiteral(" (") + quoteName(QStringLiteral("ID")) +
                               QStringLiteral(", ") + quoteName(QStringLiteral("MODELID")) +
                               QStringLiteral(", ") + quoteName(QStringLiteral("LDREF")) +
                               QStringLiteral(") VALUES (?, ?, ?)");
        for (int i = 0; i < logicalDevices.size(); ++i) {
            ++nextLd;
            QList<arp::DbParam> params;
            params.append(arp::DbParam::integerParam(nextLd));
            params.append(arp::DbParam::text(modelId));
            params.append(arp::DbParam::text(logicalDevices.at(i)));
            if (!m_database->execParams(insSql, params, why)) {
                return noteStep(false, false, *why);
            }
            recordChange(arp::operate::OnlineModifyChange::insert(ldTable, nextLd));
        }
    }
    // 3. 替换 VARASSOCTABLE61850。
    {
        const QString varTable = QStringLiteral("VARASSOCTABLE61850");
        QList<arp::DbParam> delParams;
        delParams.append(arp::DbParam::text(modelId));
        if (!m_database->execParams(QStringLiteral("DELETE FROM ") + quoteName(varTable) +
                                        QStringLiteral(" WHERE ") + quoteName(QStringLiteral("MODELID")) +
                                        QStringLiteral(" = ?"),
                                    delParams, why)) {
            return noteStep(false, false, *why);
        }
        QList<arp::DbRow> maxRows;
        qint64 nextVar = 0;
        if (m_database->queryRows(QStringLiteral("SELECT MAX(") + quoteName(QStringLiteral("ID")) +
                                      QStringLiteral(") FROM ") + quoteName(varTable),
                                  QList<arp::DbParam>(), &maxRows, why) &&
            !maxRows.isEmpty() && !maxRows.first().isEmpty() && !maxRows.first().first().isNull()) {
            nextVar = maxRows.first().first().toInteger(0);
        }
        const QString insSql =
            QStringLiteral("INSERT INTO ") + quoteName(varTable) + QStringLiteral(" (") +
            quoteName(QStringLiteral("ID")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("SCADALINKID")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("DEVICEID")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("MODELID")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("APPDATATYPE")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("MMSVARNAME")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("MMSDATATYPE")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("DATASETNAME")) + QStringLiteral(", ") +
            quoteName(QStringLiteral("MMSLEVEL")) +
            QStringLiteral(") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
        for (int i = 0; i < varAssocs.size(); ++i) {
            ++nextVar;
            const IcdVarRecord &v = varAssocs.at(i);
            QList<arp::DbParam> params;
            params.append(arp::DbParam::integerParam(nextVar));
            params.append(arp::DbParam::integerParam(1));
            params.append(arp::DbParam::integerParam(1));
            params.append(arp::DbParam::text(modelId));
            params.append(arp::DbParam::integerParam(v.appDataType));
            params.append(arp::DbParam::text(v.mmsVarName));
            params.append(arp::DbParam::integerParam(v.mmsDataType));
            params.append(arp::DbParam::text(v.dataSetName));
            params.append(arp::DbParam::text(v.mmsLevel));
            if (!m_database->execParams(insSql, params, why)) {
                return noteStep(false, false, *why);
            }
            recordChange(arp::operate::OnlineModifyChange::insert(varTable, nextVar));
        }
    }
    // 4. 若同名模板点表已经在库里，则一并写入点表；不在库里时不建表。
    QList<arp::DbRow> probe;
    QString probeError;
    if (m_database->queryRows(QStringLiteral("SELECT COUNT(*) FROM ") + quoteName(modelName),
                              QList<arp::DbParam>(), &probe, &probeError)) {
        if (!doSaveModelPoints(modelName, points, why)) {
            return false;
        }
    }
    notifyChanged();
    return noteStep(true, true, QString());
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
    /* 表名来自数据行，只做标识符转义。先探一下表在不在：不在就不写，也不建。 */
    QList<arp::DbRow> probe;
    QString probeError;
    if (!m_database->queryRows(QStringLiteral("SELECT COUNT(*) FROM ") + quoteName(modelName),
                               QList<arp::DbParam>(), &probe, &probeError)) {
        setError(why,
                 StudioUi::tr("库里没有模板点表 %1，不能自动新建：%2").arg(modelName, probeError));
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
    m_batchError.clear();
    m_pending.clear();
    if (dbBacked() && m_database->supportsTransactions() && !m_database->inTransaction()) {
        QString ignored;
        m_ownTransaction = m_database->beginTransaction(&ignored);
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
    if ((ok || !m_ownTransaction) && !m_pending.isEmpty() && !commitVersion(&failure)) {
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
    const bool reread = !ok && m_batchWrote && dbBacked();
    m_ownTransaction = false;
    m_batchWrote = false;
    m_batchFailed = false;
    m_batchError.clear();
    m_pending.clear();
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
