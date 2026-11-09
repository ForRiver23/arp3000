#include "store.h"

#include "field_rules.h"
#include "module_link.h"
#include "sample_data.h"
#include "schema.h"
#include "studio_ui.h"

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

}  // namespace

StudioStore::StudioStore(QObject* parent)
    : QObject(parent),
      m_silent(false),
      m_externalTouches(0),
      m_externalMessage(false) {
    m_source = StudioUi::tr("In-memory sample");
}

bool StudioStore::loadInitial(QString* error) {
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
        m_source = StudioUi::tr("In-memory sample");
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
        m_source = StudioUi::tr("In-memory sample");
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
            *error = StudioUi::tr("Unknown table");
        }
        return false;
    }
    if (input.size() != def->columns.size()) {
        if (error != nullptr) {
            *error = StudioUi::tr("Field count does not match the columns");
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
                        *error = StudioUi::tr("Field %1 cannot be empty").arg(column.name);
                    }
                    return false;
                }
            } else {
                bool ok = false;
                text = canonicalNumber(text, &ok);
                if (!ok) {
                    if (error != nullptr) {
                        *error = StudioUi::tr("Field %1 is not a number").arg(column.name);
                    }
                    return false;
                }
                if (column.name == def->primaryKey) {
                    bool integerOk = false;
                    const QString integer = canonicalInteger(text, &integerOk);
                    if (!integerOk) {
                        if (error != nullptr) {
                            *error = StudioUi::tr("Field %1 is not an integer").arg(column.name);
                        }
                        return false;
                    }
                    text = integer;
                }
            }
        } else if (column.kind == ColumnKind::Date) {
            if (!isDateText(text)) {
                if (error != nullptr) {
                    *error = StudioUi::tr("Field %1 must use the date format YYYY-MM-DD HH:MM:SS").arg(column.name);
                }
                return false;
            }
        } else if (column.kind == ColumnKind::Text) {
            if (text.isEmpty() && column.notNull && !isPasswordColumn(table, column.name)) {
                if (error != nullptr) {
                    *error = StudioUi::tr("Field %1 cannot be empty").arg(column.name);
                }
                return false;
            }
            if (column.length > 0 && text.size() > column.length) {
                if (error != nullptr) {
                    *error = StudioUi::tr("Field %1 exceeds length %2").arg(column.name).arg(column.length);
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
                *error = StudioUi::tr("Primary key %1 already exists").arg(def->primaryKey);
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
    m_rows[table].append(normalized);
    notifyChanged();
    return true;
}

bool StudioStore::updateRow(const QString& table, int index, const QVector<QString>& input, QString* error) {
    if (index < 0 || index >= rowCount(table)) {
        if (error != nullptr) {
            *error = StudioUi::tr("Record does not exist");
        }
        return false;
    }
    QVector<QString> normalized;
    if (!validate(table, input, index, &normalized, error)) {
        return false;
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
            *error = StudioUi::tr("Record does not exist");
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
            *error = StudioUi::tr("This record is still referenced and cannot be deleted.");
        }
        return false;
    }
    return true;
}

bool StudioStore::removeRow(const QString& table, int index, QString* error) {
    if (!canRemove(table, index, error)) {
        return false;
    }
    m_rows[table].removeAt(index);
    notifyChanged();
    return true;
}

bool StudioStore::appendSample(const QString& table, const QVector<QString>& input, QString* error) {
    const TableDef* def = findTable(table);
    if (def == nullptr || input.size() != def->columns.size()) {
        if (error != nullptr) {
            *error = StudioUi::tr("The sample row does not match the columns of %1").arg(table);
        }
        return false;
    }
    const QVector<QString> values = scrubRow(table, input);
    const int pk = def->indexOf(def->primaryKey);
    const int count = rowCount(table);
    for (int row = 0; row < count; ++row) {
        if (sameId(cell(table, row, pk), values.at(pk))) {
            if (error != nullptr) {
                *error = StudioUi::tr("Duplicate sample primary key");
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
                *error = StudioUi::tr("Sample field %1 is not a number").arg(column.name);
            }
            return false;
        }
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
            *error = StudioUi::tr("Select a node first");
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
    if (peer >= 0) {
        const QString peerRole = cell(table, peer, role);
        m_rows[table][nodeRow][role] = peerRole;
        m_rows[table][peer][role] = current;
    } else {
        m_rows[table][nodeRow][role] = next;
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
    if (!m_replaced.contains(table)) {
        m_rows[table].clear();
        m_replaced.insert(table);
    }
    m_rows[table].append(blankRow(table));
    m_externalTouches += 1;
    return m_rows[table].size() - 1;
}

int StudioStore::externalSetCell(const QString& table, int row, const QString& column, const QString& value) {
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
