#ifndef ARP_STUDIO_OVERVIEW_MODEL_H
#define ARP_STUDIO_OVERVIEW_MODEL_H

#include "arp/studio/export.h"

#include "arp/studio/param_spec.h"

#include <QAbstractTableModel>
#include <QString>
#include <QStringList>
#include <QStyledItemDelegate>
#include <QVector>

#include <functional>

class QAbstractItemView;
class QUndoStack;

namespace arp {
namespace studio {

class RecordBuffer;
class StudioStore;

/* 总览表的一列：参数说明（表头取 spec.label，校验按 checkParam）加上能不能在表里就地改。 */
struct OverviewColumn {
    ParamSpec spec;
    bool editable = false;
    /* 不空时下拉选项由它给（rowKey
     * 是这一行的主键），例如每行只列本间隔的遥信、厂站类型取电压等级表；为空且 spec.kind 是 Choice
     * 时按 choicesOf(spec)。 */
    std::function<QVector<ParamChoice>(const QString &rowKey)> choices;
    /* 为真时各行的选项不同：Ctrl/Shift 成批改时只改当前这一格。 */
    bool perRow = false;
    /* 不空时显示文字由它给（例如网卡状态遥信显示点名与状态），优先于下拉选项。 */
    std::function<QString(const QString &raw)> display;
};

/*
 * 总览表的模型（用户
 * 2026-11-25：间隔、厂站、网络配置都在总览表里改，不给每一项建页）：一张表（可按一列
 * 过滤）的全部行，数据在一份 RecordBuffer 副本里。给了撤销栈并设成可编辑时，editable
 * 的列可以就地改，
 * 改动经撤销栈，由页保存（saveOverviewBuffer）。显示：下拉列显示选项文字，其余原样。
 */
class ARP_STUDIO_CORE_EXPORT OverviewModel : public QAbstractTableModel {
public:
    OverviewModel(StudioStore *store, const QString &table, const QString &filterColumn,
                  const QString &filterValue, const QVector<OverviewColumn> &columns,
                  QObject *parent);

    RecordBuffer *buffer() const { return m_buffer; }
    StudioStore *store() const { return m_store; }
    void setUndoStack(QUndoStack *undo) { m_undo = undo; }
    void setEditable(bool editable);
    /* 库里有变化时重读；还有没保存的修改时不重读（保存后再跟上）。 */
    void reload();

    const OverviewColumn &column(int section) const { return m_columns.at(section); }
    int sectionOf(const QString &name) const;
    QString rawAt(int row, const QString &column) const;
    QString keyAt(int row) const;
    int rowOfKey(const QString &key) const;
    /* 这一格的下拉选项；不是下拉列时为空。 */
    QVector<ParamChoice> choicesAt(int row, int section) const;
    /* 改过的格逐个按参数说明校验，每条是一句原因（带行的名称）。 */
    QStringList problems() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    QString displayAt(int row, int section) const;
    bool numeric(int section) const;

    StudioStore *m_store;
    QVector<OverviewColumn> m_columns;
    RecordBuffer *m_buffer;
    QUndoStack *m_undo;
    bool m_editable;
};

/*
 * 总览表就地编辑的委托：choicesOf(index) 不空时是下拉，否则是文本框。提交时 Ctrl/Shift
 * 多选了同一列的几格，就一起改成这个值、算一步撤销（cell_batch.h）；singleCell(index)
 * 为真的格只改它自己。
 */
class ARP_STUDIO_CORE_EXPORT OverviewDelegate : public QStyledItemDelegate {
public:
    typedef std::function<QVector<ParamChoice>(const QModelIndex &)> ChoicesOf;
    typedef std::function<bool(const QModelIndex &)> SingleCell;

    OverviewDelegate(const ChoicesOf &choicesOf, const SingleCell &singleCell,
                     QAbstractItemView *view, QUndoStack *undo, QObject *parent);

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override;

private:
    ChoicesOf m_choicesOf;
    SingleCell m_singleCell;
    QAbstractItemView *m_view;
    QUndoStack *m_undo;
};

/* 有改动的行里，本页没改的列换成库里现在的值：免得把别的页刚存的列盖掉。 */
ARP_STUDIO_CORE_EXPORT void followStore(const StudioStore *store, RecordBuffer *buffer);
/* 一个事务里写回 buffer 的改动（先 followStore）；失败时整批回滚、副本退回保存前。 */
ARP_STUDIO_CORE_EXPORT bool saveOverviewBuffer(StudioStore *store, RecordBuffer *buffer, QString *error);

}  // namespace studio
}  // namespace arp

#endif
