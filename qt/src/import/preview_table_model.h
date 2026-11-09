#ifndef ARP_PREVIEW_TABLE_MODEL_H
#define ARP_PREVIEW_TABLE_MODEL_H

#include "import_document.h"

#include <QAbstractTableModel>

namespace arp {
namespace import {

class PreviewTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit PreviewTableModel(QObject *parent = 0);

    void setDocument(const ImportDocument &document);
    int maxPreviewRows() const;
    void setMaxPreviewRows(int rows);

    int rowCount(const QModelIndex &parent) const;
    int columnCount(const QModelIndex &parent) const;
    QVariant data(const QModelIndex &index, int role) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const;

private:
    ImportDocument document_;
    int maxPreviewRows_;
};

} // namespace import
} // namespace arp

#endif
