#ifndef ARP_STUDIO_RECORD_MODEL_H
#define ARP_STUDIO_RECORD_MODEL_H

#include <QAbstractTableModel>
#include <QVector>

class QUndoStack;

namespace arp {
namespace studio {

class RecordBuffer;

/*
 * 点表的表格模型：一行是 RecordBuffer 的一行，一列是表的一列（BLOB 列不显示）。
 * 列标题用中文名，提示里给原列名；存储一律用原列名。
 * 可编辑时改格子经撤销栈的命令落到副本里，不直接写库。改过的格子用粗体标出。
 */
class RecordModel : public QAbstractTableModel {
    Q_OBJECT
public:
    RecordModel(RecordBuffer *buffer, QUndoStack *undo, QObject *parent = nullptr);

    RecordBuffer *buffer() const;
    void setEditable(bool editable);
    bool isEditable() const;

    /* 模型列号与表列号互换；表列号是 TableDef::columns 的下标。 */
    int tableColumn(int section) const;
    int sectionOf(const QString &column) const;
    QString columnName(int section) const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

private slots:
    void onCellUpdated(int index, int column);
    void onAboutToInsert(int at);
    void onInserted(int at);
    void onAboutToRemove(int at);
    void onRemoved(int at);
    void onReloaded();

private:
    RecordBuffer *m_buffer;
    QUndoStack *m_undo;
    QVector<int> m_columns;
    bool m_editable;
};

}  // namespace studio
}  // namespace arp

#endif
