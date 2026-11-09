#ifndef ARP_DBCFG_TABLE_MODEL_H
#define ARP_DBCFG_TABLE_MODEL_H

#include "dbcfg_backend.h"
#include "dbcfg_schema.h"

#include <QAbstractTableModel>
#include <QStringList>

namespace arp {
namespace dbcfg {

class DbcfgTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit DbcfgTableModel(QObject *parent = 0);

    void resetPage(const SchemaTable &schema, const DbTablePage &page);
    QStringList columnNames() const;
    QVector<QStringList> rowsSnapshot() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole);

private:
    QString displayForCell(int row, int column) const;
    bool isPasswordColumn(int column) const;

    SchemaTable m_schema;
    QVector<QStringList> m_rows;
};

} // namespace dbcfg
} // namespace arp

#endif
