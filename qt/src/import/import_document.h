#ifndef ARP_IMPORT_DOCUMENT_H
#define ARP_IMPORT_DOCUMENT_H

#include "import_row.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace import {

enum class ImportSourceKind {
    Csv,
    Excel,
    Icd,
    Cid
};

class ImportDocument {
public:
    ImportDocument();

    ImportSourceKind sourceKind() const;
    void setSourceKind(ImportSourceKind kind);

    QString sourcePath() const;
    void setSourcePath(const QString &path);

    QStringList sourceColumns() const;
    void setSourceColumns(const QStringList &columns);

    void appendRow(const ImportRow &row);
    QList<ImportRow> rows() const;
    void clearRows();

    QStringList previewHeaders() const;
    QList<QStringList> previewLines(int maxRows) const;

private:
    ImportSourceKind m_sourceKind;
    QString m_sourcePath;
    QStringList m_sourceColumns;
    QList<ImportRow> m_rows;
};

} // namespace import
} // namespace arp

#endif
