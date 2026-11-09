#include "csv_parser.h"
#include "import_translate.h"

#include <QFile>
#include <QTextStream>

namespace arp {
namespace import {

QStringList CsvParser::splitCsvLine(const QString &line)
{
    QStringList fields;
    QString field;
    bool inQuotes = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (inQuotes) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    field.append(QLatin1Char('"'));
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field.append(ch);
            }
        } else {
            if (ch == QLatin1Char('"')) {
                inQuotes = true;
            } else if (ch == QLatin1Char(',')) {
                fields.append(field.trimmed());
                field.clear();
            } else {
                field.append(ch);
            }
        }
    }
    fields.append(field.trimmed());
    return fields;
}

static AllowedTable tableFromTargetColumn(const QString &targetTable)
{
    return tableFromName(targetTable);
}

static void fillRowFromMapping(ImportRow *row, const QStringList &headers, const QStringList &values)
{
    for (int i = 0; i < headers.size() && i < values.size(); ++i) {
        const QString header = headers.at(i).trimmed();
        if (header.isEmpty()) {
            continue;
        }
        if (header.compare(QLatin1String("TARGET_TABLE"), Qt::CaseInsensitive) == 0) {
            row->setTargetTable(tableFromTargetColumn(values.at(i)));
            continue;
        }
        row->setValue(header, values.at(i));
    }
}

bool CsvParser::parseFile(const QString &path, ImportDocument *document, QString *errorMessage)
{
    if (document == 0) {
        if (errorMessage != 0) {
            *errorMessage = importTr("文档指针为空");
        }
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorMessage != 0) {
            *errorMessage = importTr("无法打开文件");
        }
        return false;
    }
    QTextStream in(&file);
    in.setCodec("UTF-8");
    QString headerLine = in.readLine();
    if (headerLine.startsWith(QChar(0xFEFF))) {
        headerLine = headerLine.mid(1);
    }
    const QStringList headers = splitCsvLine(headerLine);
    if (headers.isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = importTr("缺少表头行");
        }
        return false;
    }
    document->clearRows();
    document->setSourceColumns(headers);
    document->setSourcePath(path);
    document->setSourceKind(ImportSourceKind::Csv);

    while (!in.atEnd()) {
        const QString line = in.readLine();
        if (line.trimmed().isEmpty()) {
            continue;
        }
        const QStringList values = splitCsvLine(line);
        ImportRow row(AllowedTable::RtAnalog);
        fillRowFromMapping(&row, headers, values);
        if (!row.hasColumn(QLatin1String("TARGET_TABLE"))) {
            const QString signalType = row.value(QLatin1String("SIGNAL_TYPE")).toString().toUpper();
            if (signalType == QLatin1String("YC")) {
                row.setTargetTable(AllowedTable::RtAnalog);
            } else if (signalType == QLatin1String("YX")) {
                row.setTargetTable(AllowedTable::RtDigital);
            } else if (signalType == QLatin1String("YK")) {
                row.setTargetTable(AllowedTable::RtControl);
            } else if (signalType == QLatin1String("YM")) {
                row.setTargetTable(AllowedTable::RtPower);
            } else if (signalType == QLatin1String("YS")) {
                row.setTargetTable(AllowedTable::ArpSet);
            } else if (signalType == QLatin1String("LD")) {
                row.setTargetTable(AllowedTable::LdTable61850);
            } else if (signalType == QLatin1String("VAR")) {
                row.setTargetTable(AllowedTable::VarAssocTable61850);
            } else if (signalType == QLatin1String("MODEL")) {
                row.setTargetTable(AllowedTable::CfgUnitModel);
            }
        }
        document->appendRow(row);
    }
    return true;
}

} // namespace import
} // namespace arp
