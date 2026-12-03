#include "arp/studio/schema.h"

#include <QDate>
#include <QDateTime>

namespace arp {
namespace studio {

struct RawColumn {
    const char* name;
    const char* sqlType;
    int notNull;
    int length;
    const char* defaultValue;
};

struct RawTable {
    const char* name;
    const char* primaryKey;
    const RawColumn* columns;
    int columnCount;
};

#include "schema_tables.inc"

namespace {

ColumnKind kindFromSql(const QString& sqlType) {
    if (sqlType.startsWith(QLatin1String("NUMBER")) || sqlType.startsWith(QLatin1String("FLOAT"))) {
        return ColumnKind::Number;
    }
    if (sqlType.startsWith(QLatin1String("DATE"))) {
        return ColumnKind::Date;
    }
    if (sqlType.startsWith(QLatin1String("BLOB"))) {
        return ColumnKind::Blob;
    }
    return ColumnKind::Text;
}

QVector<ColumnDef> buildColumns(const RawColumn* columns, int count) {
    QVector<ColumnDef> result;
    for (int c = 0; c < count; ++c) {
        const RawColumn& raw = columns[c];
        ColumnDef column;
        column.name = QString::fromLatin1(raw.name);
        column.sqlType = QString::fromLatin1(raw.sqlType);
        column.kind = kindFromSql(column.sqlType);
        column.notNull = raw.notNull != 0;
        column.length = raw.length;
        column.hasDefault = raw.defaultValue != nullptr;
        if (column.hasDefault) {
            column.defaultValue = QString::fromLatin1(raw.defaultValue);
        }
        result.append(column);
    }
    return result;
}

QVector<TableDef> buildTables() {
    QVector<TableDef> tables;
    for (int i = 0; i < kTableCount; ++i) {
        TableDef table;
        table.name = QString::fromLatin1(kTables[i].name);
        table.primaryKey = QString::fromLatin1(kTables[i].primaryKey);
        table.columns = buildColumns(kTables[i].columns, kTables[i].columnCount);
        tables.append(table);
    }
    return tables;
}

}  // namespace

int TableDef::indexOf(const QString& column) const {
    for (int i = 0; i < columns.size(); ++i) {
        if (columns.at(i).name == column) {
            return i;
        }
    }
    return -1;
}

const QVector<TableDef>& studioTables() {
    static QVector<TableDef>* tables = nullptr;
    if (tables == nullptr) {
        tables = new QVector<TableDef>(buildTables());
    }
    return *tables;
}

const TableDef& unitModelPointTable() {
    static TableDef* table = nullptr;
    if (table == nullptr) {
        table = new TableDef;
        table->primaryKey = QString::fromLatin1("ID");
        table->columns = buildColumns(kUNITMODELPOINTS, kUnitModelPointColumnCount);
    }
    return *table;
}

const TableDef* findTable(const QString& name) {
    const QVector<TableDef>& tables = studioTables();
    for (int i = 0; i < tables.size(); ++i) {
        if (tables.at(i).name == name) {
            return &tables.at(i);
        }
    }
    return nullptr;
}

QString canonicalInteger(const QString& text, bool* ok) {
    if (ok != nullptr) {
        *ok = false;
    }
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    int begin = 0;
    bool negative = false;
    if (trimmed.at(0) == QLatin1Char('-')) {
        negative = true;
        begin = 1;
    }
    if (begin >= trimmed.size()) {
        return QString();
    }
    for (int i = begin; i < trimmed.size(); ++i) {
        if (!trimmed.at(i).isDigit()) {
            return QString();
        }
    }
    QString digits = trimmed.mid(begin);
    int zero = 0;
    while (zero + 1 < digits.size() && digits.at(zero) == QLatin1Char('0')) {
        zero += 1;
    }
    digits = digits.mid(zero);
    if (negative && digits != QLatin1String("0")) {
        digits.prepend(QLatin1Char('-'));
    }
    if (ok != nullptr) {
        *ok = true;
    }
    return digits;
}

bool isDecimalText(const QString& text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    int begin = 0;
    if (trimmed.at(0) == QLatin1Char('-')) {
        begin = 1;
    }
    if (begin >= trimmed.size()) {
        return false;
    }
    bool dot = false;
    int digits = 0;
    for (int i = begin; i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        if (ch == QLatin1Char('.')) {
            if (dot) {
                return false;
            }
            dot = true;
            continue;
        }
        if (!ch.isDigit()) {
            return false;
        }
        digits += 1;
    }
    return dot && digits > 0;
}

QString canonicalNumber(const QString& text, bool* ok) {
    bool integerOk = false;
    const QString asInteger = canonicalInteger(text, &integerOk);
    if (integerOk) {
        if (ok != nullptr) {
            *ok = true;
        }
        return asInteger;
    }
    const QString trimmed = text.trimmed();
    if (!isDecimalText(trimmed)) {
        if (ok != nullptr) {
            *ok = false;
        }
        return QString();
    }
    if (ok != nullptr) {
        *ok = true;
    }
    return trimmed;
}

bool isDateText(const QString& text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    const QDate day = QDate::fromString(trimmed, QString::fromLatin1("yyyy-MM-dd"));
    if (day.isValid()) {
        return true;
    }
    const QDateTime stamp = QDateTime::fromString(
        trimmed, QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
    return stamp.isValid();
}

}  // namespace studio
}  // namespace arp

