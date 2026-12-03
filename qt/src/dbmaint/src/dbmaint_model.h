#ifndef ARP_DBMAINT_MODEL_H
#define ARP_DBMAINT_MODEL_H

#include <QAbstractTableModel>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbmaint {

class GridModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit GridModel(QObject *parent = 0);

    void setGrid(const QStringList &sqlNames, const QStringList &headers, const QVector<QStringList> &rows);
    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    QString columnKey(int section) const;

private:
    QStringList m_keys;
    QStringList m_headers;
    QVector<QStringList> m_rows;
};

class CleanupModel : public QAbstractTableModel {
    Q_OBJECT

public:
    struct Row {
        QString table;
        QString title;
        QString note;
        int totalCount;
        int deleteCount;
        bool selectable;
        bool checked;

        Row()
            : totalCount(0)
            , deleteCount(0)
            , selectable(false)
            , checked(false) {
        }
    };

    explicit CleanupModel(QObject *parent = 0);

    void setRows(const QVector<Row> &rows);
    QStringList checkedTables() const;
    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole);
    Qt::ItemFlags flags(const QModelIndex &index) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;

private:
    QVector<Row> m_rows;
};

} // namespace dbmaint
} // namespace arp

#endif
