#ifndef ARP_STUDIO_CELL_BATCH_H
#define ARP_STUDIO_CELL_BATCH_H

#include <QModelIndex>

class QAbstractItemView;
class QString;
class QUndoStack;
class QVariant;
class QWidget;

namespace arp {
namespace studio {

/*
 * 表格里一次改几格（Ctrl/Shift 多选同一列后改一格，选中的这一列一起改；一个值粘贴到多格）。
 * 点表（RecordGrid）和二次设备配置总览共用。
 */

/* 把 value 写进 indexes（视图模型的索引）里可编辑、值不同的格；不止一格时在 undo 上合成一步，
 * 名称是
 * macroText（里面编号最小的占位符换成格数）。视图模型是排序筛选代理时先换成源模型的持久索引再写，
 * 改值引起重新排序或被筛掉也不会漏改。返回改了几格。 */
int setCells(QAbstractItemView *view, const QModelIndexList &indexes, const QVariant &value,
             QUndoStack *undo, const QString &macroText);

/* 编辑器提交：edited 所在列里还选中了别的格、且 edited 本身也在选中里时，选中的这一列一起改成
 * value（一步撤销）；否则只改 edited。返回改了几格。 */
int commitToColumnSelection(QAbstractItemView *view, const QModelIndex &edited,
                            const QVariant &value, QUndoStack *undo);

/* 编辑器里的值：下拉取选中项的数据，其余取编辑器的用户属性（文本框的 text）。 */
QVariant editorValue(QWidget *editor);

}  // namespace studio
}  // namespace arp

#endif
