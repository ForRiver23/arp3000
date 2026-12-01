#ifndef ARP_STUDIO_RECORD_MODEL_H
#define ARP_STUDIO_RECORD_MODEL_H

#include "arp/studio/export.h"

#include "arp/studio/param_spec.h"

#include <QAbstractTableModel>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

class QUndoStack;

namespace arp {
namespace studio {

class RecordBuffer;

/*
 * 点表的表格模型：一行是 RecordBuffer 的一行，一列是表的一列（BLOB 列不显示；可以只列其中几列）。
 * 列标题用中文名（可以按列另给），提示里给原列名；存储一律用原列名。
 * 可编辑时改格子经撤销栈的命令落到副本里，不直接写库。改过的格子用粗体标出。
 */
class ARP_STUDIO_CORE_EXPORT RecordModel : public QAbstractTableModel {
    Q_OBJECT
public:
    RecordModel(RecordBuffer *buffer, QUndoStack *undo, QObject *parent = nullptr);

    RecordBuffer *buffer() const;
    void setEditable(bool editable);
    bool isEditable() const;
    /* 只列 columns 里的列（原列名，按给出的顺序）；空时列出全部非 BLOB 列。
     * titles 按原列名给列标题，覆盖通用的中文列名。 */
    void setColumns(const QStringList &columns, const QHash<QString, QString> &titles);
    /* 列的说明（原列名 → 文字）：这一列格子的悬停提示。表头的悬停提示仍是原列名。 */
    void setColumnNotes(const QHash<QString, QString> &notes);
    /* 按选项显示的列（原列名）：外键、代码值显示成名称，编辑时给下拉（RecordGrid 的委托）。 */
    void setChoices(const QString &column, const QVector<ParamChoice> &choices);
    bool hasChoices(int section) const;
    QVector<ParamChoice> choicesAt(int section) const;
    /* 这一列「（无）」写的值（blankValue）。 */
    QString blankValueAt(int section) const;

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
    void resetColumns(const QStringList &columns);

    RecordBuffer *m_buffer;
    QUndoStack *m_undo;
    QVector<int> m_columns;
    QHash<QString, QString> m_titles;
    QHash<QString, QString> m_notes;
    QHash<int, QVector<ParamChoice> > m_choices;  // 表列号 → 选项
    bool m_editable;
};

}  // namespace studio
}  // namespace arp

#endif
