#ifndef ARP_STUDIO_RECORD_MODEL_H
#define ARP_STUDIO_RECORD_MODEL_H

#include "selection.h"

#include <QAbstractTableModel>
#include <QVector>

namespace arp {
namespace studio {

class StudioStore;

class RecordModel : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit RecordModel(StudioStore* store, QObject* parent = nullptr);

    void setTable(const QString& table, int filterMode, bool hideAddresses);
    void setContext(const AssetSelection& selection, const UnitScope& scope);
    void refresh();

    int sourceRow(int visual) const;
    int visualRow(int source) const;
    QString columnName(int section) const;
    void retranslateHeaders();

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

private:
    void rebuildColumns();
    void rebuildRows();
    bool visible(int source) const;

    StudioStore* m_store;
    QString m_table;
    int m_mode;
    bool m_hideAddresses;
    AssetSelection m_selection;
    UnitScope m_scope;
    QVector<int> m_columnMap;
    QVector<int> m_sourceRows;
};


}  // namespace studio
}  // namespace arp

#endif
