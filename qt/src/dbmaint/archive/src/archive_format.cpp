#include "archive_format.h"

#include <QJsonArray>

namespace arp {
namespace dbmaint {
namespace format {

void appendU32(QByteArray *out, quint32 value) {
    for (int i = 0; i < 4; ++i) {
        out->append(static_cast<char>((value >> (8 * i)) & 0xffu));
    }
}

void appendU64(QByteArray *out, quint64 value) {
    for (int i = 0; i < 8; ++i) {
        out->append(static_cast<char>((value >> (8 * i)) & 0xffu));
    }
}

quint32 readU32(const char *data) {
    quint32 value = 0;
    for (int i = 3; i >= 0; --i) {
        value = (value << 8) | static_cast<quint8>(data[i]);
    }
    return value;
}

quint64 readU64(const char *data) {
    quint64 value = 0;
    for (int i = 7; i >= 0; --i) {
        value = (value << 8) | static_cast<quint8>(data[i]);
    }
    return value;
}

void appendRow(QByteArray *out, const DbRow &row) {
    for (int i = 0; i < row.size(); ++i) {
        const DbValue &value = row.at(i);
        quint8 kind = 0;
        QByteArray encoded;
        const QByteArray *payload = &value.data;
        if (value.kind == DbValue::Text) {
            kind = 1;
        } else if (value.kind == DbValue::Bytes) {
            kind = 2;
        } else if (value.kind == DbValue::Integer || value.kind == DbValue::Real) {
            /* 归档文件格式保持 0/1/2 兼容：原生数值按文本 UTF-8 落盘，恢复时按列类型还原。 */
            kind = 1;
            encoded = value.text().toUtf8();
            payload = &encoded;
        }
        out->append(static_cast<char>(kind));
        appendU32(out, kind == 0 ? 0u : static_cast<quint32>(payload->size()));
        if (kind != 0) {
            out->append(*payload);
        }
    }
}

bool takeRow(const QByteArray &raw, int *offset, int columnCount, DbRow *row) {
    row->clear();
    int at = *offset;
    for (int c = 0; c < columnCount; ++c) {
        if (at + 5 > raw.size()) {
            return false;
        }
        const quint8 kind = static_cast<quint8>(raw.at(at));
        const quint32 length = readU32(raw.constData() + at + 1);
        at += 5;
        if (kind > 2 || (kind == 0 && length != 0) || length > static_cast<quint32>(raw.size() - at)) {
            return false;
        }
        DbValue value;
        if (kind == 1) {
            value.kind = DbValue::Text;
        } else if (kind == 2) {
            value.kind = DbValue::Bytes;
        }
        if (kind != 0) {
            value.data = raw.mid(at, static_cast<int>(length));
            at += static_cast<int>(length);
        }
        row->append(value);
    }
    *offset = at;
    return true;
}

QJsonObject tableToJson(const ArchiveTableInfo &table, bool withTotals) {
    QJsonObject json;
    json.insert(QStringLiteral("name"), table.name);
    json.insert(QStringLiteral("columns"), QJsonArray::fromStringList(table.columns));
    if (withTotals) {
        json.insert(QStringLiteral("rows"), QString::number(table.rows));
        json.insert(QStringLiteral("sha256"), table.sha256);
    }
    return json;
}

ArchiveTableInfo tableFromJson(const QJsonObject &json) {
    ArchiveTableInfo table;
    table.name = json.value(QStringLiteral("name")).toString();
    const QJsonArray columns = json.value(QStringLiteral("columns")).toArray();
    for (int i = 0; i < columns.size(); ++i) {
        table.columns.append(columns.at(i).toString());
    }
    table.rows = json.value(QStringLiteral("rows")).toString().toLongLong();
    table.sha256 = json.value(QStringLiteral("sha256")).toString();
    return table;
}

QJsonObject manifestToJson(const ArchiveManifest &manifest, bool withTables) {
    QJsonObject json;
    json.insert(QStringLiteral("format"), manifest.formatVersion);
    json.insert(QStringLiteral("purpose"), manifest.purpose == ArchivePurpose::Backup
                                               ? QStringLiteral("backup")
                                               : QStringLiteral("package"));
    json.insert(QStringLiteral("created"), manifest.created.toUTC().toString(Qt::ISODate));
    json.insert(QStringLiteral("sourceDriver"), manifest.sourceDriver);
    json.insert(QStringLiteral("schemaVersion"), manifest.schemaVersion);
    json.insert(QStringLiteral("program"), manifest.program);
    json.insert(QStringLiteral("note"), manifest.note);
    json.insert(QStringLiteral("scope"), manifest.scope);
    if (withTables) {
        QJsonArray tables;
        for (int i = 0; i < manifest.tables.size(); ++i) {
            tables.append(tableToJson(manifest.tables.at(i), true));
        }
        json.insert(QStringLiteral("tables"), tables);
    }
    return json;
}

bool manifestFromJson(const QJsonObject &json, ArchiveManifest *manifest, QString *errorMessage) {
    ArchiveManifest out;
    out.formatVersion = json.value(QStringLiteral("format")).toInt();
    const QString purpose = json.value(QStringLiteral("purpose")).toString();
    if (purpose == QLatin1String("backup")) {
        out.purpose = ArchivePurpose::Backup;
    } else if (purpose == QLatin1String("package")) {
        out.purpose = ArchivePurpose::Package;
    } else {
        *errorMessage = QString::fromUtf8("文件用途无法识别");
        return false;
    }
    out.created = QDateTime::fromString(json.value(QStringLiteral("created")).toString(), Qt::ISODate);
    out.sourceDriver = json.value(QStringLiteral("sourceDriver")).toString();
    out.schemaVersion = json.value(QStringLiteral("schemaVersion")).toString();
    out.program = json.value(QStringLiteral("program")).toString();
    out.note = json.value(QStringLiteral("note")).toString();
    out.scope = json.value(QStringLiteral("scope")).toObject();
    const QJsonArray tables = json.value(QStringLiteral("tables")).toArray();
    for (int i = 0; i < tables.size(); ++i) {
        out.tables.append(tableFromJson(tables.at(i).toObject()));
    }
    *manifest = out;
    return true;
}

}  // namespace format

qint64 ArchiveManifest::totalRows() const {
    qint64 total = 0;
    for (int i = 0; i < tables.size(); ++i) {
        total += tables.at(i).rows;
    }
    return total;
}

const ArchiveTableInfo *ArchiveManifest::findTable(const QString &name) const {
    for (int i = 0; i < tables.size(); ++i) {
        if (tables.at(i).name == name) {
            return &tables.at(i);
        }
    }
    return nullptr;
}

}  // namespace dbmaint
}  // namespace arp
