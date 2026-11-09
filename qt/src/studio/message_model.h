#ifndef ARP_STUDIO_MESSAGE_MODEL_H
#define ARP_STUDIO_MESSAGE_MODEL_H

#include <QAbstractTableModel>

class StudioStore;

class MessageModel : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit MessageModel(StudioStore* store, QObject* parent = nullptr);

    void refresh();
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

private:
    StudioStore* m_store;
};

#endif
