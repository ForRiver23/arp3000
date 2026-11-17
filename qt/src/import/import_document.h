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
    // note 是只给预览看的说明（ICD 里的 desc），不写库、不参与校验。
    void appendRow(const ImportRow &row, const QString &note);
    QList<ImportRow> rows() const;
    QString note(int index) const;
    void clearRows();

    // 预览表里显示说明的那一列的列头；sourceColumns 里写了它才显示。
    static QString noteColumn();

    QStringList previewHeaders() const;
    QList<QStringList> previewLines(int maxRows) const;

private:
    ImportSourceKind m_sourceKind;
    QString m_sourcePath;
    QStringList m_sourceColumns;
    QList<ImportRow> m_rows;
    QStringList m_notes;
};

} // namespace import
} // namespace arp

#endif
