#include "import_document.h"

namespace arp {
namespace import {

ImportDocument::ImportDocument()
    : sourceKind_(ImportSourceKind::Csv)
{
}

ImportSourceKind ImportDocument::sourceKind() const
{
    return sourceKind_;
}

void ImportDocument::setSourceKind(ImportSourceKind kind)
{
    sourceKind_ = kind;
}

QString ImportDocument::sourcePath() const
{
    return sourcePath_;
}

void ImportDocument::setSourcePath(const QString &path)
{
    sourcePath_ = path;
}

QStringList ImportDocument::sourceColumns() const
{
    return sourceColumns_;
}

void ImportDocument::setSourceColumns(const QStringList &columns)
{
    sourceColumns_ = columns;
}

void ImportDocument::appendRow(const ImportRow &row)
{
    rows_.append(row);
}

QList<ImportRow> ImportDocument::rows() const
{
    return rows_;
}

void ImportDocument::clearRows()
{
    rows_.clear();
}

QStringList ImportDocument::previewHeaders() const
{
    if (!sourceColumns_.isEmpty()) {
        return sourceColumns_;
    }
    if (rows_.isEmpty()) {
        return QStringList();
    }
    return rows_.first().columnNames();
}

QList<QStringList> ImportDocument::previewLines(int maxRows) const
{
    QList<QStringList> lines;
    const QStringList headers = previewHeaders();
    const int limit = maxRows < rows_.size() ? maxRows : rows_.size();
    for (int i = 0; i < limit; ++i) {
        QStringList line;
        const ImportRow &row = rows_.at(i);
        for (int c = 0; c < headers.size(); ++c) {
            line.append(row.value(headers.at(c)).toString());
        }
        lines.append(line);
    }
    return lines;
}

} // namespace import
} // namespace arp
