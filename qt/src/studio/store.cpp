#include "store.h"

#include "arp/db/database.h"
#include "column_labels.h"
#include "field_rules.h"
#include "module_link.h"
#include "sample_data.h"
#include "schema.h"
#include "studio_ui.h"

#include <QStringList>

namespace arp {
namespace studio {

namespace {

bool sameId(const QString& left, const QString& right) {
    bool leftOk = false;
    bool rightOk = false;
    const QString a = canonicalInteger(left, &leftOk);
    const QString b = canonicalInteger(right, &rightOk);
    if (leftOk && rightOk) {
        return a == b;
    }
    return left.trimmed() == right.trimmed();
}

QString quoteName(const QString& name) {
    return QLatin1Char('"') + name + QLatin1Char('"');
}

bool isSqliteDriver(const arp::db::Database* db) {
    return db != nullptr && db->driver().compare(QLatin1String("sqlite"), Qt::CaseInsensitive) == 0;
}

/* 占位符的写法：Oracle 的日期要 TO_DATE 指定格式，SQLite 直接存文本。 */
QString valueSql(const arp::db::Database* db, const ColumnDef& column, const QString& value) {
    if (column.kind != ColumnKind::Date || isSqliteDriver(db) || value.isEmpty()) {
        return QString(QLatin1Char('?'));
    }
    const QString format = value.size() > 10 ? QString::fromLatin1("YYYY-MM-DD HH24:MI:SS")
                                             : QString::fromLatin1("YYYY-MM-DD");
    return QString::fromLatin1("TO_DATE(?, '") + format + QString::fromLatin1("')");
}

/* 空值：可空列写 NULL；非空列写空串。BLOB 列按 UTF-8 字节写，读回也按 UTF-8。 */
arp::DbParam paramOf(const ColumnDef& column, const QString& value) {
    if (value.isEmpty() && !column.notNull) {
        return arp::DbParam::nullParam();
    }
    if (column.kind == ColumnKind::Blob) {
        return arp::DbParam::bytes(value.toUtf8());
    }
    return arp::DbParam::text(value);
}

QString textOf(const arp::DbValue& value) {
    if (value.isNull()) {
        return QString();
    }
    if (value.isBytes()) {
        return QString::fromUtf8(value.bytes());
    }
    return value.text();
}

}  // namespace

StudioStore::StudioStore(QObject* parent)
    : QObject(parent),
      m_silent(false),
      m_externalTouches(0),
      m_externalMessage(false),
      m_arpDb(nullptr) {
    m_source = StudioUi::tr("内存示例");
}

StudioStore::~StudioStore() {
    disconnectDb();
}

bool StudioStore::dbBacked() const {
    return m_arpDb != nullptr && m_arpDb->isOpen();
}

arp::db::Database* StudioStore::database() const {
    return dbBacked() ? m_arpDb : nullptr;
}

bool StudioStore::loadInitial(QString* error) {
    if (dbBacked()) {
        m_silent = true;
        const bool ok = loadTablesFromDb(error);
        m_silent = false;
        notifyChanged();
        return ok;
    }
    m_silent = true;
    m_rows.clear();
    m_messages.clear();
    m_replaced.clear();
    m_externalTouches = 0;
    m_externalMessage = false;
    m_db = DbSettings();
    QString err;
    if (!fillSampleData(this, &err)) {
        m_silent = false;
        m_source = StudioUi::tr("内存示例");
        if (error != nullptr) {
            *error = err;
        }
        notifyChanged();
        return false;
    }
    m_db.driver = QString::fromLatin1("mysql");
    m_db.library = QString::fromLatin1("libmysqlclient");
    linkExternalModules(this);
    if (m_source.isEmpty()) {
        m_source = StudioUi::tr("内存示例");
    }
    m_silent = false;
    notifyChanged();
    return true;
}

int StudioStore::columnIndex(const QString& table, const QString& column) const {
    const TableDef* def = findTable(table);
    if (def == nullptr) {
        return -1;
    }
    return def->indexOf(column);
}

int StudioStore::rowCount(const QString& table) const {
    return m_rows.value(table).size();
}

QString StudioStore::cell(const QString& table, int row, int column) const {
    const QVector<QVector<QString> > rows = m_rows.value(table);
    if (row < 0 || row >= rows.size()) {
        return QString();
    }
    if (column < 0 || column >= rows.at(row).size()) {
        return QString();
    }
    return rows.at(row).at(column);
}

QString StudioStore::cell(const QString& table, int row, const QString& column) const {
    return cell(table, row, columnIndex(table, column));
}

QVector<QString> StudioStore::row(const QString& table, int index) const {
    const QVector<QVector<QString> > rows = m_rows.value(table);
    if (index < 0 || index >= rows.size()) {
        return QVector<QString>();
    }
    return rows.at(index);
}

QVector<QString> StudioStore::blankRow(const QString& table) const {
    QVector<QString> values;
    const TableDef* def = findTable(table);
    if (def == nullptr) {
        return values;
    }
    for (int i = 0; i < def->columns.size(); ++i) {
        const ColumnDef& column = def->columns.at(i);
        if (isHiddenAddress(table, column.name)) {
            values.append(QString());
        } else if (column.hasDefault) {
            values.append(column.defaultValue);
        } else if (column.notNull && column.kind == ColumnKind::Number) {
            values.append(QString::fromLatin1("0"));
        } else {
            values.append(QString());
        }
    }
    return values;
}

QString StudioStore::suggestId(const QString& table) const {
    const TableDef* def = findTable(table);
    if (def == nullptr) {
        return QString::fromLatin1("1");
    }
    const int index = def->indexOf(def->primaryKey);
    qlonglong best = 0;
    bool any = false;
    const int count = rowCount(table);
    for (int row = 0; row < count; ++row) {
        bool ok = false;
        const qlonglong value = cell(table, row, index).toLongLong(&ok);
        if (ok && (!any || value > best)) {
            best = value;
            any = true;
        }
    }
    if (!any) {
        return QString::fromLatin1("1");
    }
    return QString::number(best + 1);
}

QVector<QString> StudioStore::scrubRow(const QString& table, const QVector<QString>& input) const {
    QVector<QString> values;
    const TableDef* def = findTable(table);
    if (def == nullptr) {
        return values;
    }
    for (int i = 0; i < def->columns.size() && i < input.size(); ++i) {
        values.append(scrubStoredValue(table, def->columns.at(i).name, input.at(i)));
    }
    return values;
}

bool StudioStore::validate(const QString& table, const QVector<QString>& input, int editingRow,
                           QVector<QString>* normalized, QString* error) const {
    const TableDef* def = findTable(table);
    if (def == nullptr) {
        if (error != nullptr) {
            *error = StudioUi::tr("未知表");
        }
        return false;
    }
    if (input.size() != def->columns.size()) {
        if (error != nullptr) {
            *error = StudioUi::tr("字段数量与列不一致");
        }
        return false;
    }
    QVector<QString> values = scrubRow(table, input);
    for (int i = 0; i < def->columns.size(); ++i) {
        const ColumnDef& column = def->columns.at(i);
        QString text = values.at(i).trimmed();
        if (column.kind == ColumnKind::Number) {
            if (text.isEmpty()) {
                if (column.notNull) {
                    if (error != nullptr) {
                        *error = StudioUi::tr("字段 %1 不能为空").arg(columnLabel(column.name));
                    }
                    return false;
                }
            } else {
                bool ok = false;
                text = canonicalNumber(text, &ok);
                if (!ok) {
                    if (error != nullptr) {
                        *error = StudioUi::tr("字段 %1 不是数字").arg(columnLabel(column.name));
                    }
                    return false;
                }
                if (column.name == def->primaryKey) {
                    bool integerOk = false;
                    const QString integer = canonicalInteger(text, &integerOk);
                    if (!integerOk) {
                        if (error != nullptr) {
                            *error = StudioUi::tr("字段 %1 不是整数").arg(columnLabel(column.name));
                        }
                        return false;
                    }
                    text = integer;
                }
            }
        } else if (column.kind == ColumnKind::Date) {
            if (!isDateText(text)) {
                if (error != nullptr) {
                    *error = StudioUi::tr("字段 %1 的日期格式不正确").arg(columnLabel(column.name));
                }
                return false;
            }
        } else if (column.kind == ColumnKind::Text) {
            if (text.isEmpty() && column.notNull && !isPasswordColumn(table, column.name)) {
                if (error != nullptr) {
                    *error = StudioUi::tr("字段 %1 不能为空").arg(columnLabel(column.name));
                }
                return false;
            }
            if (column.length > 0 && text.size() > column.length) {
                if (error != nullptr) {
                    *error = StudioUi::tr("字段 %1 超出长度 %2").arg(columnLabel(column.name)).arg(column.length);
                }
                return false;
            }
        }
        values[i] = text;
    }
    const int pk = def->indexOf(def->primaryKey);
    const QString id = values.at(pk);
    const int count = rowCount(table);
    for (int row = 0; row < count; ++row) {
        if (row == editingRow) {
            continue;
        }
        if (sameId(cell(table, row, pk), id)) {
            if (error != nullptr) {
                *error = StudioUi::tr("主键 %1 的值已存在").arg(def->primaryKey);
            }
            return false;
        }
    }
    if (normalized != nullptr) {
        *normalized = values;
    }
    return true;
}

bool StudioStore::insertRow(const QString& table, const QVector<QString>& input, QString* error) {
    QVector<QString> normalized;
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

bool StudioStore::updateRow(const QString& table, int index, const QVector<QString>& input, QString* error) {
    if (index < 0 || index >= rowCount(table)) {
        if (error != nullptr) {
            *error = StudioUi::tr("记录不存在");
        }
        return false;
    }
    QVector<QString> normalized;
    if (!validate(table, input, index, &normalized, error)) {
        return false;
    }
    if (dbBacked()) {
        const TableDef* def = findTable(table);
        const QString oldId = def == nullptr ? QString() : cell(table, index, def->primaryKey);
        if (!dbUpdate(table, oldId, normalized, error)) {
            return false;
        }
    }
    m_rows[table][index] = normalized;
    notifyChanged();
    return true;
}

bool StudioStore::hasReference(const QString& table, const QString& column, const QString& id) const {
    const int index = columnIndex(table, column);
    if (index < 0 || id.isEmpty()) {
        return false;
    }
    const int count = rowCount(table);
    for (int row = 0; row < count; ++row) {
        if (sameId(cell(table, row, index), id)) {
            return true;
        }
    }
    return false;
}

bool StudioStore::canRemove(const QString& table, int index, QString* error) const {
    const TableDef* def = findTable(table);
    if (def == nullptr || index < 0 || index >= rowCount(table)) {
        if (error != nullptr) {
            *error = StudioUi::tr("记录不存在");
        }
        return false;
    }
    const QString id = cell(table, index, def->primaryKey);
    bool used = false;
    if (table == QLatin1String("CFGSITE")) {
        used = hasReference(QLatin1String("CFGBAY"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("RTUNITINFO"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("RTNODEINFO"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("CFGCOMMPORT"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("RTANALOG"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("RTDIGITAL"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("RTCONTROL"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("RTPOWER"), QLatin1String("SITEID"), id)
            || hasReference(QLatin1String("ARPSET"), QLatin1String("SITEID"), id);
    } else if (table == QLatin1String("CFGBAY")) {
        used = hasReference(QLatin1String("CFGEQUIP"), QLatin1String("BAYID"), id)
            || hasReference(QLatin1String("RTUNITINFO"), QLatin1String("BAYID"), id)
            || hasReference(QLatin1String("RTANALOG"), QLatin1String("BAYID"), id)
            || hasReference(QLatin1String("RTDIGITAL"), QLatin1String("BAYID"), id)
            || hasReference(QLatin1String("RTCONTROL"), QLatin1String("BAYID"), id)
            || hasReference(QLatin1String("RTPOWER"), QLatin1String("BAYID"), id)
            || hasReference(QLatin1String("ARPSET"), QLatin1String("BAYID"), id);
    } else if (table == QLatin1String("CFGEQUIP")) {
        used = hasReference(QLatin1String("RTANALOG"), QLatin1String("EQUIPID"), id)
            || hasReference(QLatin1String("RTDIGITAL"), QLatin1String("EQUIPID"), id)
            || hasReference(QLatin1String("RTCONTROL"), QLatin1String("EQUIPID"), id)
            || hasReference(QLatin1String("RTPOWER"), QLatin1String("EQUIPID"), id)
            || hasReference(QLatin1String("ARPSET"), QLatin1String("EQUIPID"), id);
    } else if (table == QLatin1String("PROTOCOLS")) {
        const QString protocolId = cell(table, index, QLatin1String("PROTOCOLID"));
        used = hasReference(QLatin1String("CFGCOMMPORT"), QLatin1String("PORTPROTOCOLID"), protocolId);
    } else if (table == QLatin1String("CFGSYSUSERGROUP")) {
        used = hasReference(QLatin1String("CFGSYSUSER"), QLatin1String("USERGROUPID"), id);
    }
    if (used) {
        if (error != nullptr) {
            *error = StudioUi::tr("该记录仍被其他记录引用，不能删除。");
        }
        return false;
    }
    return true;
}

bool StudioStore::removeRow(const QString& table, int index, QString* error) {
    if (!canRemove(table, index, error)) {
        return false;
    }
    if (dbBacked()) {
        const TableDef* def = findTable(table);
        const QString id = def == nullptr ? QString() : cell(table, index, def->primaryKey);
        if (!dbDelete(table, id, error)) {
            return false;
        }
    }
    m_rows[table].removeAt(index);
    notifyChanged();
    return true;
}

bool StudioStore::appendSample(const QString& table, const QVector<QString>& input, QString* error) {
    const TableDef* def = findTable(table);
    if (def == nullptr || input.size() != def->columns.size()) {
        if (error != nullptr) {
            *error = StudioUi::tr("示例记录与 %1 的列不一致").arg(tableLabel(table));
        }
        return false;
    }
    const QVector<QString> values = scrubRow(table, input);
    const int pk = def->indexOf(def->primaryKey);
    const int count = rowCount(table);
    for (int row = 0; row < count; ++row) {
        if (sameId(cell(table, row, pk), values.at(pk))) {
            if (error != nullptr) {
                *error = StudioUi::tr("示例主键重复");
            }
            return false;
        }
    }
    for (int i = 0; i < def->columns.size(); ++i) {
        const ColumnDef& column = def->columns.at(i);
        if (column.kind != ColumnKind::Number || values.at(i).isEmpty()) {
            continue;
        }
        bool ok = false;
        canonicalNumber(values.at(i), &ok);
        if (!ok) {
            if (error != nullptr) {
                *error = StudioUi::tr("示例字段 %1 不是数字").arg(columnLabel(column.name));
            }
            return false;
        }
    }
    if (dbBacked() && !dbInsert(table, values, error)) {
        return false;
    }
    m_rows[table].append(values);
    return true;
}

void StudioStore::appendMessage(const MessageRecord& message) {
    m_messages.append(message);
    notifyChanged();
}

const QVector<MessageRecord>& StudioStore::messages() const {
    return m_messages;
}

UnitScope StudioStore::unitsFor(const AssetSelection& selection) const {
    UnitScope scope;
    scope.all = false;
    if (!selection.hasSite && !selection.hasBay && !selection.hasEquip && !selection.hasUnit) {
        scope.all = true;
        return scope;
    }
    if (selection.hasUnit) {
        scope.unitIds.append(selection.unitId);
        return scope;
    }
    if (selection.hasEquip) {
        const int count = rowCount(QLatin1String("CFGEQUIP"));
        for (int row = 0; row < count; ++row) {
            if (!sameId(cell(QLatin1String("CFGEQUIP"), row, QLatin1String("EQUIPID")), selection.equipId)) {
                continue;
            }
            const QString link = cell(QLatin1String("CFGEQUIP"), row, QLatin1String("LINKUNITID")).trimmed();
            if (!link.isEmpty()) {
                scope.unitIds.append(link);
            }
            return scope;
        }
        return scope;
    }
    const int units = rowCount(QLatin1String("RTUNITINFO"));
    for (int row = 0; row < units; ++row) {
        bool match = false;
        if (selection.hasBay) {
            match = sameId(cell(QLatin1String("RTUNITINFO"), row, QLatin1String("BAYID")), selection.bayId);
        } else if (selection.hasSite) {
            match = sameId(cell(QLatin1String("RTUNITINFO"), row, QLatin1String("SITEID")), selection.siteId);
        }
        if (match) {
            scope.unitIds.append(cell(QLatin1String("RTUNITINFO"), row, QLatin1String("UNITID")));
        }
    }
    return scope;
}

bool StudioStore::swapHostSlave(int nodeRow, QString* error) {
    const QString table = QLatin1String("RTNODEINFO");
    if (nodeRow < 0 || nodeRow >= rowCount(table)) {
        if (error != nullptr) {
            *error = StudioUi::tr("请先选择节点");
        }
        return false;
    }
    const int role = columnIndex(table, QLatin1String("HOSTSLAVEPROP"));
    const int alias = columnIndex(table, QLatin1String("NODEALIAID"));
    const QString current = cell(table, nodeRow, role);
    const QString aliasId = cell(table, nodeRow, alias);
    int peer = -1;
    const int count = rowCount(table);
    for (int row = 0; row < count; ++row) {
        if (row == nodeRow) {
            continue;
        }
        if (sameId(cell(table, row, alias), aliasId)) {
            peer = row;
            break;
        }
    }
    QString next = QString::fromLatin1("1");
    if (current == QLatin1String("1")) {
        next = QString::fromLatin1("0");
    }
    QVector<QString> nodeNext = m_rows[table][nodeRow];
    QVector<QString> peerNext;
    if (peer >= 0) {
        peerNext = m_rows[table][peer];
        nodeNext[role] = peerNext[role];
        peerNext[role] = current;
    } else {
        nodeNext[role] = next;
    }
    if (dbBacked()) {
        const TableDef* def = findTable(table);
        const QString pkName = def == nullptr ? QString() : def->primaryKey;
        const QString nodeId = cell(table, nodeRow, pkName);
        if (!dbUpdate(table, nodeId, nodeNext, error)) {
            return false;
        }
        if (peer >= 0 && !dbUpdate(table, cell(table, peer, pkName), peerNext, error)) {
            QString ignored;
            dbUpdate(table, nodeId, m_rows[table][nodeRow], &ignored);
            return false;
        }
    }
    m_rows[table][nodeRow] = nodeNext;
    if (peer >= 0) {
        m_rows[table][peer] = peerNext;
    }
    notifyChanged();
    return true;
}

DbSettings StudioStore::dbSettings() const {
    return m_db;
}

void StudioStore::setDbSettings(const DbSettings& settings) {
    m_db = settings;
    notifyChanged();
}

QString StudioStore::dataSourceText() const {
    return m_source;
}

void StudioStore::setSourceText(const QString& text) {
    m_source = text;
}

int StudioStore::externalAddRow(const QString& table) {
    if (findTable(table) == nullptr) {
        return -1;
    }
    /* 接库后外部模块只能读，不能直接改缓存，否则和库里的数据对不上。 */
    if (dbBacked()) {
        return -1;
    }
    if (!m_replaced.contains(table)) {
        m_rows[table].clear();
        m_replaced.insert(table);
    }
    m_rows[table].append(blankRow(table));
    m_externalTouches += 1;
    return m_rows[table].size() - 1;
}

int StudioStore::externalSetCell(const QString& table, int row, const QString& column, const QString& value) {
    if (dbBacked()) {
        return -1;
    }
    const int index = columnIndex(table, column);
    if (index < 0 || row < 0 || row >= rowCount(table)) {
        return -1;
    }
    m_rows[table][row][index] = scrubStoredValue(table, column, value);
    m_externalTouches += 1;
    return 0;
}

int StudioStore::externalAddMessage(const MessageRecord& message) {
    if (!m_externalMessage) {
        m_messages.clear();
        m_externalMessage = true;
    }
    m_messages.append(message);
    m_externalTouches += 1;
    return m_messages.size() - 1;
}

void StudioStore::externalSetDb(const DbSettings& settings) {
    m_db = settings;
    m_db.user = settings.user;
    m_externalTouches += 1;
}

int StudioStore::externalTouches() const {
    return m_externalTouches;
}

void StudioStore::notifyChanged() {
    if (!m_silent) {
        emit changed();
    }
}

bool StudioStore::connectDb(const QString& iniPath, QString* error) {
    disconnectDb();
    arp::db::Database* db = new arp::db::Database();
    if (!db->loadFromIni(iniPath, error) || !db->open(error)) {
        delete db;
        return false;
    }
    m_arpDb = db;
    m_db.driver = db->driver();
    m_db.library = db->libraryName();
    m_db.host = db->host();
    m_db.port = QString::number(db->port());
    m_db.databaseName = db->databaseName();
    m_db.user = db->user();
    m_silent = true;
    const bool ok = loadTablesFromDb(error);
    m_silent = false;
    if (!ok) {
        disconnectDb();
        notifyChanged();
        return false;
    }
    m_source = StudioUi::tr("数据库：%1").arg(db->databaseName());
    notifyChanged();
    return true;
}

void StudioStore::disconnectDb() {
    if (m_arpDb == nullptr) {
        return;
    }
    m_arpDb->close();
    delete m_arpDb;
    m_arpDb = nullptr;
    m_source = StudioUi::tr("内存示例");
}

bool StudioStore::loadTablesFromDb(QString* error) {
    if (!dbBacked()) {
        if (error != nullptr) {
            *error = StudioUi::tr("数据库未连接");
        }
        return false;
    }
    QHash<QString, QVector<QVector<QString> > > loaded;
    const QVector<TableDef>& tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        const TableDef& def = tables.at(t);
        QStringList names;
        for (int c = 0; c < def.columns.size(); ++c) {
            names.append(quoteName(def.columns.at(c).name));
        }
        const QString sql = QString::fromLatin1("SELECT ") + names.join(QString::fromLatin1(", "))
            + QString::fromLatin1(" FROM ") + quoteName(def.name)
            + QString::fromLatin1(" ORDER BY ") + quoteName(def.primaryKey);
        QList<arp::DbRow> rows;
        if (!m_arpDb->queryRows(sql, QList<arp::DbParam>(), &rows, error)) {
            return false;
        }
        QVector<QVector<QString> > values;
        for (int r = 0; r < rows.size(); ++r) {
            QVector<QString> line;
            for (int c = 0; c < def.columns.size(); ++c) {
                line.append(c < rows.at(r).size() ? textOf(rows.at(r).at(c)) : QString());
            }
            values.append(line);
        }
        loaded.insert(def.name, values);
    }
    m_rows = loaded;
    return true;
}

bool StudioStore::dbInsert(const QString& table, const QVector<QString>& values, QString* error) {
    const TableDef* def = findTable(table);
    if (def == nullptr || values.size() != def->columns.size()) {
        if (error != nullptr) {
            *error = StudioUi::tr("记录与表的列不一致");
        }
        return false;
    }
    QStringList names;
    QStringList marks;
    QList<arp::DbParam> params;
    for (int c = 0; c < def->columns.size(); ++c) {
        const ColumnDef& column = def->columns.at(c);
        names.append(quoteName(column.name));
        marks.append(valueSql(m_arpDb, column, values.at(c)));
        params.append(paramOf(column, values.at(c)));
    }
    const QString sql = QString::fromLatin1("INSERT INTO ") + quoteName(table)
        + QString::fromLatin1(" (") + names.join(QString::fromLatin1(", "))
        + QString::fromLatin1(") VALUES (") + marks.join(QString::fromLatin1(", ")) + QString::fromLatin1(")");
    return m_arpDb->execParams(sql, params, error);
}

bool StudioStore::dbUpdate(const QString& table, const QString& oldId, const QVector<QString>& values,
                           QString* error) {
    const TableDef* def = findTable(table);
    if (def == nullptr || values.size() != def->columns.size()) {
        if (error != nullptr) {
            *error = StudioUi::tr("记录与表的列不一致");
        }
        return false;
    }
    QStringList assigns;
    QList<arp::DbParam> params;
    for (int c = 0; c < def->columns.size(); ++c) {
        const ColumnDef& column = def->columns.at(c);
        assigns.append(quoteName(column.name) + QString::fromLatin1(" = ") + valueSql(m_arpDb, column, values.at(c)));
        params.append(paramOf(column, values.at(c)));
    }
    params.append(arp::DbParam::text(oldId));
    const QString sql = QString::fromLatin1("UPDATE ") + quoteName(table)
        + QString::fromLatin1(" SET ") + assigns.join(QString::fromLatin1(", "))
        + QString::fromLatin1(" WHERE ") + quoteName(def->primaryKey) + QString::fromLatin1(" = ?");
    return m_arpDb->execParams(sql, params, error);
}

bool StudioStore::dbDelete(const QString& table, const QString& id, QString* error) {
    const TableDef* def = findTable(table);
    if (def == nullptr) {
        if (error != nullptr) {
            *error = StudioUi::tr("未知表");
        }
        return false;
    }
    const QString sql = QString::fromLatin1("DELETE FROM ") + quoteName(table)
        + QString::fromLatin1(" WHERE ") + quoteName(def->primaryKey) + QString::fromLatin1(" = ?");
    QList<arp::DbParam> params;
    params.append(arp::DbParam::text(id));
    return m_arpDb->execParams(sql, params, error);
}

}  // namespace studio
}  // namespace arp

