#include "import_document.h"
#include "import_translate.h"

namespace arp {
namespace import {

ImportDocument::ImportDocument()
    : m_sourceKind(ImportSourceKind::Csv)
{
}

ImportSourceKind ImportDocument::sourceKind() const
{
    return m_sourceKind;
}

void ImportDocument::setSourceKind(ImportSourceKind kind)
{
    m_sourceKind = kind;
}

QString ImportDocument::sourcePath() const
{
    return m_sourcePath;
}

void ImportDocument::setSourcePath(const QString &path)
{
    m_sourcePath = path;
}

QStringList ImportDocument::sourceColumns() const
{
    return m_sourceColumns;
}

void ImportDocument::setSourceColumns(const QStringList &columns)
{
    m_sourceColumns = columns;
}

void ImportDocument::appendRow(const ImportRow &row)
{
    appendRow(row, QString());
}

void ImportDocument::appendRow(const ImportRow &row, const QString &note)
{
    m_rows.append(row);
    m_notes.append(note);
}

QString ImportDocument::note(int index) const
{
    return index >= 0 && index < m_notes.size() ? m_notes.at(index) : QString();
}

QString ImportDocument::noteColumn()
{
    return importTr("说明");
}

QList<ImportRow> ImportDocument::rows() const
{
    return m_rows;
}

void ImportDocument::clearRows()
{
    m_rows.clear();
    m_notes.clear();
}

QStringList ImportDocument::previewHeaders() const
{
    if (!m_sourceColumns.isEmpty()) {
        return m_sourceColumns;
    }
    if (m_rows.isEmpty()) {
        return QStringList();
    }
    return m_rows.first().columnNames();
}

QList<QStringList> ImportDocument::previewLines(int maxRows) const
{
    QList<QStringList> lines;
    const QStringList headers = previewHeaders();
    const int limit = maxRows < m_rows.size() ? maxRows : m_rows.size();
    for (int i = 0; i < limit; ++i) {
        QStringList line;
        const ImportRow &row = m_rows.at(i);
        for (int c = 0; c < headers.size(); ++c) {
            line.append(headers.at(c) == noteColumn() ? note(i)
                                                      : row.value(headers.at(c)).toString());
        }
        lines.append(line);
    }
    return lines;
}

} // namespace import
} // namespace arp
